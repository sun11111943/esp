#ifndef __MAX30102_H__
#define __MAX30102_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define MAX30102_I2C_ADDRESS 0x57

#define REG_INTR_STATUS_1 0x00
#define REG_INTR_STATUS_2 0x01
#define REG_INTR_ENABLE_1 0x02
#define REG_INTR_ENABLE_2 0x03
#define REG_FIFO_WR_PTR 0x04
#define REG_OVF_COUNTER 0x05
#define REG_FIFO_RD_PTR 0x06
#define REG_FIFO_DATA 0x07
#define REG_FIFO_CONFIG 0x08
#define REG_MODE_CONFIG 0x09
#define REG_SPO2_CONFIG 0x0A
#define REG_LED1_PA 0x0C
#define REG_LED2_PA 0x0D
#define REG_PILOT_PA 0x10
#define REG_MULTI_LED_CTRL1 0x11
#define REG_MULTI_LED_CTRL2 0x12
#define REG_TEMP_INTR 0x1F
#define REG_TEMP_FRAC 0x20
#define REG_TEMP_CONFIG 0x21
#define REG_PROX_INT_THRESH 0x30
#define REG_REV_ID 0xFE
#define REG_PART_ID 0xFF

#define MAX30102_EXPECTED_PART_ID 0x15

typedef struct
{
    uint32_t red;
    uint32_t ir;
} max30102_sample_t;

esp_err_t MAX30102_Init(void);
esp_err_t MAX30102_Reset(void);
esp_err_t MAX30102_WriteRegister(uint8_t reg_addr, uint8_t value);
esp_err_t MAX30102_ReadRegister(uint8_t reg_addr, uint8_t *value);
esp_err_t MAX30102_ReadMulti(uint8_t reg_addr, uint8_t *data, size_t len);
esp_err_t MAX30102_ReadSample(max30102_sample_t *sample);
esp_err_t MAX30102_ReadAvailableSamples(max30102_sample_t *samples, size_t max_samples, size_t *samples_read);
esp_err_t MAX30102_ReadPartId(uint8_t *part_id);
esp_err_t MAX30102_IsFingerDetected(bool *detected);

#endif
