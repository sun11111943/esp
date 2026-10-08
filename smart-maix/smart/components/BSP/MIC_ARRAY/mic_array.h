#ifndef __MIC_ARRAY_H__
#define __MIC_ARRAY_H__

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/* 麦克风通道数（D1/D3 芯片损坏，仅 D0+D2 共 4 通道） */
#define MIC_ARRAY_CHANNELS    4

/* 采样率 */
#define MIC_ARRAY_SAMPLE_RATE 16000

/* 每帧样本数 */
#define MIC_ARRAY_FRAME_SIZE  512

/* 物理参数（供 gcc_phat / doa_estimation 共用） */
#ifndef MIC_SPACING_M
#define MIC_SPACING_M   0.0325f   /* 相邻麦克风间距（米） */
#endif

#ifndef SPEED_OF_SOUND
#define SPEED_OF_SOUND  343.0f    /* 声速（米/秒） */
#endif

/**
 * @brief 初始化麦克风阵列（I2S TDM）
 * @return ESP_OK 成功
 */
esp_err_t mic_array_init(void);

/**
 * @brief 获取一帧多通道音频数据（阻塞式）
 *        数据写入内部 s_channel_buffers，通过 s_channel_buffers[ch] 访问
 * @param frame_size 每通道样本数
 * @param timeout_ms 超时毫秒数
 * @return ESP_OK 成功
 */
esp_err_t mic_array_read_frame(size_t frame_size, uint32_t timeout_ms);

/**
 * @brief 麦克风阵列主任务（FreeRTOS task 入口）
 *        内部循环：采集 → GCC-PHAT → DOA → LED 输出
 * @param arg 未使用
 */
void mic_array_task(void *arg);

#endif /* __MIC_ARRAY_H__ */
