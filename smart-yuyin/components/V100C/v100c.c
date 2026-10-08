#include "v100c.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "cJSON.h"
#include "board_pins.h"

static const char *TAG = "V100C";

#define V100C_UART_RX_BUF_SIZE 2048
#define V100C_UART_TX_BUF_SIZE 512
#define V100C_LINE_BUF_SIZE    512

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

    esp_err_t ret = uart_param_config(BSP_V100C_UART_PORT, &uart_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure UART: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = uart_set_pin(BSP_V100C_UART_PORT,
                       BSP_V100C_UART_TX_GPIO,
                       BSP_V100C_UART_RX_GPIO,
                       UART_PIN_NO_CHANGE,
                       UART_PIN_NO_CHANGE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set UART pins: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = uart_driver_install(BSP_V100C_UART_PORT,
                              V100C_UART_RX_BUF_SIZE,
                              V100C_UART_TX_BUF_SIZE,
                              0,
                              NULL,
                              0);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to install UART driver: %s", esp_err_to_name(ret));
        return ret;
    }

    s_uart_initialized = true;
    ESP_LOGI(TAG,
             "UART%d initialized (TX:%d RX:%d baud:%d)",
             BSP_V100C_UART_PORT,
             BSP_V100C_UART_TX_GPIO,
             BSP_V100C_UART_RX_GPIO,
             BSP_V100C_UART_BAUD_RATE);

    return ESP_OK;
}

static void v100c_set_call_state(v100c_call_state_t state, const char *phone_number)
{
    s_call_state = state;

    if (phone_number != NULL && phone_number[0] != '\0') {
        snprintf(s_current_phone_number, sizeof(s_current_phone_number), "%s", phone_number);
    } else if (state == V100C_CALL_IDLE) {
        s_current_phone_number[0] = '\0';
    }

    if (s_event_callback != NULL) {
        s_event_callback(state, s_current_phone_number);
    }
}

static esp_err_t v100c_send_line(const char *line)
{
    if (!s_uart_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (line == NULL || line[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    int written = uart_write_bytes(BSP_V100C_UART_PORT, line, strlen(line));
    if (written < 0) {
        return ESP_FAIL;
    }
    (void)uart_write_bytes(BSP_V100C_UART_PORT, "\r\n", 2);
    ESP_LOGI(TAG, "Sent: %s", line);
    return ESP_OK;
}

static void v100c_process_json(const char *line)
{
    if (line == NULL || line[0] == '\0') {
        return;
    }

    ESP_LOGI(TAG, "Recv: %s", line);

    cJSON *root = cJSON_Parse(line);
    if (root == NULL) {
        return;
    }

    cJSON *status = cJSON_GetObjectItemCaseSensitive(root, "status");
    if (!cJSON_IsString(status) || status->valuestring == NULL) {
        cJSON_Delete(root);
        return;
    }

    cJSON *phone = cJSON_GetObjectItemCaseSensitive(root, "phone");
    const char *phone_str = cJSON_IsString(phone) ? phone->valuestring : NULL;
    const char *st = status->valuestring;

    if (strcmp(st, "ready") == 0) {
        ESP_LOGI(TAG, "Module ready");
    } else if (strcmp(st, "dialing") == 0) {
        v100c_set_call_state(V100C_CALL_DIALING, phone_str);
    } else if (strcmp(st, "ringing") == 0) {
        v100c_set_call_state(V100C_CALL_RINGING, phone_str);
    } else if (strcmp(st, "answering") == 0 || strcmp(st, "connected") == 0) {
        v100c_set_call_state(V100C_CALL_ACTIVE, phone_str);
    } else if (strcmp(st, "dial_failed") == 0 || strcmp(st, "dial_timeout") == 0) {
        ESP_LOGW(TAG, "Dial failed status: %s", st);
        v100c_set_call_state(V100C_CALL_IDLE, NULL);
    } else if (strcmp(st, "disconnected") == 0 || strcmp(st, "hangup_done") == 0) {
        v100c_set_call_state(V100C_CALL_RELEASED, phone_str);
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

    ESP_LOGI(TAG, "Waiting for module boot");
    vTaskDelay(pdMS_TO_TICKS(3000));
    ESP_LOGI(TAG, "Module initialized");
    return ESP_OK;
}

esp_err_t V100C_MakeCall(const char *phone_number)
{
    if (phone_number == NULL || phone_number[0] == '\0') {
        ESP_LOGE(TAG, "Invalid phone number");
        return ESP_ERR_INVALID_ARG;
    }

    char cmd[128] = {0};
    snprintf(cmd, sizeof(cmd), "{\"cmd\":\"call\",\"phone\":\"%s\"}", phone_number);
    return v100c_send_line(cmd);
}

esp_err_t V100C_SendSMS(const char *phone_number, const char *message_hex)
{
    if (phone_number == NULL || phone_number[0] == '\0') {
        ESP_LOGE(TAG, "Invalid phone number");
        return ESP_ERR_INVALID_ARG;
    }
    if (message_hex == NULL || message_hex[0] == '\0') {
        ESP_LOGE(TAG, "Invalid SMS message");
        return ESP_ERR_INVALID_ARG;
    }

    char cmd[256] = {0};
    snprintf(cmd, sizeof(cmd), "config,set,sms,%s,%s", phone_number, message_hex);
    return v100c_send_line(cmd);
}

esp_err_t V100C_AnswerCall(void)
{
    if (s_call_state != V100C_CALL_RINGING) {
        ESP_LOGW(TAG, "No incoming call to answer");
        return ESP_ERR_INVALID_STATE;
    }

    v100c_set_call_state(V100C_CALL_ACTIVE, s_current_phone_number);
    return ESP_OK;
}

esp_err_t V100C_HangupCall(void)
{
    if (s_call_state == V100C_CALL_IDLE) {
        ESP_LOGW(TAG, "No active call to hang up");
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = v100c_send_line("{\"cmd\":\"hangup\"}");
    if (ret == ESP_OK) {
        v100c_set_call_state(V100C_CALL_IDLE, NULL);
    }
    return ret;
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
    (void)pvParameters;

    uint8_t data[256];
    char line_buf[V100C_LINE_BUF_SIZE] = {0};
    size_t line_pos = 0;

    ESP_LOGI(TAG, "Task started");

    while (1) {
        int len = uart_read_bytes(BSP_V100C_UART_PORT,
                                  data,
                                  sizeof(data) - 1,
                                  pdMS_TO_TICKS(100));
        if (len > 0) {
            for (int i = 0; i < len; ++i) {
                char ch = (char)data[i];
                if (ch == '\n' || ch == '\r') {
                    if (line_pos > 0) {
                        line_buf[line_pos] = '\0';
                        v100c_process_json(line_buf);
                        line_pos = 0;
                    }
                } else if (line_pos < sizeof(line_buf) - 1) {
                    line_buf[line_pos++] = ch;
                } else {
                    ESP_LOGW(TAG, "Line buffer overflow, dropping partial line");
                    line_pos = 0;
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
