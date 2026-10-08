#ifndef __MYI2C_H__
#define __MYI2C_H__

#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 设置 I2C_NUM_0 主总线句柄（由外部初始化后传入）
 *        必须在 audio_codec_init() 之前调用
 */
void i2c0_set_bus_handle(i2c_master_bus_handle_t handle);

/**
 * @brief 获取 I2C_NUM_0 主总线句柄
 *        优先使用 i2c0_set_bus_handle() 设置的句柄，
 *        否则从 i2cdev 获取（要求 BSP 组件已初始化）
 */
i2c_master_bus_handle_t i2c0_get_bus_handle(void);

#ifdef __cplusplus
}
#endif

#endif /* __MYI2C_H__ */
