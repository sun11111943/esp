#include "iflytek_asr.h"
#include "ai_voice_config.h"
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

static const char *TAG = "IFLYTEK_ASR";

/* ---- 讯飞 IAT 语音听写 API 配置 ---- */
#define IAT_HOST        "1.15.61.45"
#define IAT_PATH        "/v2/iat"
#define IAT_WS_URL      "wss://1.15.61.45/v2/iat"

/* ---- 事件标志位 ---- */
#define ASR_CONNECTED_BIT   BIT0
#define ASR_RESULT_BIT      BIT1
#define ASR_ERROR_BIT       BIT2

/* ---- 每帧音频大小（~200ms @ 16kHz 16bit） ---- */
#define ASR_FRAME_SAMPLES   3200
#define ASR_FRAME_BYTES     (ASR_FRAME_SAMPLES * sizeof(int16_t))

/* ---- 静态变量 ---- */
static iflytek_asr_config_t s_config;
static bool s_initialized = false;
static esp_websocket_client_handle_t s_ws_client = NULL;
static EventGroupHandle_t s_event_group = NULL;

/* 识别结果 */
static char *s_result_buf = NULL;
static size_t s_result_buf_size = 0;

/* ---- HMAC-SHA256 签名 ---- */
static esp_err_t compute_signature(const char *api_secret, const char *sign_string,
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
static void get_rfc1123_date(char *buf, size_t buf_size)
{
    time_t now;
    time(&now);
    struct tm *tm_info = gmtime(&now);
    strftime(buf, buf_size, "%a, %d %b %Y %H:%M:%S GMT", tm_info);
}

/* 认证信息 */
static char s_asr_auth_header[512];
static char s_asr_date_header[64];

/* ---- 构建认证信息 ---- */
static esp_err_t build_asr_auth(void)
{
    get_rfc1123_date(s_asr_date_header, sizeof(s_asr_date_header));

    char sign_string[256];
    snprintf(sign_string, sizeof(sign_string),
             "host: %s\ndate: %s\nGET %s HTTP/1.1",
             IAT_HOST, s_asr_date_header, IAT_PATH);

    char signature[128];
    esp_err_t ret = compute_signature(s_config.api_secret, sign_string,
                                      signature, sizeof(signature));
    if (ret != ESP_OK) return ret;

    snprintf(s_asr_auth_header, sizeof(s_asr_auth_header),
             "api_key=\"%s\", algorithm=\"hmac-sha256\", "
             "headers=\"host date request-line\", signature=\"%s\"",
             s_config.api_key, signature);

    return ESP_OK;
}

/* ---- 追加文本到结果缓冲区 ---- */
static void append_result(const char *text)
{
    if (!text || !s_result_buf) return;
    size_t cur_len = strlen(s_result_buf);
    size_t text_len = strlen(text);
    if (cur_len + text_len < s_result_buf_size) {
        strcat(s_result_buf, text);
    }
}

/* ---- WebSocket 事件处理 ---- */
static void ws_event_handler(void *handler_args, esp_event_base_t base,
                              int32_t event_id, void *event_data)
{
    esp_websocket_event_data_t *data = (esp_websocket_event_data_t *)event_data;

    switch (event_id) {
    case WEBSOCKET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "WebSocket connected");
        xEventGroupSetBits(s_event_group, ASR_CONNECTED_BIT);
        break;

    case WEBSOCKET_EVENT_DATA:
        if (data->op_code == 0x02 && data->data_ptr && data->data_len > 0) {
            /* 解析识别结果 JSON */
            char *json_str = malloc(data->data_len + 1);
            if (json_str) {
                memcpy(json_str, data->data_ptr, data->data_len);
                json_str[data->data_len] = '\0';

                cJSON *root = cJSON_Parse(json_str);
                free(json_str);

                if (root) {
                    cJSON *code = cJSON_GetObjectItem(root, "code");
                    if (code && code->valueint != 0) {
                        ESP_LOGE(TAG, "ASR error code=%d", code->valueint);
                        xEventGroupSetBits(s_event_group, ASR_ERROR_BIT);
                        cJSON_Delete(root);
                        break;
                    }

                    /* 提取识别文本 */
                    cJSON *data_obj = cJSON_GetObjectItem(root, "data");
                    if (data_obj) {
                        cJSON *result = cJSON_GetObjectItem(data_obj, "result");
                        if (result) {
                            cJSON *ws_array = cJSON_GetObjectItem(result, "ws");
                            if (ws_array) {
                                int ws_count = cJSON_GetArraySize(ws_array);
                                for (int i = 0; i < ws_count; i++) {
                                    cJSON *ws_item = cJSON_GetArrayItem(ws_array, i);
                                    cJSON *cw_array = cJSON_GetObjectItem(ws_item, "cw");
                                    if (cw_array && cJSON_GetArraySize(cw_array) > 0) {
                                        cJSON *cw_item = cJSON_GetArrayItem(cw_array, 0);
                                        cJSON *w = cJSON_GetObjectItem(cw_item, "w");
                                        if (w && w->valuestring) {
                                            append_result(w->valuestring);
                                        }
                                    }
                                }
                            }
                        }

                        /* 检查是否最后一帧 */
                        cJSON *status = cJSON_GetObjectItem(data_obj, "status");
                        if (status && status->valueint == 2) {
                            ESP_LOGI(TAG, "ASR result: %s", s_result_buf);
                            xEventGroupSetBits(s_event_group, ASR_RESULT_BIT);
                        }
                    }
                    cJSON_Delete(root);
                }
            }
        }
        break;

    case WEBSOCKET_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "WebSocket disconnected");
        break;

    case WEBSOCKET_EVENT_ERROR:
        ESP_LOGE(TAG, "WebSocket error");
        xEventGroupSetBits(s_event_group, ASR_ERROR_BIT);
        break;

    default:
        break;
    }
}

