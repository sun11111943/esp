#ifndef __BOARD_PINS_H__
#define __BOARD_PINS_H__

#include "driver/gpio.h"

#if !CONFIG_IDF_TARGET_ESP32P4
#warning "board_pins.h defaults are tuned for ESP32-P4."
#endif

/* ---- I2S 麦克风阵列 (Maix R6+1) ---- */
#ifndef BSP_I2S_MIC_BCLK
#define BSP_I2S_MIC_BCLK  GPIO_NUM_2
#endif

#ifndef BSP_I2S_MIC_WS
#define BSP_I2S_MIC_WS    GPIO_NUM_3
#endif

#ifndef BSP_I2S_MIC_D0
#define BSP_I2S_MIC_D0    GPIO_NUM_54
#endif

#ifndef BSP_I2S_MIC_D1
#define BSP_I2S_MIC_D1    GPIO_NUM_21
#endif

#ifndef BSP_I2S_MIC_D2
#define BSP_I2S_MIC_D2    GPIO_NUM_48
#endif

#ifndef BSP_I2S_MIC_D3
#define BSP_I2S_MIC_D3    GPIO_NUM_22
#endif

/* ---- R6+1 板载 SK9822 LED 灯环 ---- */
#ifndef BSP_LED_CLK
#define BSP_LED_CLK  GPIO_NUM_5
#endif

#ifndef BSP_LED_DAT
#define BSP_LED_DAT  GPIO_NUM_6
#endif

#endif
