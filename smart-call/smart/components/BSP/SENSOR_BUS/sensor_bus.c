#include "sensor_bus.h"

#include <inttypes.h>
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "oled_ssd1306.h"

static QueueHandle_t s_sensor_queue = NULL;

esp_err_t SensorBus_Init(size_t queue_length)
{
    if (queue_length == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_sensor_queue != NULL)
    {
        return ESP_OK;
    }

    s_sensor_queue = xQueueCreate(queue_length, sizeof(sensor_message_t));
    return (s_sensor_queue != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t SensorBus_Publish(const sensor_message_t *message)
{
    if (message == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_sensor_queue == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (xQueueSendToBack(s_sensor_queue, message, 0) == pdPASS)
    {
        return ESP_OK;
    }

    sensor_message_t dropped_message;
    (void)xQueueReceive(s_sensor_queue, &dropped_message, 0);
    return (xQueueSendToBack(s_sensor_queue, message, 0) == pdPASS) ? ESP_OK : ESP_FAIL;
}

BaseType_t SensorBus_Receive(sensor_message_t *message, TickType_t ticks_to_wait)
{
    if (message == NULL || s_sensor_queue == NULL)
    {
        return pdFALSE;
    }

    return xQueueReceive(s_sensor_queue, message, ticks_to_wait);
}

void SensorBus_Task_Run(void *arg)
{
    (void)arg;

    esp_err_t ret = OLED_SSD1306_DisplayStateInit();
    if (ret != ESP_OK)
    {
        ESP_LOGE("SENSOR_BUS", "Failed to init display state: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    sensor_message_t message;
    while (1)
    {
        if (SensorBus_Receive(&message, portMAX_DELAY) != pdPASS)
        {
            continue;
        }

        OLED_SSD1306_HandleSensorMessage(&message);

        switch (message.type)
        {
            case SENSOR_MESSAGE_DHT11:
                ESP_LOGI("DHT11", "Temperature: %.1f C, Humidity: %.1f %%",
                         message.data.dht11.temperature_c,
                         message.data.dht11.humidity_percent);
                break;

            case SENSOR_MESSAGE_MQ2:
                ESP_LOGI("MQ-2", "Smoke ADC raw: %d", message.data.mq2.raw_smoke);
                break;

            case SENSOR_MESSAGE_MAX30102:
                if (!message.data.max30102.finger_detected)
                {
                    ESP_LOGW("MAX30102", "No finger detected or signal too weak");
                }
                else if (!(message.data.max30102.heart_rate_valid &&
                           message.data.max30102.spO2_valid))
                {
                    ESP_LOGW("MAX30102",
                             "Finger detected, but pulse signal is not stable yet (HR valid=%d, SpO2 valid=%d, IR_DC=%" PRIu32 ", RED_DC=%" PRIu32 ")",
                             message.data.max30102.heart_rate_valid,
                             message.data.max30102.spO2_valid,
                             message.data.max30102.ir_dc,
                             message.data.max30102.red_dc);
                }
                else
                {
                    ESP_LOGI("MAX30102",
                             "Heart Rate: %" PRId32 " bpm, SpO2: %" PRId32 "%%, IR_DC: %" PRIu32 ", RED_DC: %" PRIu32,
                             message.data.max30102.heart_rate,
                             message.data.max30102.spO2,
                             message.data.max30102.ir_dc,
                             message.data.max30102.red_dc);
                }
                break;

            case SENSOR_MESSAGE_ATGM336H:
                ESP_LOGI("ATGM336H",
                         "UTC: %s Latitude: %c %.6f Longitude: %c %.6f",
                         message.data.atgm336h.utc_time,
                         message.data.atgm336h.north_south,
                         message.data.atgm336h.latitude,
                         message.data.atgm336h.east_west,
                         message.data.atgm336h.longitude);
                break;

            case SENSOR_MESSAGE_LD2410B:
                ESP_LOGI("LD2410B", "Presence: %d",
                         message.data.ld2410b.presence_detected ? 1 : 0);
                break;

            case SENSOR_MESSAGE_MPU6050:
                ESP_LOGI("MPU6050",
                         "ACC X=%.3f Y=%.3f Z=%.3f | GYRO X=%.3f Y=%.3f Z=%.3f | SHAKE=%d STATUS=0x%02X",
                         message.data.mpu6050.accel_x_g,
                         message.data.mpu6050.accel_y_g,
                         message.data.mpu6050.accel_z_g,
                         message.data.mpu6050.gyro_x_dps,
                         message.data.mpu6050.gyro_y_dps,
                         message.data.mpu6050.gyro_z_dps,
                         message.data.mpu6050.shake_detected ? 1 : 0,
                         message.data.mpu6050.motion_status);
                break;

            default:
                ESP_LOGW("SENSOR_BUS", "Unknown sensor message type: %d", message.type);
                break;
        }
    }
}
