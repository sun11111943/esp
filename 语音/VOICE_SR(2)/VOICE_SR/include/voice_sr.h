#ifndef __VOICE_SR_H__
#define __VOICE_SR_H__

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VOICE_STATE_IDLE = 0,
    VOICE_STATE_ACTIVE,
    VOICE_STATE_RECORDING,
    VOICE_STATE_PROCESSING,
} voice_sr_state_t;

typedef void (*voice_result_cb_t)(const char *text, esp_err_t err);
typedef void (*voice_state_cb_t)(voice_sr_state_t state);
typedef void (*voice_keyword_cb_t)(const char *keyword, const char *full_text);

esp_err_t voice_sr_init(void);
esp_err_t voice_sr_start(void);
esp_err_t voice_sr_stop(void);
bool voice_sr_is_recording(void);
voice_sr_state_t voice_sr_get_state(void);
void voice_sr_register_result_callback(voice_result_cb_t cb);
void voice_sr_register_state_callback(voice_state_cb_t cb);
void voice_sr_register_keyword_callback(voice_keyword_cb_t cb);

#ifdef __cplusplus
}
#endif

#endif
