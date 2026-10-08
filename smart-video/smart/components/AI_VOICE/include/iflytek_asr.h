#ifndef __IFLYTEK_ASR_H__
#define __IFLYTEK_ASR_H__

#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *app_id;
    const char *api_key;
    const char *api_secret;
} iflytek_asr_config_t;

esp_err_t iflytek_asr_init(const iflytek_asr_config_t *config);

/**
 * @brief 识别音频数据（阻塞直到识别完成或超时）
 * @param audio     PCM 音频数据（16kHz, 16-bit, 单声道）
 * @param samples   采样数（不是字节数）
 * @param text_buf  识别结果输出缓冲区
 * @param buf_size  缓冲区大小
 * @return ESP_OK 成功，其他失败
 */
esp_err_t iflytek_asr_recognize(const int16_t *audio, size_t samples,
                                char *text_buf, size_t buf_size);

void iflytek_asr_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* __IFLYTEK_ASR_H__ */
