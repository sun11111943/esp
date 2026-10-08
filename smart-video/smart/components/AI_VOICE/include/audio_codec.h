#ifndef __AUDIO_CODEC_H__
#define __AUDIO_CODEC_H__

#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t audio_codec_init(void);
esp_err_t audio_codec_read(int16_t *buf, size_t samples);
esp_err_t audio_codec_write(const int16_t *buf, size_t samples);
esp_err_t audio_codec_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* __AUDIO_CODEC_H__ */
