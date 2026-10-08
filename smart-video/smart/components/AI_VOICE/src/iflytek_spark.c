#include "iflytek_spark.h"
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
#include <sys/time.h>

static const char *TAG = "IFLYTEK_SPARK";

/* ---- 事件标志位 ---- */
#define SPARK_CONNECTED_BIT BIT0
#define SPARK_DONE_BIT      BIT1
#define SPARK_ERROR_BIT     BIT2

/* ---- 静态变量 ---- */
static iflytek_spark_config_t s_config;
static bool s_initialized = false;
static SemaphoreHandle_t s_mutex = NULL;

static esp_websocket_client_handle_t s_ws_client = NULL;
static EventGroupHandle_t s_event_group = NULL;

/* 对话历史 */
typedef struct {
    char role[16];
    char content[1024];
} chat_message_t;

static chat_message_t s_history[MAX_HISTORY_TURNS * 2];
static int s_history_count = 0;

/* 流式响应收集缓冲区 */
#define STREAM_BUF_SIZE 8192
static char *s_stream_buf = NULL;
static int s_stream_len = 0;

/* ---- HMAC-SHA256 签名计算 ---- */
static esp_err_t compute_signature(const char *api_secret, const char *sign_string,
                                   char *signature_out, size_t sig_out_size)
{
    unsigned char hmac_result[32];
    const mbedtls_md_info_t *md_info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);

    int ret = mbedtls_md_hmac(md_info,
                              (const unsigned char *)api_secret, strlen(api_secret),
                              (const unsigned char *)sign_string, strlen(sign_string),
                              hmac_result);
    if (ret != 0) {
        ESP_LOGE(TAG, "HMAC-SHA256 failed: %d", ret);
        return ESP_FAIL;
    }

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
static char s_spark_auth_header[512];
static char s_spark_date_header[64];

/* ---- 构建认证信息 ---- */
static esp_err_t build_spark_auth(void)
{
    get_rfc1123_date(s_spark_date_header, sizeof(s_spark_date_header));

    char sign_string[256];
    snprintf(sign_string, sizeof(sign_string),
             "host: %s\ndate: %s\nGET %s HTTP/1.1",
             s_config.host, s_spark_date_header, s_config.path);

    char signature[128];
    esp_err_t ret = compute_signature(s_config.api_secret, sign_string,
                                      signature, sizeof(signature));
    if (ret != ESP_OK) return ret;

    snprintf(s_spark_auth_header, sizeof(s_spark_auth_header),
             "api_key=\"%s\", algorithm=\"hmac-sha256\", "
             "headers=\"host date request-line\", signature=\"%s\"",
             s_config.api_key, signature);

    return ESP_OK;
}

/* ---- 追加文本到流式缓冲区 ---- */
static void stream_append(const char *text)
{
    if (!text || !s_stream_buf) return;
    size_t cur_len = s_stream_len;
    size_t text_len = strlen(text);
    if (cur_len + text_len < STREAM_BUF_SIZE) {
        memcpy(s_stream_buf + cur_len, text, text_len);
        s_stream_len += text_len;
        s_stream_buf[s_stream_len] = '\0';
    }
}

/* ---- WebSocket 事件处理 ---- */
static void ws_event_handler(void *handler_args, esp_event_base_t base,
                              int32_t event_id, void *event_data)
{
    esp_websocket_event_data_t *data = (esp_websocket_event_data_t *)event_data;

    switch (event_id) {
    case WEBSOCKET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "Spark WS connected");
        xEventGroupSetBits(s_event_group, SPARK_CONNECTED_BIT);
        break;

    case WEBSOCKET_EVENT_DATA:
        if (data->op_code == 0x02 || data->op_code == 0x01) {
            if (data->data_len > 0 && data->data_ptr) {
                char *json_str = malloc(data->data_len + 1);
                if (json_str) {
                    memcpy(json_str, data->data_ptr, data->data_len);
                    json_str[data->data_len] = '\0';

                    cJSON *root = cJSON_Parse(json_str);
                    free(json_str);

                    if (root) {
                        /* 检查错误 */
                        cJSON *header = cJSON_GetObjectItem(root, "header");
                        if (header) {
                            cJSON *code = cJSON_GetObjectItem(header, "code");
                            if (code && code->valueint != 0) {
                                cJSON *message = cJSON_GetObjectItem(header, "message");
                                ESP_LOGE(TAG, "Spark error code=%d, msg=%s",
                                         code->valueint,
                                         message ? message->valuestring : "unknown");
                                xEventGroupSetBits(s_event_group, SPARK_ERROR_BIT);
                                cJSON_Delete(root);
                                break;
                            }

                            /* 提取回复文本 */
                            cJSON *payload = cJSON_GetObjectItem(root, "payload");
                            if (payload) {
                                cJSON *choices = cJSON_GetObjectItem(payload, "choices");
                                if (choices) {
                                    cJSON *text_arr = cJSON_GetObjectItem(choices, "text");
                                    if (text_arr && cJSON_GetArraySize(text_arr) > 0) {
                                        cJSON *first = cJSON_GetArrayItem(text_arr, 0);
                                        cJSON *content = cJSON_GetObjectItem(first, "content");
                                        if (content && content->valuestring) {
                                            stream_append(content->valuestring);
                                        }
                                    }
                                }
                            }

                            /* 检查是否最后一帧 */
                            cJSON *status = cJSON_GetObjectItem(header, "status");
                            if (status && status->valueint == 2) {
                                ESP_LOGI(TAG, "Spark response complete (%d bytes)", s_stream_len);
                                xEventGroupSetBits(s_event_group, SPARK_DONE_BIT);
                            }
                        }
                        cJSON_Delete(root);
                    }
                }
            }
        }
        break;

    case WEBSOCKET_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "Spark WS disconnected");
        break;

    case WEBSOCKET_EVENT_ERROR:
        ESP_LOGE(TAG, "Spark WS error");
        xEventGroupSetBits(s_event_group, SPARK_ERROR_BIT);
        break;

    default:
        break;
    }
}

