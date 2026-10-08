#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ydlidar.h"
#include "obstacle_detect.h"

#define HCSR04_TRIG_GPIO            GPIO_NUM_7
#define HCSR04_ECHO_GPIO            GPIO_NUM_8

#define P4_UART_PORT                UART_NUM_1
#define P4_UART_TX_GPIO             GPIO_NUM_17
#define YDLIDAR_RX_GPIO             GPIO_NUM_18
#define P4_UART_BAUD_RATE           115200

#define MEASURE_INTERVAL_MS         200
#define RADAR_REPORT_INTERVAL_MS    500
#define TRIG_PULSE_US               10
#define MAX_ECHO_US                 25000
#define MIN_ECHO_US                 120
#define SOUND_SPEED_CM_PER_US       0.0343f

#define FRAME_BUFFER_SIZE           96
#define RADAR_ZONE_COUNT            8

static const char *TAG = "S3_ULTRASONIC";

static const obstacle_zone_cfg_t s_lidar_zones[RADAR_ZONE_COUNT] = {
    { .start_angle = 337.5f, .end_angle = 22.5f,  .threshold_mm = 1000.0f },
    { .start_angle = 22.5f,  .end_angle = 67.5f,  .threshold_mm = 800.0f },
    { .start_angle = 67.5f,  .end_angle = 112.5f, .threshold_mm = 600.0f },
    { .start_angle = 112.5f, .end_angle = 157.5f, .threshold_mm = 600.0f },
    { .start_angle = 157.5f, .end_angle = 202.5f, .threshold_mm = 600.0f },
    { .start_angle = 202.5f, .end_angle = 247.5f, .threshold_mm = 600.0f },
    { .start_angle = 247.5f, .end_angle = 292.5f, .threshold_mm = 600.0f },
    { .start_angle = 292.5f, .end_angle = 337.5f, .threshold_mm = 800.0f },
};

static const char *const s_lidar_zone_names[RADAR_ZONE_COUNT] = {
    "FRONT",
    "FRONT_RIGHT",
    "RIGHT",
    "BACK_RIGHT",
    "BACK",
    "BACK_LEFT",
    "LEFT",
    "FRONT_LEFT",
};

