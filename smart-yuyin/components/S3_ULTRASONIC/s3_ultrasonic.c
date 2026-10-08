#include "s3_ultrasonic.h"

#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "board_pins.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "k230_nav.h"
#include "voice_dialog.h"

#define S3_ULTRASONIC_RX_BUFFER_SIZE 512
#define S3_ULTRASONIC_TASK_STACK     4096
#define S3_ULTRASONIC_TASK_PRIORITY  4
#define S3_ULTRASONIC_LINE_MAX       128
#define S3_RADAR_ANNOUNCE_COOLDOWN_MS 15000
#define S3_RADAR_STATE_MAX_AGE_MS    5000

static const char *TAG = "S3_ULTRASONIC";
static bool s_started = false;
static bool s_radar_enabled = false;
static TickType_t s_last_radar_announce_tick = 0;
static int s_last_radar_zone = -1;
static s3_radar_state_t s_latest_radar_state = {0};
static TickType_t s_latest_radar_tick = 0;
static portMUX_TYPE s_radar_lock = portMUX_INITIALIZER_UNLOCKED;

static const char *const s_radar_zone_names[S3_RADAR_ZONE_COUNT] = {
    "前方",
    "右前方",
    "右侧",
    "右后方",
    "后方",
    "左后方",
    "左侧",
    "左前方",
};

static void s3_radar_command_callback(bool enabled)
{
    (void)s3_ultrasonic_set_radar_enabled(enabled);
}

static bool s3_radar_state_has_obstacle(const s3_radar_state_t *state)
{
    return state != NULL &&
           state->nearest_zone >= 0 &&
           state->nearest_zone < S3_RADAR_ZONE_COUNT &&
           state->nearest_distance_mm > 0;
}

static int s3_radar_format_state_text(const s3_radar_state_t *state, char *buffer, size_t buffer_size)
{
    if (buffer == NULL || buffer_size == 0 || state == NULL) {
        return -1;
    }

    if (!s3_radar_state_has_obstacle(state)) {
        return snprintf(buffer, buffer_size, "当前没有障碍物");
    }

    int distance_cm = (int)((state->nearest_distance_mm + 5U) / 10U);
    return snprintf(buffer,
                    buffer_size,
                    "当前%s有障碍物，距离%d厘米",
                    s_radar_zone_names[state->nearest_zone],
                    distance_cm);
}

static void s3_radar_cache_state(const s3_radar_state_t *state)
{
    if (state == NULL) {
        return;
    }

    TickType_t now = xTaskGetTickCount();
    portENTER_CRITICAL(&s_radar_lock);
    s_latest_radar_state = *state;
    s_latest_radar_tick = now;
    portEXIT_CRITICAL(&s_radar_lock);
}

static bool s3_radar_get_latest_state(s3_radar_state_t *state)
{
    if (state == NULL) {
        return false;
    }

    TickType_t latest_tick = 0;
    portENTER_CRITICAL(&s_radar_lock);
    *state = s_latest_radar_state;
    latest_tick = s_latest_radar_tick;
    portEXIT_CRITICAL(&s_radar_lock);

    if (latest_tick == 0) {
        return false;
    }

    TickType_t now = xTaskGetTickCount();
    return (now - latest_tick) <= pdMS_TO_TICKS(S3_RADAR_STATE_MAX_AGE_MS);
}

static void s3_radar_mark_announced(int zone)
{
    TickType_t now = xTaskGetTickCount();
    portENTER_CRITICAL(&s_radar_lock);
    s_last_radar_announce_tick = now;
    s_last_radar_zone = zone;
    portEXIT_CRITICAL(&s_radar_lock);
}

static void s3_radar_speak_latest_or_wait(void)
{
    s3_radar_state_t state = {0};
    char text[96] = {0};

    if (!s3_radar_get_latest_state(&state)) {
        voice_dialog_speak_text("正在等待雷达数据");
        return;
    }

    int text_len = s3_radar_format_state_text(&state, text, sizeof(text));
    if (text_len <= 0 || text_len >= (int)sizeof(text)) {
        ESP_LOGW(TAG, "Failed to format latest radar text");
        voice_dialog_speak_text("正在等待雷达数据");
        return;
    }

    if (s3_radar_state_has_obstacle(&state)) {
        s3_radar_mark_announced(state.nearest_zone);
        ESP_LOGI(TAG,
                 "Radar latest zone=%s distance=%dcm mask=0x%02x",
                 s_radar_zone_names[state.nearest_zone],
                 (int)((state.nearest_distance_mm + 5U) / 10U),
                 state.detected_mask);
    } else {
        ESP_LOGI(TAG, "Radar latest has no obstacle");
    }

    voice_dialog_speak_text(text);
}