/* ---- 发送一帧 ---- */
static esp_err_t send_frame(const char *json)
{
    if (!s_ws_client) return ESP_ERR_INVALID_STATE;
    int ret = esp_websocket_client_send_text(s_ws_client, json, strlen(json),
                                              pdMS_TO_TICKS(5000));
    return (ret >= 0) ? ESP_OK : ESP_FAIL;
}

/* ---- 发送开始帧 ---- */
static esp_err_t send_start_frame(void)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return ESP_ERR_NO_MEM;

    cJSON *common = cJSON_CreateObject();
    cJSON_AddStringToObject(common, "app_id", s_config.app_id);
    cJSON_AddItemToObject(root, "common", common);

    cJSON *business = cJSON_CreateObject();
    cJSON_AddStringToObject(business, "language", "zh_cn");
    cJSON_AddStringToObject(business, "domain", "iat");
    cJSON_AddStringToObject(business, "accent", "mandarin");
    cJSON_AddNumberToObject(business, "vad_eos", 3000);
    cJSON_AddStringToObject(business, "dwa", "wpgs");
    cJSON_AddItemToObject(root, "business", business);

    cJSON *data_obj = cJSON_CreateObject();
    cJSON_AddNumberToObject(data_obj, "status", 0);
    cJSON_AddStringToObject(data_obj, "format", "audio/L16;rate=16000");
    cJSON_AddStringToObject(data_obj, "encoding", "raw");
    cJSON_AddItemToObject(root, "data", data_obj);

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (!json) return ESP_ERR_NO_MEM;
    esp_err_t ret = send_frame(json);
    free(json);
    return ret;
}

/* ---- 发送音频帧 ---- */
static esp_err_t send_audio_frame(const int16_t *audio, size_t samples, bool is_last)
{
    /* base64 编码音频 */
    size_t audio_bytes = samples * sizeof(int16_t);
    size_t b64_len = ((audio_bytes + 2) / 3) * 4 + 1;
    char *audio_b64 = malloc(b64_len);
    if (!audio_b64) return ESP_ERR_NO_MEM;

    size_t olen = 0;
    mbedtls_base64_encode((unsigned char *)audio_b64, b64_len, &olen,
                          (const unsigned char *)audio, audio_bytes);

    cJSON *root = cJSON_CreateObject();
    if (!root) { free(audio_b64); return ESP_ERR_NO_MEM; }

    cJSON *data_obj = cJSON_CreateObject();
    cJSON_AddNumberToObject(data_obj, "status", is_last ? 2 : 1);
    cJSON_AddStringToObject(data_obj, "format", "audio/L16;rate=16000");
    cJSON_AddStringToObject(data_obj, "encoding", "raw");
    cJSON_AddStringToObject(data_obj, "audio", audio_b64);
    cJSON_AddItemToObject(root, "data", data_obj);

    free(audio_b64);

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (!json) return ESP_ERR_NO_MEM;
    esp_err_t ret = send_frame(json);
    free(json);
    return ret;
}

/* ---- 公共 API ---- */

esp_err_t iflytek_asr_init(const iflytek_asr_config_t *config)
{
    if (s_initialized) {
        ESP_LOGW(TAG, "Already initialized");
        return ESP_OK;
    }

    s_config = *config;

    s_event_group = xEventGroupCreate();
    if (!s_event_group) return ESP_ERR_NO_MEM;

    s_initialized = true;
    ESP_LOGI(TAG, "iFlytek ASR initialized");
    return ESP_OK;
}

