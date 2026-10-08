#ifndef __V100C_H__
#define __V100C_H__

#include "esp_err.h"
#include "driver/uart.h"

#ifdef __cplusplus
extern "C" {
#endif

// V100C 通话状态
typedef enum {
    V100C_CALL_IDLE = 0,        // 空闲状态
    V100C_CALL_DIALING,         // 拨号中
    V100C_CALL_RINGING,         // 来电响铃中
    V100C_CALL_ACTIVE,          // 通话中
    V100C_CALL_RELEASED,        // 通话结束
} v100c_call_state_t;

// V100C 事件回调函数类型
typedef void (*v100c_event_cb_t)(v100c_call_state_t state, const char *phone_number);

/**
 * @brief 初始化V100C模块
 * @return ESP_OK 成功，其他值表示失败
 */
esp_err_t V100C_Init(void);

/**
 * @brief V100C任务主函数
 * @param pvParameters FreeRTOS任务参数
 */
void V100C_Task_Run(void *pvParameters);

/**
 * @brief 拨打电话
 * @param phone_number 电话号码
 * @return ESP_OK 成功，其他值表示失败
 */
esp_err_t V100C_MakeCall(const char *phone_number);

/**
 * @brief 接听来电
 * @return ESP_OK 成功，其他值表示失败
 */
esp_err_t V100C_AnswerCall(void);

/**
 * @brief 挂断电话
 * @return ESP_OK 成功，其他值表示失败
 */
esp_err_t V100C_HangupCall(void);

/**
 * @brief 获取当前通话状态
 * @return 当前通话状态
 */
v100c_call_state_t V100C_GetCallState(void);

/**
 * @brief 发送短信
 * @param phone_number 目标手机号
 * @param message_hex 短信内容的十六进制字符串 (如 "OK" -> "4F4B")
 * @return ESP_OK 成功，其他值表示失败
 */
esp_err_t V100C_SendSMS(const char *phone_number, const char *message_hex);

/**
 * @brief 注册事件回调函数
 * @param callback 回调函数指针
 */
void V100C_RegisterCallback(v100c_event_cb_t callback);

#ifdef __cplusplus
}
#endif

#endif