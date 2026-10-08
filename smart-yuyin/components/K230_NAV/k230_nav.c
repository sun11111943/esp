#include "k230_nav.h"

#include <stdlib.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "board_pins.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "voice_dialog.h"

#define K230_NAV_RX_BUFFER_SIZE 256
#define K230_NAV_TASK_STACK     4096
#define K230_NAV_TASK_PRIORITY  4
#define K230_NAV_LINE_MAX       48
#define K230_NAV_REPEAT_MS      1800
#define K230_NAV_OBSTACLE_REPEAT_MS 5000
#define K230_NAV_DISTANCE_MAX_AGE_MS 1500

typedef enum {
    K230_NAV_CMD_NONE = 0,
    K230_NAV_CMD_FORWARD,
    K230_NAV_CMD_LEFT,
    K230_NAV_CMD_RIGHT,
    K230_NAV_CMD_STOP,
} k230_nav_cmd_t;

static const char *TAG = "K230_NAV";
static bool s_started = false;
static portMUX_TYPE s_distance_lock = portMUX_INITIALIZER_UNLOCKED;
static float s_latest_distance_cm = -1.0f;
static TickType_t s_latest_distance_tick = 0;

typedef struct {
    float distance_cm;
    char direction;
} k230_nav_obstacle_event_t;

static k230_nav_cmd_t k230_nav_parse_line(const char *line)
{
    if (line == NULL) {
        return K230_NAV_CMD_NONE;
    }

    if (strcmp(line, "NAV:F") == 0 || strcmp(line, "F") == 0) {
        return K230_NAV_CMD_FORWARD;
    }
    if (strcmp(line, "NAV:L") == 0 || strcmp(line, "L") == 0) {
        return K230_NAV_CMD_LEFT;
    }
    if (strcmp(line, "NAV:R") == 0 || strcmp(line, "R") == 0) {
        return K230_NAV_CMD_RIGHT;
    }
    if (strcmp(line, "NAV:S") == 0 || strcmp(line, "S") == 0) {
        return K230_NAV_CMD_STOP;
    }

    return K230_NAV_CMD_NONE;
}

static const char *k230_nav_cmd_text(k230_nav_cmd_t cmd)
{
    switch (cmd) {
        case K230_NAV_CMD_FORWARD:
            return "前进";
        case K230_NAV_CMD_LEFT:
            return "左移";
        case K230_NAV_CMD_RIGHT:
            return "右移";
        case K230_NAV_CMD_STOP:
            return "停止";
        default:
            return NULL;
    }
}

static bool k230_nav_cmd_should_announce(k230_nav_cmd_t cmd)
{
    return cmd != K230_NAV_CMD_STOP;
}

static void k230_nav_update_latest_distance(float distance_cm)
{
    portENTER_CRITICAL(&s_distance_lock);
    s_latest_distance_cm = distance_cm;
    s_latest_distance_tick = xTaskGetTickCount();
    portEXIT_CRITICAL(&s_distance_lock);
}

bool k230_nav_get_latest_distance_cm(float *distance_cm, uint32_t max_age_ms)
{
    if (distance_cm == NULL) {
        return false;
    }

    float latest_distance = -1.0f;
    TickType_t latest_tick = 0;

    portENTER_CRITICAL(&s_distance_lock);
    latest_distance = s_latest_distance_cm;
    latest_tick = s_latest_distance_tick;
    portEXIT_CRITICAL(&s_distance_lock);

    if (latest_tick == 0 || latest_distance <= 0.0f) {
        return false;
    }

    TickType_t now = xTaskGetTickCount();
    if ((now - latest_tick) > pdMS_TO_TICKS(max_age_ms)) {
        return false;
    }

    *distance_cm = latest_distance;
    return true;
}

