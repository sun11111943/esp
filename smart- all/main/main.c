/**
 * @file main.c
 * @brief 智能导盲系统 — 三合一主程序 (ESP32-S3)
 *
 * 整合三个子系统:
 *   1. HC-SR04 超声波避障（前方 + 地面）
 *   2. 麦克风阵列声源定位 (DOA) + LED 灯环指示
 *   3. YDLIDAR X2 激光雷达 360° 障碍物检测
 *
 * 各子系统以独立 FreeRTOS 任务运行，互不阻塞。
 */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#include "board_pins.h"
#include "hcsr04.h"
#include "mic_array.h"
#include "ydlidar.h"
#include "obstacle_detect.h"

static const char *TAG = "MAIN";

/* ==================================================================
 *  1. HC-SR04 超声波传感器子系统
 * ================================================================== */

/* 报警阈值（cm） */
#define FRONT_WARN_CM     50.0f
#define GROUND_LOW_CM     30.0f
#define GROUND_HIGH_CM    150.0f

static const hcsr04_config_t front_sensor = {
    .trig_pin = FRONT_TRIG_PIN,
    .echo_pin = FRONT_ECHO_PIN,
};

static const hcsr04_config_t ground_sensor = {
    .trig_pin = GROUND_TRIG_PIN,
    .echo_pin = GROUND_ECHO_PIN,
};

static void ultrasonic_task(void *arg)
{
    ESP_LOGI(TAG, "[超声波] 任务启动: 前方 TRIG=%d ECHO=%d, 地面 TRIG=%d ECHO=%d",
             FRONT_TRIG_PIN, FRONT_ECHO_PIN, GROUND_TRIG_PIN, GROUND_ECHO_PIN);

    while (1) {
        /* 前方传感器 */
        float front_dist = hcsr04_measure_filtered_cm(&front_sensor);
        if (front_dist > 0) {
            if (front_dist < FRONT_WARN_CM) {
                ESP_LOGE(TAG, "[前方] 警告！距离 %.1f cm", front_dist);
            } else {
                ESP_LOGI(TAG, "[前方] 距离 %.1f cm", front_dist);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(100));

        /* 地面传感器 */
        float ground_dist = hcsr04_measure_filtered_cm(&ground_sensor);
        if (ground_dist > 0) {
            if (ground_dist < GROUND_LOW_CM) {
                ESP_LOGE(TAG, "[地面] 头部过低！距离 %.1f cm", ground_dist);
            } else if (ground_dist > GROUND_HIGH_CM) {
                ESP_LOGE(TAG, "[地面] 注意！距离过远 %.1f cm（可能有台阶）", ground_dist);
            } else {
                ESP_LOGI(TAG, "[地面] 距离 %.1f cm", ground_dist);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

/* ==================================================================
 *  2. YDLIDAR X2 激光雷达子系统
 * ================================================================== */

static const obstacle_zone_cfg_t lidar_zones[] = {
    { .start_angle = 315, .end_angle = 45,  .threshold_mm = 1000 },  /* 前方 */
    { .start_angle = 45,  .end_angle = 135, .threshold_mm = 600 },   /* 右侧 */
    { .start_angle = 135, .end_angle = 225, .threshold_mm = 600 },   /* 后方 */
    { .start_angle = 225, .end_angle = 315, .threshold_mm = 600 },   /* 左侧 */
};

static const char *lidar_zone_names[] = { "FRONT", "RIGHT", "BACK", "LEFT" };

static void lidar_task(void *arg)
{
    ESP_LOGI(TAG, "[雷达] 初始化 YDLIDAR X2...");

    ydlidar_config_t cfg = YDLIDAR_DEFAULT_CONFIG();
    ydlidar_handle_t lidar = NULL;

    esp_err_t r = ydlidar_init(&cfg, &lidar);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "[雷达] 初始化失败: %s", esp_err_to_name(r));
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "[雷达] 等待扫描数据...");

    static ydlidar_point_t pts[YDLIDAR_MAX_POINTS];
    obstacle_result_t obs;
    size_t cnt = 0;

    while (1) {
        r = ydlidar_get_scan(lidar, pts, YDLIDAR_MAX_POINTS, &cnt, 5000);
        if (r != ESP_OK) {
            ESP_LOGW(TAG, "[雷达] 扫描超时");
            continue;
        }

        obstacle_detect(pts, cnt, lidar_zones, 4, &obs);

        if (obs.any_detected) {
            printf("[雷达障碍] ");
            for (int i = 0; i < obs.num_zones; i++) {
                if (obs.zones[i].detected) {
                    printf("%s(%.0fmm) ", lidar_zone_names[i], obs.zones[i].min_dist_mm);
                }
            }
            printf("  最近: %.0fmm @ %.0f deg\n",
                   obs.global_min_dist, obs.global_min_angle);
        }
    }
}

/* ==================================================================
 *  app_main — 系统入口
 * ================================================================== */

void app_main(void)
{
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "  智能导盲系统 — ESP32-S3 三合一");
    ESP_LOGI(TAG, "========================================");

    /* 初始化超声波传感器 */
    esp_err_t ret1 = hcsr04_init(&front_sensor);
    esp_err_t ret2 = hcsr04_init(&ground_sensor);
    if (ret1 != ESP_OK || ret2 != ESP_OK) {
        ESP_LOGE(TAG, "超声波传感器初始化失败！");
    } else {
        xTaskCreate(ultrasonic_task, "ultrasonic", 4096, NULL, 5, NULL);
        ESP_LOGI(TAG, "[超声波] 任务已创建");
    }

    /* 初始化麦克风阵列 DOA 任务 */
    BaseType_t ret_mic = xTaskCreateWithCaps(mic_array_task, "mic_array", 8192, NULL, 5, NULL,
                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ret_mic != pdPASS) {
        ESP_LOGW(TAG, "[麦克风] PSRAM 任务创建失败，使用普通内存重试");
        xTaskCreate(mic_array_task, "mic_array", 8192, NULL, 5, NULL);
    }
    ESP_LOGI(TAG, "[麦克风] DOA 任务已创建");

    /* 初始化 YDLIDAR 雷达任务 */
    xTaskCreate(lidar_task, "lidar", 4096, NULL, 5, NULL);
    ESP_LOGI(TAG, "[雷达] 任务已创建");

    ESP_LOGI(TAG, "所有子系统已启动，主任务退出");
}
