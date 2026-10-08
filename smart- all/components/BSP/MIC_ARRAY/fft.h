#ifndef __FFT_H__
#define __FFT_H__

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifndef FFT_SIZE
#define FFT_SIZE 512
#endif

/**
 * @brief 初始化 FFT 模块（预计算旋转因子）
 * @return ESP_OK 成功
 */
esp_err_t fft_init(void);

/**
 * @brief 复数 FFT（基-2 Cooley-Tukey）
 * @param re  实部数组，长度 FFT_SIZE，输入/输出
 * @param im  虚部数组，长度 FFT_SIZE，输入/输出
 */
void fft_forward(float *re, float *im);

/**
 * @brief 复数 IFFT
 * @param re  实部数组，长度 FFT_SIZE，输入/输出
 * @param im  虚部数组，长度 FFT_SIZE，输入/输出
 */
void fft_inverse(float *re, float *im);

#endif /* __FFT_H__ */
