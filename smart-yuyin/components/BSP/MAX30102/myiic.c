#include "myiic.h"

#include <stdbool.h>
#include <string.h>
#include "i2cdev.h"
#include "max30102.h"

static bool s_i2cdev_initialized = false;
static bool s_max30102_initialized = false;
static bool s_oled_initialized = false;
static i2c_dev_t s_max30102_dev = {0};
static i2c_dev_t s_oled_dev = {0};

static esp_err_t sensor_i2c_core_init(void)
{
    if (s_i2cdev_initialized)
    {
        return ESP_OK;
    }

    esp_err_t ret = i2cdev_init();
    if (ret == ESP_OK)
    {
        s_i2cdev_initialized = true;
    }

    return ret;
}

static void sensor_i2c_cleanup_device(i2c_dev_t *device, bool *initialized)
{
    if (device == NULL || initialized == NULL)
    {
        return;
    }

    (void)i2c_dev_delete_mutex(device);
    memset(device, 0, sizeof(*device));
    *initialized = false;
}

static esp_err_t sensor_i2c_init_device(i2c_dev_t *device,
                                        bool *initialized,
                                        i2c_port_t port,
                                        gpio_num_t sda_gpio,
                                        gpio_num_t scl_gpio,
                                        uint16_t address,
                                        uint32_t clock_hz)
{
    if (device == NULL || initialized == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (*initialized)
    {
        return ESP_OK;
    }

    esp_err_t ret = sensor_i2c_core_init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    memset(device, 0, sizeof(*device));
    device->port = port;
    device->addr = address;
    device->addr_bit_len = I2C_ADDR_BIT_LEN_7;
    device->cfg.sda_io_num = sda_gpio;
    device->cfg.scl_io_num = scl_gpio;
    device->cfg.sda_pullup_en = GPIO_PULLUP_ENABLE;
    device->cfg.scl_pullup_en = GPIO_PULLUP_ENABLE;
    device->cfg.master.clk_speed = clock_hz;

    ret = i2c_dev_create_mutex(device);
    if (ret != ESP_OK)
    {
        sensor_i2c_cleanup_device(device, initialized);
        return ret;
    }

    ret = i2c_dev_check_present(device);
    if (ret != ESP_OK)
    {
        sensor_i2c_cleanup_device(device, initialized);
        return ret;
    }

    *initialized = true;
    return ESP_OK;
}

esp_err_t MAX30102_IIC_Init(void)
{
    return sensor_i2c_init_device(&s_max30102_dev,
                                  &s_max30102_initialized,
                                  MAX30102_I2C_PORT,
                                  MAX30102_I2C_SDA_GPIO,
                                  MAX30102_I2C_SCL_GPIO,
                                  MAX30102_I2C_ADDRESS,
                                  MAX30102_I2C_FREQ_HZ);
}

esp_err_t MAX30102_IIC_Write(uint8_t reg_addr, const uint8_t *data, size_t data_len)
{
    if (data == NULL || data_len == 0 || data_len > 15)
    {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = MAX30102_IIC_Init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    return i2c_dev_write_reg(&s_max30102_dev, reg_addr, data, data_len);
}

esp_err_t MAX30102_IIC_Read(uint8_t reg_addr, uint8_t *data, size_t data_len)
{
    if (data == NULL || data_len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = MAX30102_IIC_Init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    return i2c_dev_read_reg(&s_max30102_dev, reg_addr, data, data_len);
}

esp_err_t OLED_IIC_Init(void)
{
    return sensor_i2c_init_device(&s_oled_dev,
                                  &s_oled_initialized,
                                  OLED_I2C_PORT,
                                  OLED_I2C_SDA_GPIO,
                                  OLED_I2C_SCL_GPIO,
                                  BSP_OLED_I2C_ADDRESS,
                                  OLED_I2C_FREQ_HZ);
}

esp_err_t OLED_IIC_Write(const uint8_t *data, size_t data_len)
{
    if (data == NULL || data_len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = OLED_IIC_Init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    return i2c_dev_write(&s_oled_dev, NULL, 0, data, data_len);
}
