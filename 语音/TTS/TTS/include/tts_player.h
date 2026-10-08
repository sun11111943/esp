#ifndef __TTS_PLAYER_H__
#define __TTS_PLAYER_H__

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t tts_player_init(void);
esp_err_t tts_player_deinit(void);
esp_err_t tts_player_speak(const char *text);
bool tts_player_is_speaking(void);

#ifdef __cplusplus
}
#endif

#endif