esp_err_t iflytek_asr_recognize(const int16_t *audio, size_t samples,
                                char *text_buf, size_t buf_size)
{
    if (!s_initialized || !audio || !text_buf || samples == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Recognizing %d samples (%.1fs)...",
             (int)samples, (float)samples / 16000);

    /* 清空结果 */
    s_result_buf = text_buf;
    s_result_buf_size = buf_size;
    memset(text_buf, 0, buf_size);

    xEventGroupClearBits(s_event_group, ASR_CONNECTED_BIT | ASR_RESULT_BIT | ASR_ERROR_BIT);

    /* 构建认证信息 */
    esp_err_t ret = build_asr_auth();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to build auth");
        return ret;
    }

    /* 通过 HTTP headers 传递认证（不设 Host，client 自动从 URI 提取） */
    char auth_hdr[640];
    snprintf(auth_hdr, sizeof(auth_hdr),
             "Authorization: %s\r\nDate: %s",
             s_asr_auth_header, s_asr_date_header);

    /* 创建 WebSocket 客户端 */
    if (s_ws_client) {
        esp_websocket_client_destroy(s_ws_client);
    }

    esp_websocket_client_config_t ws_cfg = {
        .uri = IAT_WS_URL,
        .headers = auth_hdr,
        .task_stack = 6144,
    };

    s_ws_client = esp_websocket_client_init(&ws_cfg);
    if (!s_ws_client) {
        ESP_LOGE(TAG, "WebSocket client init failed");
        return ESP_FAIL;
    }

    esp_websocket_register_events(s_ws_client, WEBSOCKET_EVENT_ANY,
                                   ws_event_handler, NULL);

    /* 连接 */
    ret = esp_websocket_client_start(s_ws_client);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "WebSocket start failed: %s", esp_err_to_name(ret));
        esp_websocket_client_destroy(s_ws_client);
        s_ws_client = NULL;
        return ret;
    }

    /* 等待连接 */
    EventBits_t bits = xEventGroupWaitBits(s_event_group, ASR_CONNECTED_BIT,
                                            pdTRUE, pdFALSE,
                                            pdMS_TO_TICKS(10000));
    if (!(bits & ASR_CONNECTED_BIT)) {
        ESP_LOGE(TAG, "WebSocket connect timeout");
        esp_websocket_client_stop(s_ws_client);
        esp_websocket_client_destroy(s_ws_client);
        s_ws_client = NULL;
        return ESP_ERR_TIMEOUT;
    }

    /* 发送开始帧 */
    ret = send_start_frame();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to send start frame");
        goto cleanup;
    }

    /* 分帧发送音频 */
    size_t offset = 0;
    while (offset < samples) {
        size_t chunk = samples - offset;
        if (chunk > ASR_FRAME_SAMPLES) chunk = ASR_FRAME_SAMPLES;
        bool is_last = (offset + chunk >= samples);

        ret = send_audio_frame(&audio[offset], chunk, is_last);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to send audio frame at offset %d", (int)offset);
            goto cleanup;
        }

        offset += chunk;

        /* 控制发送速率，避免淹没服务器 */
        if (!is_last) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    /* 等待识别结果 */
    bits = xEventGroupWaitBits(s_event_group, ASR_RESULT_BIT | ASR_ERROR_BIT,
                                pdTRUE, pdFALSE,
                                pdMS_TO_TICKS(15000));

    if (bits & ASR_RESULT_BIT) {
        ESP_LOGI(TAG, "ASR success: %s", text_buf);
        ret = ESP_OK;
    } else if (bits & ASR_ERROR_BIT) {
        ESP_LOGE(TAG, "ASR error during recognition");
        ret = ESP_FAIL;
    } else {
        ESP_LOGW(TAG, "ASR timeout");
        ret = ESP_ERR_TIMEOUT;
    }

cleanup:
    esp_websocket_client_stop(s_ws_client);
    esp_websocket_client_destroy(s_ws_client);
    s_ws_client = NULL;
    s_result_buf = NULL;
    s_result_buf_size = 0;

    return ret;
}

void iflytek_asr_deinit(void)
{
    if (s_ws_client) {
        esp_websocket_client_destroy(s_ws_client);
        s_ws_client = NULL;
    }

    if (s_event_group) {
        vEventGroupDelete(s_event_group);
        s_event_group = NULL;
    }

    s_initialized = false;
    ESP_LOGI(TAG, "iFlytek ASR deinitialized");
}
