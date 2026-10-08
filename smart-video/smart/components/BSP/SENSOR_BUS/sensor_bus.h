#ifndef __SENSOR_BUS_H__
#define __SENSOR_BUS_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

typedef enum
{
    SENSOR_MESSAGE_DHT11 = 0,
    SENSOR_MESSAGE_MQ2,
    SENSOR_MESSAGE_MAX30102,
    SENSOR_MESSAGE_ATGM336H,
    SENSOR_MESSAGE_LD2410B,
    SENSOR_MESSAGE_MPU6050
} sensor_message_type_t;

typedef struct
{
    float temperature_c;
    float humidity_percent;
} sensor_dht11_message_t;

typedef struct
{
    int raw_smoke;
} sensor_mq2_message_t;

typedef struct
{
    uint32_t red_dc;
    uint32_t ir_dc;
    int32_t heart_rate;
    int32_t spO2;
    bool heart_rate_valid;
    bool spO2_valid;
    bool finger_detected;
} sensor_max30102_message_t;

typedef struct
{
    float latitude;
    float longitude;
    char north_south;
    char east_west;
    bool valid;
    char utc_time[11];
} sensor_atgm336h_message_t;

typedef struct
{
    float accel_x_g;
    float accel_y_g;
    float accel_z_g;
    float gyro_x_dps;
    float gyro_y_dps;
    float gyro_z_dps;
    bool shake_detected;
    uint8_t motion_status;
} sensor_mpu6050_message_t;

typedef struct
{
    bool presence_detected;
} sensor_ld2410b_message_t;

typedef struct
{
    sensor_message_type_t type;
    uint32_t timestamp_ms;
    union
    {
        sensor_dht11_message_t dht11;
        sensor_mq2_message_t mq2;
        sensor_max30102_message_t max30102;
        sensor_atgm336h_message_t atgm336h;
        sensor_ld2410b_message_t ld2410b;
        sensor_mpu6050_message_t mpu6050;
    } data;
} sensor_message_t;

esp_err_t SensorBus_Init(size_t queue_length);
esp_err_t SensorBus_Publish(const sensor_message_t *message);
BaseType_t SensorBus_Receive(sensor_message_t *message, TickType_t ticks_to_wait);
void SensorBus_Task_Run(void *arg);

#endif
