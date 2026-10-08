#include "hcsr04.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "hcsr04";

/* HC-SR04 参数 */
#define SOUND_SPEED_CM_PER_US   0.0343f   // 声速 343 m/s = 0.0343 cm/μs
#define TRIG_PULSE_US           10        // TRIG 高脉冲宽度 10μs
#define MAX_ECHO_US             25000     // 最大回波时间 ~400cm
#define MIN_ECHO_US             500       // 最小有效脉宽，过滤 TRIG-ECHO 串扰（~8.5cm）

esp_err_t hcsr04_init(const hcsr04_config_t *config)
{
    if (config == NULL) {
        ESP_LOGE(TAG, "config is NULL");
        return ESP_ERR_INVALID_ARG;
    }

    /* TRIG 引脚：推挽输出，初始低电平 */
    gpio_config_t trig_conf = {
        .pin_bit_mask = (1ULL << config->trig_pin),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t ret = gpio_config(&trig_conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TRIG gpio_config failed: %s", esp_err_to_name(ret));
        return ret;
    }
    gpio_set_level(config->trig_pin, 0);

    /* ECHO 引脚：输入，下拉（空闲低电平） */
    gpio_config_t echo_conf = {
        .pin_bit_mask = (1ULL << config->echo_pin),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ret = gpio_config(&echo_conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ECHO gpio_config failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "HC-SR04 initialized: TRIG=GPIO%d, ECHO=GPIO%d",
             config->trig_pin, config->echo_pin);
    return ESP_OK;
}

float hcsr04_measure_cm(const hcsr04_config_t *config)
{
    if (config == NULL) {
        return -1.0f;
    }

    /* 1. 发送 10μs 触发脉冲 */
    gpio_set_level(config->trig_pin, 0);
    esp_rom_delay_us(2);
    gpio_set_level(config->trig_pin, 1);
    esp_rom_delay_us(TRIG_PULSE_US);
    gpio_set_level(config->trig_pin, 0);

    /* 2. 等待 ECHO 变高（回波开始） */
    int64_t start = esp_timer_get_time();
    while (gpio_get_level(config->echo_pin) == 0) {
        if ((esp_timer_get_time() - start) > MAX_ECHO_US) {
            return -1.0f;
        }
    }
    int64_t echo_start = esp_timer_get_time();

    /* 3. 等待 ECHO 变低（回波结束） */
    while (gpio_get_level(config->echo_pin) == 1) {
        if ((esp_timer_get_time() - echo_start) > MAX_ECHO_US) {
            return -1.0f;
        }
    }
    int64_t echo_end = esp_timer_get_time();

    /* 4. 计算距离 */
    float duration_us = (float)(echo_end - echo_start);
    float distance_cm = (duration_us * SOUND_SPEED_CM_PER_US) / 2.0f;

    /* 5. 过滤噪声和不合理值 */
    if (duration_us < MIN_ECHO_US || distance_cm < 2.0f || distance_cm > 400.0f) {
        return -1.0f;
    }

    return distance_cm;
}

/* 简单冒泡排序 */
static void sort_float(float *arr, int n)
{
    for (int i = 0; i < n - 1; i++) {
        for (int j = 0; j < n - i - 1; j++) {
            if (arr[j] > arr[j + 1]) {
                float tmp = arr[j];
                arr[j] = arr[j + 1];
                arr[j + 1] = tmp;
            }
        }
    }
}

float hcsr04_measure_filtered_cm(const hcsr04_config_t *config)
{
    /* 5 次测量，取中值 */
    #define SAMPLE_COUNT 5
    float samples[SAMPLE_COUNT];
    int valid = 0;

    for (int i = 0; i < SAMPLE_COUNT; i++) {
        float d = hcsr04_measure_cm(config);
        if (d > 0) {
            samples[valid++] = d;
        }
    }

    if (valid == 0) {
        return -1.0f;
    }

    sort_float(samples, valid);
    return samples[valid / 2];  // 中值
}
