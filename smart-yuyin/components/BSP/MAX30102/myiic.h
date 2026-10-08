#ifndef __MYIIC_H__
#define __MYIIC_H__

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "board_pins.h"

#ifndef MAX30102_I2C_PORT
#define MAX30102_I2C_PORT BSP_MAX30102_I2C_PORT
#endif

#ifndef MAX30102_I2C_SDA_GPIO
#define MAX30102_I2C_SDA_GPIO BSP_MAX30102_I2C_SDA_GPIO
#endif

#ifndef MAX30102_I2C_SCL_GPIO
#define MAX30102_I2C_SCL_GPIO BSP_MAX30102_I2C_SCL_GPIO
#endif

#ifndef MAX30102_I2C_FREQ_HZ
#define MAX30102_I2C_FREQ_HZ 400000
#endif

#ifndef OLED_I2C_PORT
#define OLED_I2C_PORT BSP_OLED_I2C_PORT
#endif

#ifndef OLED_I2C_SDA_GPIO
#define OLED_I2C_SDA_GPIO BSP_OLED_I2C_SDA_GPIO
#endif

#ifndef OLED_I2C_SCL_GPIO
#define OLED_I2C_SCL_GPIO BSP_OLED_I2C_SCL_GPIO
#endif

#ifndef OLED_I2C_FREQ_HZ
#define OLED_I2C_FREQ_HZ 400000
#endif

esp_err_t MAX30102_IIC_Init(void);
esp_err_t MAX30102_IIC_Write(uint8_t reg_addr, const uint8_t *data, size_t data_len);
esp_err_t MAX30102_IIC_Read(uint8_t reg_addr, uint8_t *data, size_t data_len);
esp_err_t OLED_IIC_Init(void);
esp_err_t OLED_IIC_Write(const uint8_t *data, size_t data_len);

#endif
