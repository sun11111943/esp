#include "sensor_bus.h"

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

        if (message.type < SENSOR_MESSAGE_DHT11 || message.type > SENSOR_MESSAGE_MPU6050)
        {
            ESP_LOGW("SENSOR_BUS", "Unknown sensor message type: %d", message.type);
        }
    }
}