/* ---- 发送请求帧 ---- */
static esp_err_t send_request(const char *user_msg)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return ESP_ERR_NO_MEM;

    /* header */
    cJSON *header = cJSON_CreateObject();
    cJSON_AddStringToObject(header, "app_id", s_config.app_id);
    cJSON_AddStringToObject(header, "uid", "esp32p4");
    cJSON_AddItemToObject(root, "header", header);

    /* parameter.chat */
    cJSON *parameter = cJSON_CreateObject();
    cJSON *chat = cJSON_CreateObject();
    cJSON_AddStringToObject(chat, "domain", s_config.domain);
    cJSON_AddNumberToObject(chat, "max_tokens", s_config.max_tokens);
    cJSON_AddItemToObject(parameter, "chat", chat);
    cJSON_AddItemToObject(root, "parameter", parameter);

    /* payload.message.text[] */
    cJSON *payload = cJSON_CreateObject();
    cJSON *message = cJSON_CreateObject();
    cJSON *text_array = cJSON_CreateArray();

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; i < s_history_count; i++) {
        cJSON *msg = cJSON_CreateObject();
        cJSON_AddStringToObject(msg, "role", s_history[i].role);
        cJSON_AddStringToObject(msg, "content", s_history[i].content);
        cJSON_AddItemToArray(text_array, msg);
    }
    xSemaphoreGive(s_mutex);

    /* 添加当前用户消息 */
    cJSON *user_msg_obj = cJSON_CreateObject();
    cJSON_AddStringToObject(user_msg_obj, "role", "user");
    cJSON_AddStringToObject(user_msg_obj, "content", user_msg);
    cJSON_AddItemToArray(text_array, user_msg_obj);

    cJSON_AddItemToObject(message, "text", text_array);
    cJSON_AddItemToObject(payload, "message", message);
    cJSON_AddItemToObject(root, "payload", payload);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (!json_str) return ESP_ERR_NO_MEM;

    ESP_LOGI(TAG, "Sending Spark request (%d bytes)", strlen(json_str));
    int ret = esp_websocket_client_send_text(s_ws_client, json_str, strlen(json_str),
                                              pdMS_TO_TICKS(5000));
    free(json_str);

    return (ret >= 0) ? ESP_OK : ESP_FAIL;
}

/* ---- 添加对话历史 ---- */
static void add_to_history(const char *role, const char *content)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);

    if (s_history_count >= MAX_HISTORY_TURNS * 2) {
        memmove(&s_history[0], &s_history[2],
                (s_history_count - 2) * sizeof(chat_message_t));
        s_history_count -= 2;
    }

    strncpy(s_history[s_history_count].role, role, sizeof(s_history[0].role) - 1);
    strncpy(s_history[s_history_count].content, content, sizeof(s_history[0].content) - 1);
    s_history_count++;

    xSemaphoreGive(s_mutex);
}

/* ---- 公共 API ---- */

esp_err_t iflytek_spark_init(const iflytek_spark_config_t *config)
{
    if (s_initialized) {
        ESP_LOGW(TAG, "Already initialized");
        return ESP_OK;
    }

    s_config = *config;

    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) return ESP_ERR_NO_MEM;

    s_event_group = xEventGroupCreate();
    if (!s_event_group) return ESP_ERR_NO_MEM;

    s_stream_buf = malloc(STREAM_BUF_SIZE);
    if (!s_stream_buf) return ESP_ERR_NO_MEM;

    s_history_count = 0;
    s_initialized = true;

    ESP_LOGI(TAG, "iFlytek Spark initialized (WebSocket, app_id=%s, host=%s)",
             s_config.app_id, s_config.host);
    return ESP_OK;
}

