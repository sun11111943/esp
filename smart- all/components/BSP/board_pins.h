#ifndef __BOARD_PINS_H__
#define __BOARD_PINS_H__

#include "driver/gpio.h"

/*
 * ============================================================
 *  统一引脚分配表 — ESP32-S3
 * ============================================================
 *
 *  功能              | GPIO | 方向     | 备注
 *  ----------------- | ---- | -------- | --------------------
 *  HC-SR04 前方 TRIG |   7  | Output   | 超声波触发
 *  HC-SR04 前方 ECHO |   8  | Input    | 超声波回波
 *  HC-SR04 地面 TRIG |   9  | Output   | 超声波触发
 *  HC-SR04 地面 ECHO |  10  | Input    | 超声波回波
 *  I2S MIC BCLK      |   2  | I2S      | 麦克风阵列位时钟
 *  I2S MIC WS        |   3  | I2S      | 麦克风阵列字选择
 *  I2S MIC D0        |   4  | I2S Data | 前方麦克风 (正常)
 *  I2S MIC D2        |   6  | I2S Data | 后方麦克风 (正常)
 *  SK9822 LED CLK    |  14  | Output   | LED 灯环时钟
 *  SK9822 LED DAT    |  15  | Output   | LED 灯环数据
 *  YDLIDAR UART1 RX  |  18  | UART RX  | 雷达串口接收
 *
 *  注意: D1/D3 芯片损坏，未分配引脚
 * ============================================================
 */

/* ---- HC-SR04 超声波传感器 ---- */
#ifndef FRONT_TRIG_PIN
#define FRONT_TRIG_PIN    GPIO_NUM_7
#endif

#ifndef FRONT_ECHO_PIN
#define FRONT_ECHO_PIN    GPIO_NUM_8
#endif

#ifndef GROUND_TRIG_PIN
#define GROUND_TRIG_PIN   GPIO_NUM_9
#endif

#ifndef GROUND_ECHO_PIN
#define GROUND_ECHO_PIN   GPIO_NUM_10
#endif

/* ---- I2S 麦克风阵列 ---- */
#ifndef BSP_I2S_MIC_BCLK
#define BSP_I2S_MIC_BCLK  GPIO_NUM_2
#endif

#ifndef BSP_I2S_MIC_WS
#define BSP_I2S_MIC_WS    GPIO_NUM_3
#endif

#ifndef BSP_I2S_MIC_D0
#define BSP_I2S_MIC_D0    GPIO_NUM_4
#endif

#ifndef BSP_I2S_MIC_D2
#define BSP_I2S_MIC_D2    GPIO_NUM_6
#endif

/* D1/D3 芯片损坏，分配远离其他功能的引脚避免冲突 */
#ifndef BSP_I2S_MIC_D1
#define BSP_I2S_MIC_D1    GPIO_NUM_16
#endif

#ifndef BSP_I2S_MIC_D3
#define BSP_I2S_MIC_D3    GPIO_NUM_17
#endif

/* ---- SK9822 LED 灯环 ---- */
#ifndef BSP_LED_CLK
#define BSP_LED_CLK  GPIO_NUM_14
#endif

#ifndef BSP_LED_DAT
#define BSP_LED_DAT  GPIO_NUM_15
#endif

/* ---- YDLIDAR X2 UART ---- */
#ifndef YDLIDAR_RX_PIN
#define YDLIDAR_RX_PIN    GPIO_NUM_18
#endif

#ifndef YDLIDAR_UART_PORT
#define YDLIDAR_UART_PORT  1
#endif

#ifndef YDLIDAR_BAUD_RATE
#define YDLIDAR_BAUD_RATE  115200
#endif

#endif /* __BOARD_PINS_H__ */
