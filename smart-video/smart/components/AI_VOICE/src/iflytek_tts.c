#include "iflytek_tts.h"
#include "ai_voice_config.h"
#include "audio_codec.h"
#include "esp_websocket_client.h"
#include "esp_log.h"
#include "mbedtls/md.h"
#include "mbedtls/base64.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/event_groups.h"
#include <string.h>
#include <time.h>

static const char *TAG = "IFLYTEK_TTS";

/* ---- 事件标志位 ---- */
#define TTS_CONNECTED_BIT   BIT0
#define TTS_DONE_BIT        BIT1
#define TTS_ERROR_BIT       BIT2

/* ---- 静态变量 ---- */
static iflytek_tts_config_t s_config;
static bool s_initialized = false;
static bool s_speaking = false;
static esp_websocket_client_handle_t s_ws_client = NULL;
static EventGroupHandle_t s_event_group = NULL;
static SemaphoreHandle_t s_speak_mutex = NULL;

/* ---- HMAC-SHA256 签名 ---- */
static esp_err_t compute_tts_signature(const char *api_secret, const char *sign_string,
                                        char *signature_out, size_t sig_out_size)
{
    unsigned char hmac_result[32];
    const mbedtls_md_info_t *md_info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);

    int ret = mbedtls_md_hmac(md_info,
                              (const unsigned char *)api_secret, strlen(api_secret),
                              (const unsigned char *)sign_string, strlen(sign_string),
                              hmac_result);
    if (ret != 0) return ESP_FAIL;

    size_t olen = 0;
    mbedtls_base64_encode((unsigned char *)signature_out, sig_out_size, &olen,
                          hmac_result, sizeof(hmac_result));
    return ESP_OK;
}

/* ---- 获取 RFC1123 日期 ---- */
static void get_tts_rfc1123_date(char *buf, size_t buf_size)
{
    time_t now;
    time(&now);
    struct tm *tm_info = gmtime(&now);
    strftime(buf, buf_size, "%a, %d %b %Y %H:%M:%S GMT", tm_info);
}

/* 认证信息（由 build_tts_auth 填充） */
static char s_tts_auth_header[512];
static char s_tts_date_header[64];

/* ---- 构建认证信息 ---- */
static esp_err_t build_tts_auth(void)
{
    get_tts_rfc1123_date(s_tts_date_header, sizeof(s_tts_date_header));

    char sign_string[256];
    snprintf(sign_string, sizeof(sign_string),
             "host: %s\ndate: %s\nGET %s HTTP/1.1",
             IFLYTEK_TTS_HOST, s_tts_date_header, IFLYTEK_TTS_PATH);

    char signature[128];
    esp_err_t ret = compute_tts_signature(s_config.api_secret, sign_string,
                                           signature, sizeof(signature));
    if (ret != ESP_OK) return ret;

    snprintf(s_tts_auth_header, sizeof(s_tts_auth_header),
             "api_key=\"%s\", algorithm=\"hmac-sha256\", "
             "headers=\"host date request-line\", signature=\"%s\"",
             s_config.api_key, signature);

    return ESP_OK;
}