esp_err_t iflytek_spark_chat(const char *user_msg, char *reply_buf, size_t reply_buf_size)
{
    if (!s_initialized) return ESP_ERR_INVALID_STATE;
    if (!user_msg || !reply_buf) return ESP_ERR_INVALID_ARG;

    ESP_LOGI(TAG, "Chat request: %.64s%s", user_msg,
             strlen(user_msg) > 64 ? "..." : "");

    xSemaphoreTake(s_mutex, portMAX_DELAY);

    /* 清空流式缓冲区 */
    s_stream_len = 0;
    memset(s_stream_buf, 0, STREAM_BUF_SIZE);
    xEventGroupClearBits(s_event_group, SPARK_CONNECTED_BIT | SPARK_DONE_BIT | SPARK_ERROR_BIT);

    /* 构建认证信息 */
    esp_err_t ret = build_spark_auth();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to build auth");
        xSemaphoreGive(s_mutex);
        return ret;
    }

    /* 构建 WebSocket URL */
    char ws_url[256];
    snprintf(ws_url, sizeof(ws_url), "wss://%s%s", s_config.host, s_config.path);

    /* 通过 HTTP headers 传递认证 */
    char auth_hdr[640];
    snprintf(auth_hdr, sizeof(auth_hdr),
             "Authorization: %s\r\nDate: %s",
             s_spark_auth_header, s_spark_date_header);

    /* 创建 WebSocket 客户端 */
    if (s_ws_client) {
        esp_websocket_client_destroy(s_ws_client);
    }

    esp_websocket_client_config_t ws_cfg = {
        .uri = ws_url,
        .headers = auth_hdr,
        .task_stack = 6144,
    };

    s_ws_client = esp_websocket_client_init(&ws_cfg);
    if (!s_ws_client) {
        ESP_LOGE(TAG, "WebSocket client init failed");
        xSemaphoreGive(s_mutex);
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
        xSemaphoreGive(s_mutex);
        return ret;
    }

    /* 等待连接 */
    EventBits_t bits = xEventGroupWaitBits(s_event_group, SPARK_CONNECTED_BIT,
                                            pdTRUE, pdFALSE,
                                            pdMS_TO_TICKS(10000));
    if (!(bits & SPARK_CONNECTED_BIT)) {
        ESP_LOGE(TAG, "WebSocket connect timeout");
        esp_websocket_client_stop(s_ws_client);
        esp_websocket_client_destroy(s_ws_client);
        s_ws_client = NULL;
        xSemaphoreGive(s_mutex);
        return ESP_ERR_TIMEOUT;
    }

    /* 发送请求 */
    ret = send_request(user_msg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to send Spark request");
        goto cleanup;
    }

    /* 等待响应 */
    bits = xEventGroupWaitBits(s_event_group, SPARK_DONE_BIT | SPARK_ERROR_BIT,
                                pdTRUE, pdFALSE,
                                pdMS_TO_TICKS(HTTP_TIMEOUT_MS));

    if (bits & SPARK_DONE_BIT) {
        /* 提取回复 */
        if (s_stream_len > 0 && s_stream_len < (int)reply_buf_size) {
            strncpy(reply_buf, s_stream_buf, reply_buf_size - 1);
            reply_buf[reply_buf_size - 1] = '\0';

            /* 添加到对话历史 */
            add_to_history("user", user_msg);
            add_to_history("assistant", reply_buf);

            ESP_LOGI(TAG, "Chat reply: %.128s%s", reply_buf,
                     strlen(reply_buf) > 128 ? "..." : "");
            ret = ESP_OK;
        } else {
            ESP_LOGE(TAG, "Reply buffer overflow or empty (len=%d)", s_stream_len);
            ret = ESP_FAIL;
        }
    } else if (bits & SPARK_ERROR_BIT) {
        ESP_LOGE(TAG, "Spark error during response");
        ret = ESP_FAIL;
    } else {
        ESP_LOGW(TAG, "Spark response timeout");
        ret = ESP_ERR_TIMEOUT;
    }

cleanup:
    esp_websocket_client_stop(s_ws_client);
    esp_websocket_client_destroy(s_ws_client);
    s_ws_client = NULL;
    xSemaphoreGive(s_mutex);

    return ret;
}

esp_err_t iflytek_spark_chat_stream(const char *user_msg, char *reply_buf, size_t reply_buf_size)
{
    /* Spark V1.1 WebSocket 已经是流式接收，直接用普通请求 */
    return iflytek_spark_chat(user_msg, reply_buf, reply_buf_size);
}

void iflytek_spark_clear_history(void)
{
    if (s_mutex) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_history_count = 0;
        xSemaphoreGive(s_mutex);
    }
    ESP_LOGI(TAG, "Chat history cleared");
}

void iflytek_spark_deinit(void)
{
    if (s_ws_client) {
        esp_websocket_client_destroy(s_ws_client);
        s_ws_client = NULL;
    }

    if (s_event_group) {
        vEventGroupDelete(s_event_group);
        s_event_group = NULL;
    }

    if (s_stream_buf) {
        free(s_stream_buf);
        s_stream_buf = NULL;
    }

    if (s_mutex) {
        vSemaphoreDelete(s_mutex);
        s_mutex = NULL;
    }

    s_initialized = false;
    ESP_LOGI(TAG, "iFlytek Spark deinitialized");
}
