#ifndef __V100C_H__
#define __V100C_H__

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    V100C_CALL_IDLE = 0,
    V100C_CALL_DIALING,
    V100C_CALL_RINGING,
    V100C_CALL_ACTIVE,
    V100C_CALL_RELEASED,
} v100c_call_state_t;

typedef void (*v100c_event_cb_t)(v100c_call_state_t state, const char *phone_number);

esp_err_t V100C_Init(void);
void V100C_Task_Run(void *pvParameters);

esp_err_t V100C_MakeCall(const char *phone_number);
esp_err_t V100C_SendSMS(const char *phone_number, const char *message_hex);
esp_err_t V100C_AnswerCall(void);
esp_err_t V100C_HangupCall(void);

v100c_call_state_t V100C_GetCallState(void);
void V100C_RegisterCallback(v100c_event_cb_t callback);

#ifdef __cplusplus
}
#endif

#endif
