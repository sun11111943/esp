#ifndef __GCC_PHAT_H__
#define __GCC_PHAT_H__

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifndef GCC_PHAT_MAX_PAIRS
#define GCC_PHAT_MAX_PAIRS 1  /* C(2,2) = 1 对麦克风（仅 D0 和 D2） */
#endif

typedef struct
{
    int32_t mic_i;           /* 麦克风 i 索引 */
    int32_t mic_j;           /* 麦克风 j 索引 */
    float   delay_samples;   /* 时延（样本数，可为负） */
    float   confidence;      /* GCC-PHAT 峰值置信度 [0,1] */
} gcc_phat_result_t;

/**
 * @brief 初始化 GCC-PHAT 模块
 * @return ESP_OK 成功
 */
esp_err_t gcc_phat_init(void);

/**
 * @brief 释放 GCC-PHAT 模块资源
 */
void gcc_phat_deinit(void);

/**
 * @brief 对所有麦克风对计算 GCC-PHAT 时延
 * @param channels    6 通道音频数据，每通道 MIC_ARRAY_FRAME_SIZE 个 int16_t
 * @param num_channels 通道数（应为 6）
 * @param results     输出结果数组，至少 GCC_PHAT_MAX_PAIRS 个元素
 * @param num_pairs   输出实际对数
 * @return ESP_OK 成功
 */
esp_err_t gcc_phat_compute(const int16_t *channels[], int num_channels,
                           gcc_phat_result_t *results, int *num_pairs);

#endif /* __GCC_PHAT_H__ */