static bool k230_nav_parse_obstacle_event(const char *line, k230_nav_obstacle_event_t *event)
{
    if (line == NULL || event == NULL) {
        return false;
    }

    const char *prefix = "OBS:START:";
    size_t prefix_len = strlen(prefix);
    if (strncmp(line, prefix, prefix_len) != 0) {
        return false;
    }

    const char *cursor = line + prefix_len;
    if (*cursor == '\0') {
        return false;
    }

    char direction = *cursor;
    if (direction != 'R') {
        return false;
    }

    cursor++;
    float distance_cm = -1.0f;
    if (*cursor == ':') {
        cursor++;
        char *end_ptr = NULL;
        distance_cm = strtof(cursor, &end_ptr);
        if (end_ptr == cursor || *end_ptr != '\0') {
            distance_cm = -1.0f;
        }
    }

    event->distance_cm = distance_cm;
    event->direction = direction;
    return true;
}

static int k230_nav_format_obstacle_text(char *buffer, size_t buffer_size, float distance_cm)
{
    if (buffer == NULL || buffer_size == 0) {
        return -1;
    }

    if (distance_cm > 0.0f) {
        int rounded_cm = (int)(distance_cm + 0.5f);
        return snprintf(buffer,
                        buffer_size,
                        "检测到障碍物，距离%d厘米，开始右移避障",
                        rounded_cm);
    }

    return snprintf(buffer, buffer_size, "检测到障碍物，开始右移避障");
}

static bool k230_nav_should_speak(k230_nav_cmd_t cmd,
                                  k230_nav_cmd_t *last_cmd,
                                  TickType_t *last_tick)
{
    TickType_t now = xTaskGetTickCount();
    if (cmd == *last_cmd &&
        (now - *last_tick) < pdMS_TO_TICKS(K230_NAV_REPEAT_MS)) {
        return false;
    }

    *last_cmd = cmd;
    *last_tick = now;
    return true;
}

static void k230_nav_handle_line(char *line,
                                 k230_nav_cmd_t *last_cmd,
                                 TickType_t *last_tick,
                                 TickType_t *last_obstacle_tick)
{
    if (strncmp(line, "DIST:", 5) == 0) {
        ESP_LOGD(TAG, "Ignored distance echo: %s", line);
        return;
    }

    k230_nav_obstacle_event_t obstacle_event = {0};
    if (k230_nav_parse_obstacle_event(line, &obstacle_event)) {
        TickType_t now = xTaskGetTickCount();
        if (*last_obstacle_tick != 0 &&
            (now - *last_obstacle_tick) < pdMS_TO_TICKS(K230_NAV_OBSTACLE_REPEAT_MS)) {
            ESP_LOGD(TAG, "Skipped repeated obstacle event: %s", line);
            return;
        }

        float distance_cm = obstacle_event.distance_cm;
        if (distance_cm <= 0.0f) {
            (void)k230_nav_get_latest_distance_cm(&distance_cm, K230_NAV_DISTANCE_MAX_AGE_MS);
        }

        char text[128] = {0};
        int text_len = k230_nav_format_obstacle_text(text, sizeof(text), distance_cm);
        if (text_len <= 0 || text_len >= (int)sizeof(text)) {
            ESP_LOGW(TAG, "Failed to format obstacle text");
            return;
        }

        *last_obstacle_tick = now;
        *last_cmd = K230_NAV_CMD_RIGHT;
        *last_tick = now;
        ESP_LOGI(TAG, "K230 obstacle event %s -> %s", line, text);
        voice_dialog_speak_text(text);
        return;
    }

    k230_nav_cmd_t cmd = k230_nav_parse_line(line);
    if (cmd == K230_NAV_CMD_NONE) {
        ESP_LOGW(TAG, "Ignored unknown line: %s", line);
        return;
    }

    const char *text = k230_nav_cmd_text(cmd);
    if (text == NULL) {
        return;
    }

    if (!k230_nav_cmd_should_announce(cmd)) {
        ESP_LOGI(TAG, "K230 command %s suppressed", line);
        return;
    }

    if (!k230_nav_should_speak(cmd, last_cmd, last_tick)) {
        ESP_LOGD(TAG, "Skipped repeated command: %s", line);
        return;
    }

    ESP_LOGI(TAG, "K230 command %s -> %s", line, text);
    voice_dialog_speak_text(text);
}