bool s3_ultrasonic_parse_distance_line(const char *line, float *distance_cm)
{
    if (line == NULL || distance_cm == NULL) {
        return false;
    }
    if (strncmp(line, "US:", 3) != 0) {
        return false;
    }

    char *end_ptr = NULL;
    float value = strtof(line + 3, &end_ptr);
    if (end_ptr == line + 3) {
        return false;
    }

    while (*end_ptr == ' ' || *end_ptr == '\t') {
        end_ptr++;
    }
    if (*end_ptr != '\0') {
        return false;
    }

    *distance_cm = value;
    return true;
}

bool s3_ultrasonic_parse_radar_line(const char *line, s3_radar_state_t *state)
{
    if (line == NULL || state == NULL) {
        return false;
    }
    if (strncmp(line, "RD:", 3) != 0) {
        return false;
    }

    memset(state, 0, sizeof(*state));
    state->nearest_zone = -1;

    const char *cursor = line + 3;
    char *end_ptr = NULL;
    unsigned long mask = strtoul(cursor, &end_ptr, 0);
    if (end_ptr == cursor || mask > 0xFF || *end_ptr != ':') {
        return false;
    }
    state->detected_mask = (uint8_t)mask;
    cursor = end_ptr + 1;

    for (int i = 0; i < S3_RADAR_ZONE_COUNT; ++i) {
        unsigned long distance = strtoul(cursor, &end_ptr, 10);
        if (end_ptr == cursor || distance > UINT16_MAX) {
            return false;
        }

        state->distance_mm[i] = (uint16_t)distance;
        if ((state->detected_mask & (1U << i)) != 0 && distance > 0) {
            if (state->nearest_zone < 0 || distance < state->nearest_distance_mm) {
                state->nearest_zone = i;
                state->nearest_distance_mm = (uint16_t)distance;
            }
        }

        if (i < (S3_RADAR_ZONE_COUNT - 1)) {
            if (*end_ptr != ',') {
                return false;
            }
            cursor = end_ptr + 1;
        } else {
            while (*end_ptr == ' ' || *end_ptr == '\t') {
                end_ptr++;
            }
            if (*end_ptr != '\0') {
                return false;
            }
        }
    }

    if (state->detected_mask != 0 && state->nearest_zone < 0) {
        return false;
    }

    return true;
}

int s3_ultrasonic_format_k230_distance(char *buffer, size_t buffer_size, float distance_cm)
{
    if (buffer == NULL || buffer_size == 0) {
        return -1;
    }
    if (distance_cm > 0.0f) {
        return snprintf(buffer, buffer_size, "DIST:%.1f\n", (double)distance_cm);
    }
    return snprintf(buffer, buffer_size, "DIST:-1\n");
}

esp_err_t s3_ultrasonic_set_radar_enabled(bool enabled)
{
    portENTER_CRITICAL(&s_radar_lock);
    s_radar_enabled = enabled;
    s_last_radar_announce_tick = 0;
    s_last_radar_zone = -1;
    portEXIT_CRITICAL(&s_radar_lock);

    ESP_LOGI(TAG, "Radar locating %s", enabled ? "enabled" : "disabled");
    if (enabled) {
        s3_radar_speak_latest_or_wait();
    } else {
        voice_dialog_speak_text("雷达定位已关闭");
    }
    return ESP_OK;
}

bool s3_ultrasonic_get_radar_enabled(void)
{
    bool enabled = false;
    portENTER_CRITICAL(&s_radar_lock);
    enabled = s_radar_enabled;
    portEXIT_CRITICAL(&s_radar_lock);
    return enabled;
}

static bool s3_radar_should_announce(int zone)
{
    TickType_t now = xTaskGetTickCount();
    bool should_announce = false;

    portENTER_CRITICAL(&s_radar_lock);
    if (s_radar_enabled &&
        (s_last_radar_announce_tick == 0 ||
         (now - s_last_radar_announce_tick) >= pdMS_TO_TICKS(S3_RADAR_ANNOUNCE_COOLDOWN_MS))) {
        s_last_radar_announce_tick = now;
        s_last_radar_zone = zone;
        should_announce = true;
    }
    portEXIT_CRITICAL(&s_radar_lock);

    return should_announce;
}

