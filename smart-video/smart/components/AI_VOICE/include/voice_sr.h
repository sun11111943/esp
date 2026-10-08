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
    VOICE_STATE_SPEAKING,
} voice_sr_state_t;

typedef void (*voice_state_cb_t)(voice_sr_state_t state);

esp_err_t voice_sr_init(void);
esp_err_t voice_sr_start(void);
esp_err_t voice_sr_stop(void);
esp_err_t voice_sr_deinit(void);

bool voice_sr_is_recording(void);
voice_sr_state_t voice_sr_get_state(void);
void voice_sr_register_state_callback(voice_state_cb_t cb);

/* 打断当前播报（唤醒词打断用） */
void voice_sr_interrupt_speaking(void);

#ifdef __cplusplus
}
#endif

#endif /* __VOICE_SR_H__ */
