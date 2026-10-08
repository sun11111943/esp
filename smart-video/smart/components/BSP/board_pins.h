#ifndef __BOARD_PINS_H__
#define __BOARD_PINS_H__

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "driver/uart.h"

#if !CONFIG_IDF_TARGET_ESP32P4
#warning "board_pins.h defaults are tuned for ESP32-P4."
#endif

/*
 * Default mapping for ESP32-P4-Function-EV-Board v1.4 J1 header.
 * GPIO0/GPIO1/GPIO45 are NC by default on this board revision.
 * GPIO37/GPIO38 are kept free for UART0 console.
 */

#ifndef BSP_LED_GPIO
#define BSP_LED_GPIO GPIO_NUM_24
#endif

#ifndef BSP_DHT11_GPIO
#define BSP_DHT11_GPIO GPIO_NUM_25
#endif

#ifndef BSP_MQ2_ADC_GPIO
#define BSP_MQ2_ADC_GPIO GPIO_NUM_23
#endif

#ifndef BSP_MAX30102_I2C_PORT
#define BSP_MAX30102_I2C_PORT I2C_NUM_0
#endif

#ifndef BSP_MAX30102_I2C_SDA_GPIO
#define BSP_MAX30102_I2C_SDA_GPIO GPIO_NUM_7
#endif

#ifndef BSP_MAX30102_I2C_SCL_GPIO
#define BSP_MAX30102_I2C_SCL_GPIO GPIO_NUM_8
#endif

#ifndef BSP_OLED_I2C_PORT
#define BSP_OLED_I2C_PORT BSP_MAX30102_I2C_PORT
#endif

#ifndef BSP_OLED_I2C_SDA_GPIO
#define BSP_OLED_I2C_SDA_GPIO BSP_MAX30102_I2C_SDA_GPIO
#endif

#ifndef BSP_OLED_I2C_SCL_GPIO
#define BSP_OLED_I2C_SCL_GPIO BSP_MAX30102_I2C_SCL_GPIO
#endif

#ifndef BSP_OLED_I2C_ADDRESS
#define BSP_OLED_I2C_ADDRESS 0x3C
#endif

#ifndef BSP_MPU6050_I2C_PORT
#define BSP_MPU6050_I2C_PORT I2C_NUM_1
#endif

#ifndef BSP_MPU6050_I2C_SDA_GPIO
#define BSP_MPU6050_I2C_SDA_GPIO GPIO_NUM_26
#endif

#ifndef BSP_MPU6050_I2C_SCL_GPIO
#define BSP_MPU6050_I2C_SCL_GPIO GPIO_NUM_27
#endif

#ifndef BSP_MPU6050_I2C_ADDRESS
#define BSP_MPU6050_I2C_ADDRESS 0x68
#endif

#ifndef BSP_LD2410B_OUT_GPIO
#define BSP_LD2410B_OUT_GPIO GPIO_NUM_22
#endif

#ifndef BSP_ATGM336H_UART_PORT
#define BSP_ATGM336H_UART_PORT UART_NUM_1
#endif

#ifndef BSP_ATGM336H_UART_TX_GPIO
#define BSP_ATGM336H_UART_TX_GPIO GPIO_NUM_47
#endif

#ifndef BSP_ATGM336H_UART_RX_GPIO
#define BSP_ATGM336H_UART_RX_GPIO GPIO_NUM_46
#endif

#ifndef BSP_ATGM336H_UART_BAUD_RATE
#define BSP_ATGM336H_UART_BAUD_RATE 9600
#endif

/* ---- Audio I2S (ES8311 codec) ---- */
#ifndef BSP_I2S_SCLK_GPIO
#define BSP_I2S_SCLK_GPIO      GPIO_NUM_12
#endif

#ifndef BSP_I2S_MCLK_GPIO
#define BSP_I2S_MCLK_GPIO      GPIO_NUM_13
#endif

#ifndef BSP_I2S_LCLK_GPIO
#define BSP_I2S_LCLK_GPIO      GPIO_NUM_10
#endif

#ifndef BSP_I2S_DOUT_GPIO
#define BSP_I2S_DOUT_GPIO      GPIO_NUM_9
#endif

#ifndef BSP_I2S_DIN_GPIO
#define BSP_I2S_DIN_GPIO       GPIO_NUM_11
#endif

#ifndef BSP_PA_ENABLE_GPIO
#define BSP_PA_ENABLE_GPIO     GPIO_NUM_53
#endif

/* ---- Camera (SC2336 via MIPI-CSI) ---- */
#ifndef CAM_SCCB_SDA_GPIO
#define CAM_SCCB_SDA_GPIO       GPIO_NUM_7
#endif

#ifndef CAM_SCCB_SCL_GPIO
#define CAM_SCCB_SCL_GPIO       GPIO_NUM_8
#endif

#ifndef CAM_RESET_GPIO
#define CAM_RESET_GPIO          -1      /* not connected on this board */
#endif

#ifndef CAM_PWDN_GPIO
#define CAM_PWDN_GPIO           -1      /* not connected on this board */
#endif

#endif
