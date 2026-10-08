#pragma once
/**
 * @file ydlidar.h
 * @brief YDLIDAR X2 纯接收驱动 (ESP-IDF)
 *
 * YDLIDAR X2 无 RX 引脚, 上电即开始扫描并通过 TX 持续输出数据.
 * 本驱动只需将雷达 TX 连接到 ESP32-S3 的 RX 引脚, 纯接收解析即可.
 *
 * 接线 (ESP32-S3):
 *   YDLIDAR TX  ->  ESP32-S3 RX (默认 GPIO18, UART1)
 *   YDLIDAR VCC ->  5V
 *   YDLIDAR GND ->  GND
 */

#include "driver/uart.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YDLIDAR_MAX_POINTS  720

typedef struct {
    float    angle;
    uint16_t distance;
    uint8_t  intensity;
} ydlidar_point_t;

typedef struct {
    uart_port_t uart_port;
    int         rx_pin;
    int         baud_rate;
    bool        install_uart_driver;
} ydlidar_config_t;

typedef struct ydlidar_dev_t *ydlidar_handle_t;

#define YDLIDAR_DEFAULT_CONFIG() {                                   \
    .uart_port = (uart_port_t)(CONFIG_YDLIDAR_UART_PORT),            \
    .rx_pin    = CONFIG_YDLIDAR_RX_PIN,                              \
    .baud_rate = CONFIG_YDLIDAR_BAUD_RATE,                           \
    .install_uart_driver = true,                                      \
}

esp_err_t ydlidar_init(const ydlidar_config_t *cfg, ydlidar_handle_t *out);
esp_err_t ydlidar_get_scan(ydlidar_handle_t h, ydlidar_point_t *pts,
                           size_t max, size_t *count, uint32_t timeout_ms);
esp_err_t ydlidar_deinit(ydlidar_handle_t h);

#ifdef __cplusplus
}
#endif