/* ---- WebSocket 事件处理 ---- */
static void ws_event_handler(void *handler_args, esp_event_base_t base,
                              int32_t event_id, void *event_data)
{
    esp_websocket_event_data_t *data = (esp_websocket_event_data_t *)event_data;

    switch (event_id) {
    case WEBSOCKET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "WebSocket connected");
        xEventGroupSetBits(s_event_group, TTS_CONNECTED_BIT);
        break;

    case WEBSOCKET_EVENT_DATA:
        if (data->op_code == 0x02) {
            /* 二进制帧: 音频数据 */
            if (data->data_len > 0 && data->data_ptr) {
                /* 解析讯飞 TTS 响应帧
                 * 响应 JSON: {"header":{"code":0,"status":2}, "payload":{"audio":{"audio":"base64","status":2}}}
                 * 当 status=2 时是最后一帧
                 */
                char *json_str = malloc(data->data_len + 1);
                if (json_str) {
                    memcpy(json_str, data->data_ptr, data->data_len);
                    json_str[data->data_len] = '\0';

                    cJSON *root = cJSON_Parse(json_str);
                    free(json_str);

                    if (root) {
                        /* 检查 header 错误码 */
                        cJSON *header = cJSON_GetObjectItem(root, "header");
                        if (header) {
                            cJSON *code = cJSON_GetObjectItem(header, "code");
                            if (code && code->valueint != 0) {
                                cJSON *message = cJSON_GetObjectItem(header, "message");
                                ESP_LOGE(TAG, "TTS server error code=%d, msg=%s",
                                         code->valueint,
                                         message ? message->valuestring : "unknown");
                                xEventGroupSetBits(s_event_group, TTS_ERROR_BIT);
                                cJSON_Delete(root);
                                break;
                            }
                        }

                        cJSON *payload = cJSON_GetObjectItem(root, "payload");
                        if (payload) {
                            cJSON *audio_obj = cJSON_GetObjectItem(payload, "audio");
                            if (audio_obj) {
                                cJSON *audio_data = cJSON_GetObjectItem(audio_obj, "audio");
                                cJSON *status = cJSON_GetObjectItem(audio_obj, "status");

                                if (audio_data && audio_data->valuestring) {
                                    /* Base64 解码音频 */
                                    size_t b64_len = strlen(audio_data->valuestring);
                                    size_t decoded_buf_size = (b64_len * 3) / 4 + 16;
                                    unsigned char *decoded = malloc(decoded_buf_size);
                                    if (decoded) {
                                        size_t decode_len = 0;
                                        mbedtls_base64_decode(decoded, decoded_buf_size, &decode_len,
                                                              (const unsigned char *)audio_data->valuestring, b64_len);
                                        if (decode_len > 0) {
                                            size_t samples = decode_len / sizeof(int16_t);
                                            audio_codec_write((const int16_t *)decoded, samples);
                                        }
                                        free(decoded);
                                    }
                                }

                                /* 检查是否最后一帧 */
                                if (status && status->valueint == 2) {
                                    ESP_LOGI(TAG, "TTS done (last frame)");
                                    xEventGroupSetBits(s_event_group, TTS_DONE_BIT);
                                }
                            }
                        }
                        cJSON_Delete(root);
                    }
                }
            }
        } else if (data->op_code == 0x01) {
            /* 文本帧: 检查错误 */
            ESP_LOGD(TAG, "WS text: %.*s", data->data_len, data->data_ptr);
        }
        break;

    case WEBSOCKET_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "WebSocket disconnected");
        break;

    case WEBSOCKET_EVENT_ERROR:
        ESP_LOGE(TAG, "WebSocket error");
        xEventGroupSetBits(s_event_group, TTS_ERROR_BIT);
        break;

    default:
        break;
    }
}

/* ---- 发送 TTS 请求帧 ---- */
static esp_err_t send_tts_request(const char *text)
{
    /* 构建请求 JSON */
    cJSON *root = cJSON_CreateObject();
    if (!root) return ESP_ERR_NO_MEM;

    /* common */
    cJSON *common = cJSON_CreateObject();
    cJSON_AddStringToObject(common, "app_id", s_config.app_id);
    cJSON_AddItemToObject(root, "common", common);

    /* business */
    cJSON *business = cJSON_CreateObject();
    cJSON_AddStringToObject(business, "aue", "raw");
    cJSON_AddStringToObject(business, "auf", "audio/L16;rate=16000");
    cJSON_AddStringToObject(business, "vcn", "xiaoyan");
    cJSON_AddStringToObject(business, "tte", "utf8");
    cJSON_AddItemToObject(root, "business", business);

    /* data */
    cJSON *data_obj = cJSON_CreateObject();
    cJSON_AddNumberToObject(data_obj, "status", 2);

    /* text -> base64 */
    size_t b64_len = ((strlen(text) + 2) / 3) * 4 + 1;
    char *text_b64 = malloc(b64_len);
    if (text_b64) {
        size_t olen = 0;
        mbedtls_base64_encode((unsigned char *)text_b64, b64_len, &olen,
                              (const unsigned char *)text, strlen(text));
        cJSON_AddStringToObject(data_obj, "text", text_b64);
        free(text_b64);
    }
    cJSON_AddItemToObject(root, "data", data_obj);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (!json_str) return ESP_ERR_NO_MEM;

    ESP_LOGI(TAG, "Sending TTS request (%d bytes)", strlen(json_str));
    int ret = esp_websocket_client_send_text(s_ws_client, json_str, strlen(json_str), pdMS_TO_TICKS(5000));
    free(json_str);

    return (ret >= 0) ? ESP_OK : ESP_FAIL;
}

/* ---- 公共 API ---- */

esp_err_t iflytek_tts_init(const iflytek_tts_config_t *config)
{
    if (s_initialized) {
        ESP_LOGW(TAG, "Already initialized");
        return ESP_OK;
    }

    s_config = *config;

    s_event_group = xEventGroupCreate();
    if (!s_event_group) return ESP_ERR_NO_MEM;

    s_speak_mutex = xSemaphoreCreateMutex();
    if (!s_speak_mutex) return ESP_ERR_NO_MEM;

    s_initialized = true;
    ESP_LOGI(TAG, "iFlytek TTS initialized");
    return ESP_OK;
}