static void k230_nav_uart_task(void *arg)
{
    (void)arg;

    uint8_t rx_buffer[32] = {0};
    char line[K230_NAV_LINE_MAX] = {0};
    size_t line_len = 0;
    k230_nav_cmd_t last_cmd = K230_NAV_CMD_NONE;
    TickType_t last_tick = 0;
    TickType_t last_obstacle_tick = 0;

    while (1) {
        int bytes_read = uart_read_bytes(BSP_K230_NAV_UART_PORT,
                                         rx_buffer,
                                         sizeof(rx_buffer),
                                         pdMS_TO_TICKS(200));
        if (bytes_read <= 0) {
            continue;
        }

        for (int i = 0; i < bytes_read; ++i) {
            char ch = (char)rx_buffer[i];

            if (ch == '\r') {
                continue;
            }

            if (ch == '\n') {
                line[line_len] = '\0';
                if (line_len > 0) {
                    k230_nav_handle_line(line, &last_cmd, &last_tick, &last_obstacle_tick);
                }
                line_len = 0;
                continue;
            }

            if (line_len < (sizeof(line) - 1)) {
                line[line_len++] = ch;
            } else {
                ESP_LOGW(TAG, "Input line too long, dropping");
                line_len = 0;
            }
        }
    }
}

esp_err_t k230_nav_start(void)
{
    if (s_started) {
        return ESP_OK;
    }

    uart_config_t uart_config = {
        .baud_rate = BSP_K230_NAV_UART_BAUD_RATE,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk = UART_SCLK_DEFAULT,
    };

    esp_err_t ret = uart_param_config(BSP_K230_NAV_UART_PORT, &uart_config);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = uart_set_pin(BSP_K230_NAV_UART_PORT,
                       BSP_K230_NAV_UART_TX_GPIO,
                       BSP_K230_NAV_UART_RX_GPIO,
                       UART_PIN_NO_CHANGE,
                       UART_PIN_NO_CHANGE);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = uart_driver_install(BSP_K230_NAV_UART_PORT, K230_NAV_RX_BUFFER_SIZE, 0, 0, NULL, 0);
    if (ret == ESP_ERR_INVALID_STATE) {
        ret = ESP_OK;
    }
    if (ret != ESP_OK) {
        return ret;
    }

    BaseType_t ok = xTaskCreate(k230_nav_uart_task,
                                "k230_nav_uart",
                                K230_NAV_TASK_STACK,
                                NULL,
                                K230_NAV_TASK_PRIORITY,
                                NULL);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    s_started = true;
    ESP_LOGI(TAG,
             "K230 navigation UART ready: UART%d TX=GPIO%d RX=GPIO%d baud=%d",
             BSP_K230_NAV_UART_PORT,
             BSP_K230_NAV_UART_TX_GPIO,
             BSP_K230_NAV_UART_RX_GPIO,
             BSP_K230_NAV_UART_BAUD_RATE);

    return ESP_OK;
}

esp_err_t k230_nav_send_distance_cm(float distance_cm)
{
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;
    }

    char frame[24] = {0};
    int frame_len = 0;
    if (distance_cm > 0.0f) {
        k230_nav_update_latest_distance(distance_cm);
        frame_len = snprintf(frame, sizeof(frame), "DIST:%.1f\n", (double)distance_cm);
    } else {
        k230_nav_update_latest_distance(-1.0f);
        frame_len = snprintf(frame, sizeof(frame), "DIST:-1\n");
    }

    if (frame_len <= 0 || frame_len >= (int)sizeof(frame)) {
        return ESP_ERR_INVALID_SIZE;
    }

    int written = uart_write_bytes(BSP_K230_NAV_UART_PORT, frame, frame_len);
    if (written != frame_len) {
        return ESP_FAIL;
    }

    ESP_LOGD(TAG, "Sent distance to K230: %s", frame);
    return ESP_OK;
}
