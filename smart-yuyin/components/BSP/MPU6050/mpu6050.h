#ifndef __BSP_MPU6050_WRAPPER_H__
#define __BSP_MPU6050_WRAPPER_H__

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifndef BSP_MPU6050_TASK_DELAY_MS
#define BSP_MPU6050_TASK_DELAY_MS 100
#endif

#ifndef BSP_MPU6050_PUBLISH_INTERVAL_MS
#define BSP_MPU6050_PUBLISH_INTERVAL_MS 500
#endif

#ifndef BSP_MPU6050_I2C_FREQ_HZ
#define BSP_MPU6050_I2C_FREQ_HZ 400000
#endif

#ifndef BSP_MPU6050_RETRY_DELAY_MS
#define BSP_MPU6050_RETRY_DELAY_MS 1000
#endif

#ifndef BSP_MPU6050_SHAKE_DELTA_THRESHOLD_G
#define BSP_MPU6050_SHAKE_DELTA_THRESHOLD_G 0.45f
#endif

#ifndef BSP_MPU6050_SHAKE_MAGNITUDE_DELTA_G
#define BSP_MPU6050_SHAKE_MAGNITUDE_DELTA_G 0.18f
#endif

#ifndef BSP_MPU6050_SHAKE_HOLD_SAMPLES
#define BSP_MPU6050_SHAKE_HOLD_SAMPLES 2
#endif

#ifndef BSP_MPU6050_MIN_VALID_MAGNITUDE_G
#define BSP_MPU6050_MIN_VALID_MAGNITUDE_G 0.35f
#endif

#ifndef BSP_MPU6050_MAX_VALID_MAGNITUDE_G
#define BSP_MPU6050_MAX_VALID_MAGNITUDE_G 2.30f
#endif

#ifndef BSP_MPU6050_GLITCH_MAGNITUDE_JUMP_G
#define BSP_MPU6050_GLITCH_MAGNITUDE_JUMP_G 0.75f
#endif

#ifndef BSP_MPU6050_GLITCH_GYRO_ACTIVITY_DPS
#define BSP_MPU6050_GLITCH_GYRO_ACTIVITY_DPS 20.0f
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
    float accel_x_g;
    float accel_y_g;
    float accel_z_g;
    float gyro_x_dps;
    float gyro_y_dps;
    float gyro_z_dps;
    float temperature_c;
    float accel_magnitude_g;
    float shake_delta_g;
    bool shake_detected;
    uint8_t motion_status;
} MPU6050_Data;

esp_err_t MPU6050_Init(void);
esp_err_t MPU6050_ReadData(MPU6050_Data *data);
esp_err_t MPU6050_GetLatestData(MPU6050_Data *data);
void MPU6050_Task_Run(void *arg);

#ifdef __cplusplus
}
#endif

#endif
