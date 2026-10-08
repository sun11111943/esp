#ifndef __CAMERA_DRIVER_H__
#define __CAMERA_DRIVER_H__

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>
#include "freertos/FreeRTOS.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize camera hardware
 *
 * @param[in] i2c_bus  Existing I2C master bus handle to use for sensor SCCB.
 *                     The camera shares this bus with other I2C devices.
 * @return ESP_OK on success
 */
esp_err_t camera_init(i2c_master_bus_handle_t i2c_bus);
esp_err_t camera_start(void);
esp_err_t camera_stop(void);
esp_err_t camera_capture_jpeg(uint8_t **buf, size_t *len, TickType_t timeout);
void camera_release_frame(void);

#ifdef __cplusplus
}
#endif

#endif /* __CAMERA_DRIVER_H__ */
