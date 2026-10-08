#ifndef __VOICE_DIALOG_H__
#define __VOICE_DIALOG_H__

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t voice_dialog_start(void);

typedef void (*voice_dialog_radar_command_cb_t)(bool enabled);
void voice_dialog_register_radar_command_callback(voice_dialog_radar_command_cb_t callback);

/**
 * @brief 语音播报中文文本
 *
 * 使用 ESP-TTS 将中文文本合成为语音并播放。
 * 阻塞直到播放完成。可在任何任务中调用。
 *
 * @param text 要播报的中文文本（UTF-8）
 */
void voice_dialog_speak_text(const char *text);
void voice_dialog_play_test_tone(void);

#ifdef __cplusplus
}
#endif

#endif
