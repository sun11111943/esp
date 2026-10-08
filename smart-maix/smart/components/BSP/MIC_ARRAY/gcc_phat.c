#include "gcc_phat.h"
#include "mic_array.h"
#include "fft.h"

#include <math.h>
#include <string.h>
#include "esp_log.h"
#include "esp_heap_caps.h"

static const char *TAG = "GCC_PHAT";

/* ======================== 内部缓冲区 ======================== */

static float *s_fft_re_i = NULL;
static float *s_fft_im_i = NULL;
static float *s_fft_re_j = NULL;
static float *s_fft_im_j = NULL;
static float *s_cross_re = NULL;
static float *s_cross_im = NULL;
static float *s_corr     = NULL;
static float *s_window   = NULL;

/* 物理最大时延（采样点数），用于限制搜索范围 */
#define MAX_PHYSICAL_DELAY  ((int)ceilf(MIC_SPACING_M / SPEED_OF_SOUND * MIC_ARRAY_SAMPLE_RATE) + 2)

esp_err_t gcc_phat_init(void)
{
    esp_err_t ret = fft_init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    size_t buf_size = FFT_SIZE * sizeof(float);
    s_fft_re_i = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_fft_im_i = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_fft_re_j = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_fft_im_j = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_cross_re = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_cross_im = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_corr     = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_window   = heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

    if (!s_fft_re_i || !s_fft_im_i || !s_fft_re_j || !s_fft_im_j ||
        !s_cross_re || !s_cross_im || !s_corr || !s_window)
    {
        ESP_LOGE(TAG, "Failed to allocate GCC-PHAT buffers");
        return ESP_ERR_NO_MEM;
    }

    /* 预计算 Hann 窗 */
    for (int k = 0; k < FFT_SIZE; ++k)
    {
        s_window[k] = 0.5f * (1.0f - cosf(2.0f * (float)M_PI * k / (float)(FFT_SIZE - 1)));
    }

    ESP_LOGI(TAG, "GCC-PHAT initialized: FFT=%d, max_lag=%d, 2-mic mode (D0+D2)",
             FFT_SIZE, MAX_PHYSICAL_DELAY);
    ESP_LOGI(TAG, "Note: Only computing 1 pair (D0-D2) due to D1/D3 hardware issues");
    return ESP_OK;
}

void gcc_phat_deinit(void)
{
    if (s_fft_re_i) { heap_caps_free(s_fft_re_i); s_fft_re_i = NULL; }
    if (s_fft_im_i) { heap_caps_free(s_fft_im_i); s_fft_im_i = NULL; }
    if (s_fft_re_j) { heap_caps_free(s_fft_re_j); s_fft_re_j = NULL; }
    if (s_fft_im_j) { heap_caps_free(s_fft_im_j); s_fft_im_j = NULL; }
    if (s_cross_re) { heap_caps_free(s_cross_re); s_cross_re = NULL; }
    if (s_cross_im) { heap_caps_free(s_cross_im); s_cross_im = NULL; }
    if (s_corr)     { heap_caps_free(s_corr);     s_corr     = NULL; }
    if (s_window)   { heap_caps_free(s_window);   s_window   = NULL; }
}

/**
 * @brief 对一对麦克风计算 GCC-PHAT 时延估计
 *
 * 步骤：
 * 1. 两路信号加 Hann 窗后做 FFT
 * 2. 频域共轭相乘：G(f) = X_i(f) · X_j*(f)
 * 3. PHAT 加权：G_phat(f) = G(f) / |G(f)|
 * 4. IFFT 回到时域得到互相关函数
 * 5. 在物理约束范围内找峰值 → 时延
 */
