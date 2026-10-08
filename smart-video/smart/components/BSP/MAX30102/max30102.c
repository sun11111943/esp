#include "max30102.h"
#include <stdbool.h>
#include "esp_rom_sys.h"
#include "myiic.h"

static bool s_max30102_initialized = false;

static esp_err_t max30102_read_fifo_pointers(uint8_t *write_ptr, uint8_t *read_ptr)
{
    esp_err_t ret = MAX30102_ReadRegister(REG_FIFO_WR_PTR, write_ptr);
    if (ret != ESP_OK)
    {
        return ret;
    }

    return MAX30102_ReadRegister(REG_FIFO_RD_PTR, read_ptr);
}

esp_err_t MAX30102_WriteRegister(uint8_t reg_addr, uint8_t value)
{
    return MAX30102_IIC_Write(reg_addr, &value, 1);
}

esp_err_t MAX30102_ReadRegister(uint8_t reg_addr, uint8_t *value)
{
    return MAX30102_IIC_Read(reg_addr, value, 1);
}

esp_err_t MAX30102_ReadMulti(uint8_t reg_addr, uint8_t *data, size_t len)
{
    return MAX30102_IIC_Read(reg_addr, data, len);
}

esp_err_t MAX30102_Reset(void)
{
    esp_err_t ret = MAX30102_WriteRegister(REG_MODE_CONFIG, 0x40);
    if (ret != ESP_OK)
    {
        return ret;
    }

    for (int retry = 0; retry < 50; ++retry)
    {
        uint8_t mode_config = 0;
        ret = MAX30102_ReadRegister(REG_MODE_CONFIG, &mode_config);
        if (ret != ESP_OK)
        {
            return ret;
        }
        if ((mode_config & 0x40) == 0)
        {
            return ESP_OK;
        }
        esp_rom_delay_us(1000);
    }

    return ESP_ERR_TIMEOUT;
}

esp_err_t MAX30102_ReadPartId(uint8_t *part_id)
{
    if (part_id == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    return MAX30102_ReadRegister(REG_PART_ID, part_id);
}

esp_err_t MAX30102_Init(void)
{
    if (s_max30102_initialized)
    {
        return ESP_OK;
    }

    esp_err_t ret = MAX30102_IIC_Init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    uint8_t part_id = 0;
    ret = MAX30102_ReadPartId(&part_id);
    if (ret != ESP_OK)
    {
        return ret;
    }
    if (part_id != MAX30102_EXPECTED_PART_ID)
    {
        return ESP_ERR_NOT_FOUND;
    }

    ret = MAX30102_Reset();
    if (ret != ESP_OK)
    {
        return ret;
    }

    ret = MAX30102_WriteRegister(REG_INTR_ENABLE_1, 0xC0);
    if (ret != ESP_OK)
    {
        return ret;
    }
    ret = MAX30102_WriteRegister(REG_INTR_ENABLE_2, 0x00);
    if (ret != ESP_OK)
    {
        return ret;
    }
    ret = MAX30102_WriteRegister(REG_FIFO_WR_PTR, 0x00);
    if (ret != ESP_OK)
    {
        return ret;
    }
    ret = MAX30102_WriteRegister(REG_OVF_COUNTER, 0x00);
    if (ret != ESP_OK)
    {
        return ret;
    }
    ret = MAX30102_WriteRegister(REG_FIFO_RD_PTR, 0x00);
    if (ret != ESP_OK)
    {
        return ret;
    }
    ret = MAX30102_WriteRegister(REG_FIFO_CONFIG, 0x0F);
    if (ret != ESP_OK)
    {
        return ret;
    }
    ret = MAX30102_WriteRegister(REG_MODE_CONFIG, 0x03);
    if (ret != ESP_OK)
    {
        return ret;
    }
    ret = MAX30102_WriteRegister(REG_SPO2_CONFIG, 0x27);
    if (ret != ESP_OK)
    {
        return ret;
    }
    ret = MAX30102_WriteRegister(REG_LED1_PA, 0x24);
    if (ret != ESP_OK)
    {
        return ret;
    }
    ret = MAX30102_WriteRegister(REG_LED2_PA, 0x24);
    if (ret != ESP_OK)
    {
        return ret;
    }
    ret = MAX30102_WriteRegister(REG_PILOT_PA, 0x7F);
    if (ret != ESP_OK)
    {
        return ret;
    }

    s_max30102_initialized = true;
    return ESP_OK;
}

esp_err_t MAX30102_ReadSample(max30102_sample_t *sample)
{
    if (sample == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t write_ptr = 0;
    uint8_t read_ptr = 0;
    esp_err_t ret = max30102_read_fifo_pointers(&write_ptr, &read_ptr);
    if (ret != ESP_OK)
    {
        return ret;
    }

    if (((write_ptr - read_ptr) & 0x1F) == 0)
    {
        return ESP_ERR_NOT_FOUND;
    }

    uint8_t raw_data[6] = {0};
    ret = MAX30102_ReadMulti(REG_FIFO_DATA, raw_data, sizeof(raw_data));
    if (ret != ESP_OK)
    {
        return ret;
    }

    sample->red = (((uint32_t)(raw_data[0] & 0x03)) << 16) |
                  ((uint32_t)raw_data[1] << 8) |
                  (uint32_t)raw_data[2];
    sample->ir = (((uint32_t)(raw_data[3] & 0x03)) << 16) |
                 ((uint32_t)raw_data[4] << 8) |
                 (uint32_t)raw_data[5];
    return ESP_OK;
}

esp_err_t MAX30102_ReadAvailableSamples(max30102_sample_t *samples, size_t max_samples, size_t *samples_read)
{
    if (samples == NULL || max_samples == 0 || samples_read == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    *samples_read = 0;

    uint8_t write_ptr = 0;
    uint8_t read_ptr = 0;
    esp_err_t ret = max30102_read_fifo_pointers(&write_ptr, &read_ptr);
    if (ret != ESP_OK)
    {
        return ret;
    }

    size_t available_samples = (write_ptr - read_ptr) & 0x1F;
    if (available_samples == 0)
    {
        return ESP_ERR_NOT_FOUND;
    }

    if (available_samples > max_samples)
    {
        available_samples = max_samples;
    }

    for (size_t i = 0; i < available_samples; ++i)
    {
        ret = MAX30102_ReadSample(&samples[i]);
        if (ret != ESP_OK)
        {
            if (i == 0)
            {
                return ret;
            }
            break;
        }
        *samples_read = i + 1;
    }

    return (*samples_read > 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t MAX30102_IsFingerDetected(bool *detected)
{
    if (detected == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    max30102_sample_t sample = {0};
    esp_err_t ret = MAX30102_ReadSample(&sample);
    if (ret != ESP_OK)
    {
        return ret;
    }

    *detected = sample.ir > 5000;
    return ESP_OK;
}
