#include "dht11.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "dht.h"
#include "board_pins.h"
#include "sensor_bus.h"

#define DHT_GPIO BSP_DHT11_GPIO
#define DHT_TYPE DHT_TYPE_DHT11

static const char *TAG = "DHT11";
static DHT11_Data s_latest_data;
static SemaphoreHandle_t s_latest_data_mutex = NULL;

static esp_err_t dht11_snapshot_init(void)
{
    if (s_latest_data_mutex != NULL)
    {
        return ESP_OK;
    }

    s_latest_data_mutex = xSemaphoreCreateMutex();
    return (s_latest_data_mutex != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

static void dht11_set_latest_data(float temperature_c, float humidity_percent)
{
    if (s_latest_data_mutex == NULL)
    {
        return;
    }

    if (xSemaphoreTake(s_latest_data_mutex, portMAX_DELAY) == pdTRUE)
    {
        s_latest_data.temperature_c = temperature_c;
        s_latest_data.humidity_percent = humidity_percent;
        s_latest_data.valid = true;
        xSemaphoreGive(s_latest_data_mutex);
    }
}

esp_err_t DHT11_GetLatestData(DHT11_Data *data)
{
    if (data == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_latest_data_mutex == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(s_latest_data_mutex, portMAX_DELAY) != pdTRUE)
    {
        return ESP_ERR_TIMEOUT;
    }

    *data = s_latest_data;
    xSemaphoreGive(s_latest_data_mutex);
    return data->valid ? ESP_OK : ESP_ERR_INVALID_STATE;
}

void DHT11_Task_Run(void *arg)
{
    (void)arg;
    gpio_set_pull_mode(DHT_GPIO, GPIO_PULLUP_ONLY);

    esp_err_t ret = dht11_snapshot_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to create DHT11 snapshot lock: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    while (1)
    {
        float humidity = 0;
        float temperature = 0;
        ret = dht_read_float_data(DHT_TYPE, DHT_GPIO, &humidity, &temperature);

        if (ret == ESP_OK)
        {
            dht11_set_latest_data(temperature, humidity);

            sensor_message_t message = {
                .type = SENSOR_MESSAGE_DHT11,
                .timestamp_ms = xTaskGetTickCount() * portTICK_PERIOD_MS,
                .data.dht11 = {
                    .temperature_c = temperature,
                    .humidity_percent = humidity,
                },
            };
            ret = SensorBus_Publish(&message);
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Failed to publish DHT11 data: %s", esp_err_to_name(ret));
            }
        }
        else
        {
            ESP_LOGE(TAG, "Failed to read DHT sensor: %s", esp_err_to_name(ret));
        }

        vTaskDelay(pdMS_TO_TICKS(2000));
    }
} 