static esp_err_t ultrasonic_init(void)
{
    gpio_config_t trig_conf = {
        .pin_bit_mask = (1ULL << HCSR04_TRIG_GPIO),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t ret = gpio_config(&trig_conf);
    if (ret != ESP_OK) {
        return ret;
    }
    gpio_set_level(HCSR04_TRIG_GPIO, 0);

    gpio_config_t echo_conf = {
        .pin_bit_mask = (1ULL << HCSR04_ECHO_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&echo_conf);
}

static float ultrasonic_measure_cm(void)
{
    gpio_set_level(HCSR04_TRIG_GPIO, 0);
    esp_rom_delay_us(2);
    gpio_set_level(HCSR04_TRIG_GPIO, 1);
    esp_rom_delay_us(TRIG_PULSE_US);
    gpio_set_level(HCSR04_TRIG_GPIO, 0);

    int64_t wait_start_us = esp_timer_get_time();
    while (gpio_get_level(HCSR04_ECHO_GPIO) == 0) {
        if ((esp_timer_get_time() - wait_start_us) > MAX_ECHO_US) {
            return -1.0f;
        }
    }

    int64_t echo_start_us = esp_timer_get_time();
    while (gpio_get_level(HCSR04_ECHO_GPIO) == 1) {
        if ((esp_timer_get_time() - echo_start_us) > MAX_ECHO_US) {
            return -1.0f;
        }
    }

    int64_t echo_end_us = esp_timer_get_time();
    float duration_us = (float)(echo_end_us - echo_start_us);
    float distance_cm = (duration_us * SOUND_SPEED_CM_PER_US) / 2.0f;

    if (duration_us < MIN_ECHO_US || distance_cm < 2.0f || distance_cm > 400.0f) {
        return -1.0f;
    }
    return distance_cm;
}

static void sort_float(float *values, int count)
{
    for (int i = 0; i < count - 1; ++i) {
        for (int j = 0; j < count - i - 1; ++j) {
            if (values[j] > values[j + 1]) {
                float tmp = values[j];
                values[j] = values[j + 1];
                values[j + 1] = tmp;
            }
        }
    }
}

static float ultrasonic_measure_filtered_cm(void)
{
    enum { SAMPLE_COUNT = 5 };
    float samples[SAMPLE_COUNT] = {0};
    int valid_count = 0;

    for (int i = 0; i < SAMPLE_COUNT; ++i) {
        float distance = ultrasonic_measure_cm();
        if (distance > 0.0f) {
            samples[valid_count++] = distance;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (valid_count == 0) {
        return -1.0f;
    }

    sort_float(samples, valid_count);
    return samples[valid_count / 2];
}

static esp_err_t sensor_uart_init(void)
{
    uart_config_t uart_config = {
        .baud_rate = P4_UART_BAUD_RATE,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk = UART_SCLK_DEFAULT,
    };

    esp_err_t ret = uart_param_config(P4_UART_PORT, &uart_config);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = uart_set_pin(P4_UART_PORT,
                       P4_UART_TX_GPIO,
                       YDLIDAR_RX_GPIO,
                       UART_PIN_NO_CHANGE,
                       UART_PIN_NO_CHANGE);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = uart_driver_install(P4_UART_PORT, 4096, 256, 0, NULL, 0);
    if (ret == ESP_ERR_INVALID_STATE) {
        ret = ESP_OK;
    }
    return ret;
}

static int format_ultrasonic_frame(char *buffer, size_t buffer_size, float distance_cm)
{
    if (distance_cm > 0.0f) {
        return snprintf(buffer, buffer_size, "US:%.1f\n", (double)distance_cm);
    }
    return snprintf(buffer, buffer_size, "US:-1\n");
}

static int format_radar_frame(char *buffer, size_t buffer_size, const obstacle_result_t *obs)
{
    if (buffer == NULL || buffer_size == 0 || obs == NULL || obs->num_zones < RADAR_ZONE_COUNT) {
        return -1;
    }

    uint8_t mask = 0;
    uint16_t distances[RADAR_ZONE_COUNT] = {0};
    for (int i = 0; i < RADAR_ZONE_COUNT; ++i) {
        if (obs->zones[i].detected) {
            mask |= (uint8_t)(1U << i);
            if (obs->zones[i].min_dist_mm > 0.0f && obs->zones[i].min_dist_mm < 65535.0f) {
                distances[i] = (uint16_t)(obs->zones[i].min_dist_mm + 0.5f);
            }
        }
    }

    return snprintf(buffer,
                    buffer_size,
                    "RD:0x%02X:%u,%u,%u,%u,%u,%u,%u,%u\n",
                    mask,
                    distances[0],
                    distances[1],
                    distances[2],
                    distances[3],
                    distances[4],
                    distances[5],
                    distances[6],
                    distances[7]);
}

static void ultrasonic_task(void *arg)
{
    (void)arg;

    char frame[FRAME_BUFFER_SIZE] = {0};

    while (1) {
        float distance_cm = ultrasonic_measure_filtered_cm();
        int frame_len = format_ultrasonic_frame(frame, sizeof(frame), distance_cm);
        if (frame_len > 0 && frame_len < (int)sizeof(frame)) {
            (void)uart_write_bytes(P4_UART_PORT, frame, frame_len);
        }

        if (distance_cm > 0.0f) {
            ESP_LOGI(TAG, "front distance: %.1f cm, sent: %s", (double)distance_cm, frame);
        } else {
            ESP_LOGW(TAG, "front distance invalid, sent: %s", frame);
        }

        vTaskDelay(pdMS_TO_TICKS(MEASURE_INTERVAL_MS));
    }
}

static void lidar_task(void *arg)
{
    (void)arg;

    ydlidar_config_t cfg = {
        .uart_port = P4_UART_PORT,
        .rx_pin = YDLIDAR_RX_GPIO,
        .baud_rate = P4_UART_BAUD_RATE,
        .install_uart_driver = false,
    };
    ydlidar_handle_t lidar = NULL;
    esp_err_t ret = ydlidar_init(&cfg, &lidar);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "YDLIDAR init failed: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    static ydlidar_point_t points[YDLIDAR_MAX_POINTS];
    obstacle_result_t obs = {0};
    char frame[FRAME_BUFFER_SIZE] = {0};

    while (1) {
        size_t count = 0;
        ret = ydlidar_get_scan(lidar, points, YDLIDAR_MAX_POINTS, &count, 5000);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "YDLIDAR scan timeout: %s", esp_err_to_name(ret));
            continue;
        }

        ret = obstacle_detect(points, count, s_lidar_zones, RADAR_ZONE_COUNT, &obs);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "obstacle_detect failed: %s", esp_err_to_name(ret));
            continue;
        }

        int frame_len = format_radar_frame(frame, sizeof(frame), &obs);
        if (frame_len > 0 && frame_len < (int)sizeof(frame)) {
            (void)uart_write_bytes(P4_UART_PORT, frame, frame_len);
        }

        ESP_LOGI(TAG,
                 "radar scan points=%u nearest=%.0fmm@%.0fdeg sent: %s",
                 (unsigned)count,
                 obs.global_min_dist,
                 obs.global_min_angle,
                 frame);

        if (obs.any_detected) {
            int nearest_zone = -1;
            float nearest_dist = 0.0f;
            for (int i = 0; i < RADAR_ZONE_COUNT; ++i) {
                if (!obs.zones[i].detected) {
                    continue;
                }
                if (nearest_zone < 0 || obs.zones[i].min_dist_mm < nearest_dist) {
                    nearest_zone = i;
                    nearest_dist = obs.zones[i].min_dist_mm;
                }
            }
            if (nearest_zone >= 0) {
                ESP_LOGI(TAG,
                         "radar nearest %s %.0fmm, sent: %s",
                         s_lidar_zone_names[nearest_zone],
                         nearest_dist,
                         frame);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(RADAR_REPORT_INTERVAL_MS));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "ESP32-S3 HC-SR04 and YDLIDAR transmitter");
    ESP_LOGI(TAG, "HC-SR04 TRIG=GPIO%d ECHO=GPIO%d", HCSR04_TRIG_GPIO, HCSR04_ECHO_GPIO);
    ESP_LOGI(TAG, "YDLIDAR RX=GPIO%d", YDLIDAR_RX_GPIO);
    ESP_LOGI(TAG, "P4 UART TX=GPIO%d baud=%d frames=US/RD", P4_UART_TX_GPIO, P4_UART_BAUD_RATE);

    esp_err_t ret = ultrasonic_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ultrasonic init failed: %s", esp_err_to_name(ret));
        return;
    }

    ret = sensor_uart_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "sensor UART init failed: %s", esp_err_to_name(ret));
        return;
    }

    BaseType_t ok = xTaskCreate(ultrasonic_task,
                                "ultrasonic",
                                4096,
                                NULL,
                                5,
                                NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "failed to create ultrasonic task");
    }

    ok = xTaskCreate(lidar_task,
                     "ydlidar",
                     6144,
                     NULL,
                     5,
                     NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "failed to create ydlidar task");
    }
}
