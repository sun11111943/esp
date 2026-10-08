#ifndef __IFLYTEK_TTS_H__
#define __IFLYTEK_TTS_H__

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*tts_audio_cb_t)(const int16_t *pcm_data, size_t samples);

typedef struct {
    const char *app_id;
    const char *api_key;
    const char *api_secret;
    const char *ws_url;
} iflytek_tts_config_t;

esp_err_t iflytek_tts_init(const iflytek_tts_config_t *config);
esp_err_t iflytek_tts_speak(const char *text);
bool iflytek_tts_is_speaking(void);
void iflytek_tts_stop(void);
void iflytek_tts_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* __IFLYTEK_TTS_H__ */