static void s3_radar_handle_state(const s3_radar_state_t *state)
{
    if (state == NULL || state->nearest_zone < 0 ||
        state->nearest_zone >= S3_RADAR_ZONE_COUNT ||
        state->nearest_distance_mm == 0) {
        return;
    }

    if (!s3_radar_should_announce(state->nearest_zone)) {
        return;
    }

    char text[96] = {0};
    int text_len = s3_radar_format_state_text(state, text, sizeof(text));
    if (text_len <= 0 || text_len >= (int)sizeof(text)) {
        ESP_LOGW(TAG, "Failed to format radar announce text");
        return;
    }

    int distance_cm = (int)((state->nearest_distance_mm + 5U) / 10U);
    ESP_LOGI(TAG,
             "Radar nearest zone=%s distance=%dcm mask=0x%02x",
             s_radar_zone_names[state->nearest_zone],
             distance_cm,
             state->detected_mask);
    voice_dialog_speak_text(text);
}

static void s3_ultrasonic_handle_line(char *line)
{
    s3_radar_state_t radar_state = {0};
    if (s3_ultrasonic_parse_radar_line(line, &radar_state)) {
        s3_radar_cache_state(&radar_state);
        s3_radar_handle_state(&radar_state);
        return;
    }

    float distance_cm = 0.0f;
    if (!s3_ultrasonic_parse_distance_line(line, &distance_cm)) {
        ESP_LOGW(TAG, "Ignored invalid S3 line: %s", line);
        return;
    }

    esp_err_t ret = k230_nav_send_distance_cm(distance_cm);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "S3 distance %.1f cm forwarded to K230", (double)distance_cm);
    } else {
        ESP_LOGW(TAG, "Failed to forward S3 distance %.1f cm: %s",
                 (double)distance_cm,
                 esp_err_to_name(ret));
    }
}

static void s3_ultrasonic_uart_task(void *arg)
{
    (void)arg;

    uint8_t rx_buffer[64] = {0};
    char line[S3_ULTRASONIC_LINE_MAX] = {0};
    size_t line_len = 0;

    while (1) {
        int bytes_read = uart_read_bytes(BSP_S3_ULTRASONIC_UART_PORT,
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
                    s3_ultrasonic_handle_line(line);
                }
                line_len = 0;
                continue;
            }

            if (line_len < (sizeof(line) - 1)) {
                line[line_len++] = ch;
            } else {
                ESP_LOGW(TAG, "S3 ultrasonic line too long, dropping");
                line_len = 0;
            }
        }
    }
}

esp_err_t s3_ultrasonic_start(void)
{
    if (s_started) {
        return ESP_OK;
    }

    voice_dialog_register_radar_command_callback(s3_radar_command_callback);

    uart_config_t uart_config = {
        .baud_rate = BSP_S3_ULTRASONIC_UART_BAUD_RATE,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk = UART_SCLK_DEFAULT,
    };

    esp_err_t ret = uart_param_config(BSP_S3_ULTRASONIC_UART_PORT, &uart_config);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = uart_set_pin(BSP_S3_ULTRASONIC_UART_PORT,
                       BSP_S3_ULTRASONIC_UART_TX_GPIO,
                       BSP_S3_ULTRASONIC_UART_RX_GPIO,
                       UART_PIN_NO_CHANGE,
                       UART_PIN_NO_CHANGE);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = uart_driver_install(BSP_S3_ULTRASONIC_UART_PORT,
                              S3_ULTRASONIC_RX_BUFFER_SIZE,
                              0,
                              0,
                              NULL,
                              0);
    if (ret == ESP_ERR_INVALID_STATE) {
        ret = ESP_OK;
    }
    if (ret != ESP_OK) {
        return ret;
    }

    BaseType_t ok = xTaskCreate(s3_ultrasonic_uart_task,
                                "s3_ultrasonic_uart",
                                S3_ULTRASONIC_TASK_STACK,
                                NULL,
                                S3_ULTRASONIC_TASK_PRIORITY,
                                NULL);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    s_started = true;
    ESP_LOGI(TAG,
             "S3 ultrasonic UART ready: UART%d RX=GPIO%d baud=%d",
             BSP_S3_ULTRASONIC_UART_PORT,
             BSP_S3_ULTRASONIC_UART_RX_GPIO,
             BSP_S3_ULTRASONIC_UART_BAUD_RATE);

    return ESP_OK;
}
