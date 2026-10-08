#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "hcsr04.h"

static const char *TAG = "app";

/* ---- 默认引脚分配（按实际接线修改） ---- */
#define FRONT_TRIG_PIN    GPIO_NUM_22
#define FRONT_ECHO_PIN    GPIO_NUM_21
#define GROUND_TRIG_PIN   GPIO_NUM_4
#define GROUND_ECHO_PIN   GPIO_NUM_23

/* ---- 报警阈值（cm） ---- */
#define FRONT_WARN_CM     50.0f    // 前方 < 50cm 报警
#define GROUND_LOW_CM     30.0f    // 地面距离过近（头低得太低）
#define GROUND_HIGH_CM    150.0f   // 地面距离过远（可能悬空/台阶）

/* ---- 传感器配置 ---- */
static const hcsr04_config_t front_sensor = {
    .trig_pin = FRONT_TRIG_PIN,
    .echo_pin = FRONT_ECHO_PIN,
};

static const hcsr04_config_t ground_sensor = {
    .trig_pin = GROUND_TRIG_PIN,
    .echo_pin = GROUND_ECHO_PIN,
};

/**
 * 统一检测任务 — 顺序触发两个传感器，避免超声波互相干扰
 */
static void sensor_task(void *arg)
{
    while (1) {
        /* --- 前方传感器 --- */
        float front_dist = hcsr04_measure_filtered_cm(&front_sensor);
        if (front_dist > 0) {
            if (front_dist < FRONT_WARN_CM) {
                ESP_LOGE(TAG, "[前方] ⚠ 警告！距离 %.1f cm", front_dist);
            } else {
                ESP_LOGI(TAG, "[前方] 距离 %.1f cm", front_dist);
            }
        }

        /* 间隔 100ms，等前方超声波消散后再触发下方 */
        vTaskDelay(pdMS_TO_TICKS(100));

        /* --- 地面传感器 --- */
        float ground_dist = hcsr04_measure_filtered_cm(&ground_sensor);
        if (ground_dist > 0) {
            if (ground_dist < GROUND_LOW_CM) {
                ESP_LOGE(TAG, "[地面] ⚠ 头部过低！距离 %.1f cm", ground_dist);
            } else if (ground_dist > GROUND_HIGH_CM) {
                ESP_LOGE(TAG, "[地面] ⚠ 注意！距离过远 %.1f cm（可能有台阶）", ground_dist);
            } else {
                ESP_LOGI(TAG, "[地面] 距离 %.1f cm", ground_dist);
            }
        }

        /* 整体循环间隔 200ms */
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== 导盲帽超声波系统启动 ===");

    /* 初始化两路传感器 */
    esp_err_t ret1 = hcsr04_init(&front_sensor);
    esp_err_t ret2 = hcsr04_init(&ground_sensor);

    if (ret1 != ESP_OK || ret2 != ESP_OK) {
        ESP_LOGE(TAG, "传感器初始化失败！");
        return;
    }

    /* 创建统一检测任务 */
    xTaskCreate(sensor_task, "sensor_task", 4096, NULL, 5, NULL);

    ESP_LOGI(TAG, "前方传感器: TRIG=GPIO%d, ECHO=GPIO%d",
             FRONT_TRIG_PIN, FRONT_ECHO_PIN);
    ESP_LOGI(TAG, "地面传感器: TRIG=GPIO%d, ECHO=GPIO%d",
             GROUND_TRIG_PIN, GROUND_ECHO_PIN);
    ESP_LOGI(TAG, "前方报警阈值: %.0f cm | 地面正常范围: %.0f~%.0f cm",
             FRONT_WARN_CM, GROUND_LOW_CM, GROUND_HIGH_CM);
}
