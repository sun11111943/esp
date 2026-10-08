#ifndef __AUDIO_CODEC_INIT_H__
#define __AUDIO_CODEC_INIT_H__

#include "esp_err.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev.h"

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

#endif
