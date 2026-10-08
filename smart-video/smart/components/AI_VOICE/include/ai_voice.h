#ifndef __AI_VOICE_H__
#define __AI_VOICE_H__

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化 AI 语音交互系统
 *        包括：音频编解码器、ESP-SR 引擎、讯飞API客户端、状态机
 */
esp_err_t ai_voice_init(void);

/**
 * @brief 启动 AI 语音交互（开始监听唤醒词）
 */
esp_err_t ai_voice_start(void);

/**
 * @brief 停止 AI 语音交互
 */
esp_err_t ai_voice_stop(void);

#ifdef __cplusplus
}
#endif

#endif /* __AI_VOICE_H__ */
