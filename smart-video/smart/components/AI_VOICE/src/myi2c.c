#include "myi2c.h"
#include "i2cdev.h"
#include "esp_log.h"

static const char *TAG = "MYI2C";

static i2c_master_bus_handle_t s_bus_handle = NULL;

void i2c0_set_bus_handle(i2c_master_bus_handle_t handle)
{
    s_bus_handle = handle;
    if (handle) {
        ESP_LOGI(TAG, "External I2C bus handle set");
    }
}

i2c_master_bus_handle_t i2c0_get_bus_handle(void)
{
    if (s_bus_handle) {
        return s_bus_handle;
    }

    /* 从 i2cdev 获取已创建的 I2C_NUM_0 总线句柄。
     * i2cdev 在首次调用 i2c_dev_create_mutex() 时会创建总线。
     * BSP 组件（MAX30102 等）会先于 AI_VOICE 初始化，因此总线应已就绪。 */
    esp_err_t ret = i2cdev_get_shared_handle(I2C_NUM_0, (void **)&s_bus_handle);
    if (ret == ESP_OK && s_bus_handle) {
        ESP_LOGI(TAG, "Got shared I2C bus handle from i2cdev");
        return s_bus_handle;
    }

    ESP_LOGE(TAG, "I2C bus 0 not initialized. "
                  "Ensure BSP sensors (MAX30102 etc.) are initialized before ai_voice_init().");
    return NULL;
}
