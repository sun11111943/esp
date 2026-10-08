#ifndef __WRISTBAND_H__
#define __WRISTBAND_H__

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WRISTBAND_LEFT  = 0,
    WRISTBAND_RIGHT = 1,
} wristband_side_t;

typedef void (*wristband_button_cb_t)(wristband_side_t side);

/**
 * @brief 初始化手环 UDP 通信组件
 *
 * 创建 UDP socket，启动接收任务和心跳任务。
 * 必须在 WiFi 连接成功后调用。
 *
 * @return ESP_OK 成功
 */
esp_err_t wristband_init(void);

/**
 * @brief 发送震动指令到指定手环
 *
 * @param side 左手或右手手环
 * @return ESP_OK 发送成功
 */
esp_err_t wristband_vibrate(wristband_side_t side);

/**
 * @brief 注册按键事件回调
 *
 * 当手环按键被按下时，回调函数会被调用。
 * 回调在接收任务上下文中执行，不应阻塞。
 *
 * @param cb 回调函数
 */
void wristband_register_button_callback(wristband_button_cb_t cb);

/**
 * @brief 查询手环是否在线
 *
 * @param side 左手或右手手环
 * @return true 在线（最近 30 秒内有通信）
 */
bool wristband_is_online(wristband_side_t side);

#ifdef __cplusplus
}
#endif

#endif /* __WRISTBAND_H__ */
