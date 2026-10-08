#ifndef __DOA_ESTIMATION_H__
#define __DOA_ESTIMATION_H__

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "gcc_phat.h"

/* R6+1 灯环 LED 数量 */
#ifndef APA102_LED_COUNT
#define APA102_LED_COUNT  12
#endif

/* 中值滤波窗口大小 */
#define DOA_SMOOTH_WINDOW  3  /* 轻度平滑，减少 LED 闪烁 */

typedef struct
{
    float   angle_deg;        /* 方位角 [0, 360) */
    float   confidence;       /* 总置信度 [0, 1] */
    int     direction_index;  /* 最近的 LED 索引 [0, APA102_LED_COUNT-1] */
} doa_result_t;

/**
 * @brief 初始化 DOA 估计模块
 */
esp_err_t doa_init(void);

/**
 * @brief 初始化 SK9822 LED 灯环（GPIO 软件模拟）
 */
esp_err_t doa_led_init(void);

/**
 * @brief 根据 GCC-PHAT 结果估计声源方位角
 * @param gcc_results  GCC-PHAT 时延结果数组
 * @param num_pairs    结果对数
 * @param result       输出 DOA 结果
 * @return ESP_OK 成功
 */
esp_err_t doa_estimate(const gcc_phat_result_t *gcc_results, int num_pairs,
                       doa_result_t *result);

/**
 * @brief 更新灯环显示：声源方向亮绿色，相邻 LED 暗绿
 */
void doa_led_update(const doa_result_t *result);

/**
 * @brief 关闭所有 LED
 */
void doa_led_clear(void);

#endif /* __DOA_ESTIMATION_H__ */
