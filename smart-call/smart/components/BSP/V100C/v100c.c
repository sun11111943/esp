#include "v100c.h"

#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "cJSON.h"
#include "board_pins.h"

static const char *TAG = "V100C";

#define V100C_UART_RX_BUF_SIZE 2048
#define V100C_UART_TX_BUF_SIZE 512
#define V100C_LINE_BUF_SIZE 512

static bool s_uart_initialized = false;
static v100c_call_state_t s_call_state = V100C_CALL_IDLE;
static char s_current_phone_number[32] = {0};
static v100c_event_cb_t s_event_callback = NULL;

static esp_err_t v100c_uart_init(void)
{
    if (s_uart_initialized) {
        return ESP_OK;
    }

    const uart_config_t uart_config = {
        .baud_rate = BSP_V100C_UART_BAUD_RATE,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    esp_err_t ret = uart_driver_install(BSP_V100C_UART_PORT, V100C_UART_RX_BUF_SIZE, V100C_UART_TX_BUF_SIZE, 0, NULL, 0);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to install UART driver: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = uart_param_config(BSP_V100C_UART_PORT, &uart_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure UART: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = uart_set_pin(BSP_V100C_UART_PORT, BSP_V100C_UART_TX_GPIO, BSP_V100C_UART_RX_GPIO, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set UART pins: %s", esp_err_to_name(ret));
        return ret;
    }

    s_uart_initialized = true;
    ESP_LOGI(TAG, "UART%d initialized (TX:%d, RX:%d, Baud:%d)",
             BSP_V100C_UART_PORT, BSP_V100C_UART_TX_GPIO, BSP_V100C_UART_RX_GPIO, BSP_V100C_UART_BAUD_RATE);

    return ESP_OK;
}

static void v100c_set_call_state(v100c_call_state_t state, const char *phone_number)
{
    s_call_state = state;

    if (phone_number != NULL && phone_number[0] != '\0' && phone_number != s_current_phone_number) {
        snprintf(s_current_phone_number, sizeof(s_current_phone_number), "%s", phone_number);
    }

    if (s_event_callback != NULL) {
        s_event_callback(state, s_current_phone_number);
    }
}

static void v100c_send_json(const char *json)
{
    if (!s_uart_initialized) return;
    uart_write_bytes(BSP_V100C_UART_PORT, json, strlen(json));
    uart_write_bytes(BSP_V100C_UART_PORT, "\r\n", 2);
    ESP_LOGI(TAG, "Sent: %s", json);
}

static void v100c_process_json(const char *line)
{
    if (line == NULL || strlen(line) == 0) return;

    ESP_LOGI(TAG, "V100C: %s", line);

    cJSON *root = cJSON_Parse(line);
    if (root == NULL) return;

    cJSON *status = cJSON_GetObjectItem(root, "status");
    if (status == NULL || !cJSON_IsString(status)) {
        cJSON_Delete(root);
        return;
    }

    const char *st = status->valuestring;
    cJSON *phone = cJSON_GetObjectItem(root, "phone");
    const char *phone_str = (phone && cJSON_IsString(phone)) ? phone->valuestring : NULL;

    if (strcmp(st, "ready") == 0) {
        ESP_LOGI(TAG, "V100C module ready");
    }
    else if (strcmp(st, "dialing") == 0) {
        v100c_set_call_state(V100C_CALL_DIALING, phone_str);
    }
    else if (strcmp(st, "dial_failed") == 0) {
        ESP_LOGW(TAG, "Dial failed");
        v100c_set_call_state(V100C_CALL_IDLE, NULL);
    }
    else if (strcmp(st, "dial_timeout") == 0) {
        ESP_LOGW(TAG, "Dial timeout");
        v100c_set_call_state(V100C_CALL_IDLE, NULL);
    }
    else if (strcmp(st, "ringing") == 0) {
        v100c_set_call_state(V100C_CALL_RINGING, phone_str);
    }
    else if (strcmp(st, "answering") == 0) {
        v100c_set_call_state(V100C_CALL_ACTIVE, phone_str);
    }
    else if (strcmp(st, "connected") == 0) {
        v100c_set_call_state(V100C_CALL_ACTIVE, phone_str);
    }
    else if (strcmp(st, "disconnected") == 0 || strcmp(st, "hangup_done") == 0) {
        v100c_set_call_state(V100C_CALL_RELEASED, NULL);
        v100c_set_call_state(V100C_CALL_IDLE, NULL);
    }

    cJSON_Delete(root);
}

esp_err_t V100C_Init(void)
{
    esp_err_t ret = v100c_uart_init();
    if (ret != ESP_OK) {
        return ret;
    }

    ESP_LOGI(TAG, "Waiting for V100C LuatOS module to boot...");
    vTaskDelay(pdMS_TO_TICKS(3000));

    ESP_LOGI(TAG, "V100C module initialized");
    return ESP_OK;
}

esp_err_t V100C_MakeCall(const char *phone_number)
{
    if (phone_number == NULL || strlen(phone_number) == 0) {
        ESP_LOGE(TAG, "Invalid phone number");
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Dialing: %s", phone_number);

    char cmd[128];
    snprintf(cmd, sizeof(cmd), "{\"cmd\":\"call\",\"phone\":\"%s\"}", phone_number);
    v100c_send_json(cmd);

    return ESP_OK;
}

esp_err_t V100C_SendSMS(const char *phone_number, const char *message_hex)
{
    if (phone_number == NULL || strlen(phone_number) == 0) {
        ESP_LOGE(TAG, "Invalid phone number");
        return ESP_ERR_INVALID_ARG;
    }
    if (message_hex == NULL || strlen(message_hex) == 0) {
        ESP_LOGE(TAG, "Invalid message");
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Sending SMS to %s: %s", phone_number, message_hex);

    char cmd[256];
    snprintf(cmd, sizeof(cmd), "config,set,sms,%s,%s", phone_number, message_hex);
    v100c_send_json(cmd);

    return ESP_OK;
}

esp_err_t V100C_AnswerCall(void)
{
    if (s_call_state != V100C_CALL_RINGING) {
        ESP_LOGW(TAG, "No incoming call to answer");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Answering call");
    v100c_set_call_state(V100C_CALL_ACTIVE, s_current_phone_number);
    return ESP_OK;
}

esp_err_t V100C_HangupCall(void)
{
    if (s_call_state == V100C_CALL_IDLE) {
        ESP_LOGW(TAG, "No active call to hangup");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Hanging up call");
    v100c_send_json("{\"cmd\":\"hangup\"}");
    v100c_set_call_state(V100C_CALL_IDLE, NULL);
    return ESP_OK;
}

v100c_call_state_t V100C_GetCallState(void)
{
    return s_call_state;
}

void V100C_RegisterCallback(v100c_event_cb_t callback)
{
    s_event_callback = callback;
}

void V100C_Task_Run(void *pvParameters)
{
    uint8_t data[256];
    char line_buf[V100C_LINE_BUF_SIZE] = {0};
    size_t line_pos = 0;

    ESP_LOGI(TAG, "V100C task started");

    while (1) {
        int len = uart_read_bytes(BSP_V100C_UART_PORT, data, sizeof(data) - 1, pdMS_TO_TICKS(100));
        if (len > 0) {
            data[len] = '\0';

            for (int i = 0; i < len; i++) {
                if (data[i] == '\n' || data[i] == '\r') {
                    if (line_pos > 0) {
                        line_buf[line_pos] = '\0';
                        v100c_process_json(line_buf);
                        line_pos = 0;
                    }
                } else {
                    if (line_pos < sizeof(line_buf) - 1) {
                        line_buf[line_pos++] = data[i];
                    }
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
