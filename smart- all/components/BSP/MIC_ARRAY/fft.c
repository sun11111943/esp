#include "fft.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>
#include "esp_log.h"

static const char *TAG = "FFT";

/* 预计算的旋转因子表 */
static float s_cos_table[FFT_SIZE / 2];
static float s_sin_table[FFT_SIZE / 2];
static bool s_fft_initialized = false;

esp_err_t fft_init(void)
{
    if (s_fft_initialized)
    {
        return ESP_OK;
    }

    for (int i = 0; i < FFT_SIZE / 2; ++i)
    {
        float angle = -2.0f * (float)M_PI * (float)i / (float)FFT_SIZE;
        s_cos_table[i] = cosf(angle);
        s_sin_table[i] = sinf(angle);
    }

    s_fft_initialized = true;
    ESP_LOGI(TAG, "FFT module initialized, N=%d", FFT_SIZE);
    return ESP_OK;
}

/**
 * @brief 位反转置换
 */
static void fft_bit_reverse(float *re, float *im, int n)
{
    int j = 0;
    for (int i = 1; i < n; ++i)
    {
        int bit = n >> 1;
        while (j & bit)
        {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;

        if (i < j)
        {
            float tmp;

            tmp = re[i]; re[i] = re[j]; re[j] = tmp;
            tmp = im[i]; im[i] = im[j]; im[j] = tmp;
        }
    }
}

void fft_forward(float *re, float *im)
{
    if (!s_fft_initialized)
    {
        return;
    }

    fft_bit_reverse(re, im, FFT_SIZE);

    /* 基-2 蝶形运算 */
    for (int stage_len = 2; stage_len <= FFT_SIZE; stage_len <<= 1)
    {
        int half = stage_len >> 1;
        int step = FFT_SIZE / stage_len;

        for (int group = 0; group < FFT_SIZE; group += stage_len)
        {
            for (int k = 0; k < half; ++k)
            {
                int idx = k * step;
                float tw_re = s_cos_table[idx];
                float tw_im = s_sin_table[idx];

                int i = group + k;
                int j = i + half;

                float t_re = tw_re * re[j] - tw_im * im[j];
                float t_im = tw_re * im[j] + tw_im * re[j];

                re[j] = re[i] - t_re;
                im[j] = im[i] - t_im;
                re[i] = re[i] + t_re;
                im[i] = im[i] + t_im;
            }
        }
    }
}

void fft_inverse(float *re, float *im)
{
    if (!s_fft_initialized)
    {
        return;
    }

    /* IFFT(x) = (1/N) * conj(FFT(conj(x))) */
    for (int i = 0; i < FFT_SIZE; ++i)
    {
        im[i] = -im[i];
    }

    fft_forward(re, im);

    float inv_n = 1.0f / (float)FFT_SIZE;
    for (int i = 0; i < FFT_SIZE; ++i)
    {
        re[i] *= inv_n;
        im[i] = -im[i] * inv_n;
    }
}
