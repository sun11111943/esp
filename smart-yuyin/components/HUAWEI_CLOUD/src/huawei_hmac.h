#pragma once
#include "esp_err.h"
#include <stddef.h>

/**
 * Compute Huawei Cloud IoTDA MQTT password.
 * password = hex_lowercase(HMAC-SHA256(timestamp, device_secret))
 *
 * @param timestamp      Timestamp string in "YYYYMMDDHH" format (HMAC key)
 * @param device_secret  Device secret from IoTDA console (HMAC data)
 * @param out_password   Output buffer (need >= 65 bytes)
 * @param out_size       Size of output buffer
 */
esp_err_t huawei_hmac_compute_password(const char *timestamp,
                                       const char *device_secret,
                                       char *out_password,
                                       size_t out_size);

/**
 * Get current timestamp string in "YYYYMMDDHH" format.
 */
void huawei_hmac_get_timestamp(char *buf, size_t buf_size);