esp_err_t iflytek_tts_speak(const char *text)
{
    if (!s_initialized || !text) return ESP_ERR_INVALID_STATE;

    xSemaphoreTake(s_speak_mutex, portMAX_DELAY);
    s_speaking = true;
    xEventGroupClearBits(s_event_group, TTS_CONNECTED_BIT | TTS_DONE_BIT | TTS_ERROR_BIT);

    /* 构建认证信息 */
    esp_err_t ret = build_tts_auth();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to build auth");
        s_speaking = false;
        xSemaphoreGive(s_speak_mutex);
        return ret;
    }

    /* 通过 HTTP headers 传递认证（不设 Host，client 自动从 URI 提取） */
    char auth_hdr[640];
    snprintf(auth_hdr, sizeof(auth_hdr),
             "Authorization: %s\r\nDate: %s",
             s_tts_auth_header, s_tts_date_header);

    /* 创建 WebSocket 客户端 */
    esp_websocket_client_config_t ws_cfg = {
        .uri = IFLYTEK_TTS_WS_URL,
        .headers = auth_hdr,
        .task_stack = TTS_PLAYBACK_TASK_STACK,
    };

    if (s_ws_client) {
        esp_websocket_client_destroy(s_ws_client);
    }

    s_ws_client = esp_websocket_client_init(&ws_cfg);
    if (!s_ws_client) {
        ESP_LOGE(TAG, "WebSocket client init failed");
        s_speaking = false;
        xSemaphoreGive(s_speak_mutex);
        return ESP_FAIL;
    }

    esp_websocket_register_events(s_ws_client, WEBSOCKET_EVENT_ANY,
                                   ws_event_handler, NULL);

    /* 连接 */
    ESP_LOGI(TAG, "Connecting to TTS WebSocket...");
    ret = esp_websocket_client_start(s_ws_client);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "WebSocket start failed: %s", esp_err_to_name(ret));
        esp_websocket_client_destroy(s_ws_client);
        s_ws_client = NULL;
        s_speaking = false;
        xSemaphoreGive(s_speak_mutex);
        return ret;
    }

    /* 等待连接 */
    EventBits_t bits = xEventGroupWaitBits(s_event_group, TTS_CONNECTED_BIT,
                                            pdTRUE, pdFALSE,
                                            pdMS_TO_TICKS(10000));
    if (!(bits & TTS_CONNECTED_BIT)) {
        ESP_LOGE(TAG, "WebSocket connect timeout");
        esp_websocket_client_stop(s_ws_client);
        esp_websocket_client_destroy(s_ws_client);
        s_ws_client = NULL;
        s_speaking = false;
        xSemaphoreGive(s_speak_mutex);
        return ESP_ERR_TIMEOUT;
    }

    /* 发送 TTS 请求 */
    ret = send_tts_request(text);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to send TTS request");
        esp_websocket_client_stop(s_ws_client);
        esp_websocket_client_destroy(s_ws_client);
        s_ws_client = NULL;
        s_speaking = false;
        xSemaphoreGive(s_speak_mutex);
        return ret;
    }

    /* 等待完成 */
    bits = xEventGroupWaitBits(s_event_group, TTS_DONE_BIT | TTS_ERROR_BIT,
                                pdTRUE, pdFALSE,
                                pdMS_TO_TICKS(30000));

    if (bits & TTS_ERROR_BIT) {
        ESP_LOGE(TAG, "TTS error during playback");
        ret = ESP_FAIL;
    } else if (!(bits & TTS_DONE_BIT)) {
        ESP_LOGW(TAG, "TTS timeout");
        ret = ESP_ERR_TIMEOUT;
    } else {
        ESP_LOGI(TAG, "TTS playback complete");
        ret = ESP_OK;
    }

    /* 清理 */
    esp_websocket_client_stop(s_ws_client);
    esp_websocket_client_destroy(s_ws_client);
    s_ws_client = NULL;
    s_speaking = false;
    xSemaphoreGive(s_speak_mutex);

    return ret;
}

bool iflytek_tts_is_speaking(void)
{
    return s_speaking;
}

void iflytek_tts_stop(void)
{
    if (s_ws_client && s_speaking) {
        ESP_LOGI(TAG, "TTS stop requested");
        /* 先设置 ERROR 位唤醒阻塞在 xEventGroupWaitBits 的 iflytek_tts_speak()，
         * 让 speak 函数自行清理资源和释放 mutex，避免竞态 */
        if (s_event_group) {
            xEventGroupSetBits(s_event_group, TTS_ERROR_BIT);
        }
        esp_websocket_client_close(s_ws_client, pdMS_TO_TICKS(1000));
    }
}

void iflytek_tts_deinit(void)
{
    iflytek_tts_stop();

    /* 等待 speak 函数完成清理（stop 已设置 ERROR 位唤醒它） */
    if (s_speak_mutex) {
        xSemaphoreTake(s_speak_mutex, pdMS_TO_TICKS(3000));
        xSemaphoreGive(s_speak_mutex);
    }

    if (s_ws_client) {
        esp_websocket_client_destroy(s_ws_client);
        s_ws_client = NULL;
    }

    if (s_event_group) {
        vEventGroupDelete(s_event_group);
        s_event_group = NULL;
    }

    if (s_speak_mutex) {
        vSemaphoreDelete(s_speak_mutex);
        s_speak_mutex = NULL;
    }

    s_initialized = false;
    ESP_LOGI(TAG, "iFlytek TTS deinitialized");
}
