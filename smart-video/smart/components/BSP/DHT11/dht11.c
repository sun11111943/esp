#include "dht11.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "dht.h"
#include "board_pins.h"
#include "sensor_bus.h"

#define DHT_GPIO BSP_DHT11_GPIO
#define DHT_TYPE DHT_TYPE_DHT11

static const char *TAG = "DHT11";

void DHT11_Task_Run(void *arg)
{
    (void)arg;
    gpio_set_pull_mode(DHT_GPIO, GPIO_PULLUP_ONLY);

    while (1)
    {
        float humidity = 0;
        float temperature = 0;
        esp_err_t ret = dht_read_float_data(DHT_TYPE, DHT_GPIO, &humidity, &temperature);

        if (ret == ESP_OK)
        {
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