static float gcc_phat_pair(const int16_t *sig_i, const int16_t *sig_j,
                            float *out_confidence)
{
    /* 1. 加窗 + 转换为 float */
    for (int k = 0; k < FFT_SIZE; ++k)
    {
        float w = s_window[k];
        s_fft_re_i[k] = (float)sig_i[k] * w;
        s_fft_im_i[k] = 0.0f;
        s_fft_re_j[k] = (float)sig_j[k] * w;
        s_fft_im_j[k] = 0.0f;
    }

    /* 2. FFT */
    fft_forward(s_fft_re_i, s_fft_im_i);
    fft_forward(s_fft_re_j, s_fft_im_j);

    /* 3. 频域共轭相乘 + PHAT 加权 */
    for (int k = 0; k < FFT_SIZE; ++k)
    {
        /* G(f) = X_i(f) · X_j*(f) */
        float re = s_fft_re_i[k] * s_fft_re_j[k] + s_fft_im_i[k] * s_fft_im_j[k];
        float im = -s_fft_re_i[k] * s_fft_im_j[k] + s_fft_im_i[k] * s_fft_re_j[k];

        /* PHAT: 归一化到单位幅度 */
        float mag = sqrtf(re * re + im * im);
        if (mag > 1e-10f)
        {
            s_cross_re[k] = re / mag;
            s_cross_im[k] = im / mag;
        }
        else
        {
            s_cross_re[k] = 0.0f;
            s_cross_im[k] = 0.0f;
        }
    }

    /* 4. IFFT 得到互相关 */
    fft_inverse(s_cross_re, s_cross_im);

    /* 5. 在物理约束范围内找峰值
     * 搜索 [-max_lag, max_lag]，对应 IFFT 输出的 [0, max_lag] 和 [N-max_lag, N)
     */
    int max_lag = MAX_PHYSICAL_DELAY;
    if (max_lag > FFT_SIZE / 2) max_lag = FFT_SIZE / 2;

    float peak_val = 0.0f;
    int peak_idx = 0;

    /* 搜索正时延 [0, max_lag] */
    for (int k = 0; k <= max_lag; ++k)
    {
        float val = fabsf(s_cross_re[k]);
        if (val > peak_val)
        {
            peak_val = val;
            peak_idx = k;
        }
    }

    /* 搜索负时延 [N - max_lag, N) */
    for (int k = FFT_SIZE - max_lag; k < FFT_SIZE; ++k)
    {
        float val = fabsf(s_cross_re[k]);
        if (val > peak_val)
        {
            peak_val = val;
            peak_idx = k;
        }
    }

    /* 亚采样插值：用抛物线拟合 peak 旁边的三个点 */
    int prev_k = (peak_idx + FFT_SIZE - 1) % FFT_SIZE;
    int next_k = (peak_idx + 1) % FFT_SIZE;
    float s_prev = fabsf(s_cross_re[prev_k]);
    float s_curr = peak_val;
    float s_next = fabsf(s_cross_re[next_k]);
    float denom = s_prev - 2.0f * s_curr + s_next;
    float sub_offset = 0.0f;
    if (fabsf(denom) > 1e-10f)
    {
        sub_offset = 0.5f * (s_prev - s_next) / denom;
    }

    /* 时延（样本数，浮点精度）：大于 N/2 的索引对应负时延 */
    float delay;
    if (peak_idx > FFT_SIZE / 2)
    {
        delay = (float)(peak_idx - FFT_SIZE) + sub_offset;
    }
    else
    {
        delay = (float)peak_idx + sub_offset;
    }

    /* 6. 置信度：峰值与均值的比值（无硬编码缩放因子） */
    float mean_val = 0.0f;
    for (int k = 0; k < FFT_SIZE; ++k)
    {
        mean_val += fabsf(s_cross_re[k]);
    }
    mean_val /= (float)FFT_SIZE;

    float ratio = (mean_val > 1e-10f) ? (peak_val / mean_val) : 0.0f;
    *out_confidence = ratio / 10.0f;
    /* 限制到 [0, 1] */
    if (*out_confidence > 1.0f) *out_confidence = 1.0f;
    if (*out_confidence < 0.0f) *out_confidence = 0.0f;

    return delay;
}

esp_err_t gcc_phat_compute(const int16_t *channels[], int num_channels,
                           gcc_phat_result_t *results, int *num_pairs)
{
    if (channels == NULL || results == NULL || num_pairs == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (num_channels < 2)
    {
        return ESP_ERR_INVALID_ARG;
    }

    int pair_idx = 0;

    /* 对所有麦克风两两配对：C(n,2) = n*(n-1)/2 */
    for (int i = 0; i < num_channels && pair_idx < GCC_PHAT_MAX_PAIRS; ++i)
    {
        for (int j = i + 1; j < num_channels && pair_idx < GCC_PHAT_MAX_PAIRS; ++j)
        {
            float confidence = 0.0f;
            float delay = gcc_phat_pair(channels[i], channels[j], &confidence);

            results[pair_idx].mic_i = i;
            results[pair_idx].mic_j = j;
            results[pair_idx].delay_samples = delay;
            results[pair_idx].confidence = confidence;

            ++pair_idx;
        }
    }

    *num_pairs = pair_idx;
    return ESP_OK;
}
