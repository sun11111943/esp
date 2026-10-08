#pragma once

#include "driver/gpio.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * HC-SR04 超声波传感器配置
 */
typedef struct {
    gpio_num_t trig_pin;   // TRIG 引脚
    gpio_num_t echo_pin;   // ECHO 引脚
} hcsr04_config_t;

/**
 * 初始化 HC-SR04 传感器
 * 配置 TRIG 为输出、ECHO 为输入
 *
 * @param config 传感器引脚配置
 * @return ESP_OK 成功
 */
esp_err_t hcsr04_init(const hcsr04_config_t *config);

/**
 * 测量距离（单位：cm）
 * 发送超声波脉冲，测量回波时间，计算距离
 * 有效范围约 2~400cm，超出范围返回 -1
 *
 * @param config 传感器引脚配置
 * @return 距离值（cm），超时返回 -1
 */
float hcsr04_measure_cm(const hcsr04_config_t *config);

/**
 * 带滤波的距离测量（3次取最大值，过滤 TRIG-ECHO 串扰）
 *
 * @param config 传感器引脚配置
 * @return 距离值（cm），全部超时返回 -1
 */
float hcsr04_measure_filtered_cm(const hcsr04_config_t *config);

#ifdef __cplusplus
}
#endif
