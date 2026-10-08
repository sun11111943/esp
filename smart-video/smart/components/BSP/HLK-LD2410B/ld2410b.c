#include "ld2410b.h"

#include <stdint.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "board_pins.h"
#include "sensor_bus.h"

#define LD2410B_POLL_PERIOD_MS 500U

static const char *TAG = "LD2410B";
static bool s_ld2410b_initialized = false;

esp_err_t LD2410B_Init(void)
{
    if (s_ld2410b_initialized)
    {
        return ESP_OK;
    }

    const gpio_config_t config = {
        .pin_bit_mask = (1ULL << BSP_LD2410B_OUT_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t ret = gpio_config(&config);
    if (ret != ESP_OK)
    {
        return ret;
    }

    s_ld2410b_initialized = true;
    ESP_LOGI(TAG, "LD2410B ready on OUT GPIO=%d", BSP_LD2410B_OUT_GPIO);
    return ESP_OK;
}

esp_err_t LD2410B_GetPresence(bool *presence_detected)
{
    if (presence_detected == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_ld2410b_initialized)
    {
        return ESP_ERR_INVALID_STATE;
    }

    *presence_detected = (gpio_get_level(BSP_LD2410B_OUT_GPIO) == 1);
    return ESP_OK;
}

void LD2410B_Task_Run(void *arg)
{
    (void)arg;

    esp_err_t ret = LD2410B_Init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to init LD2410B: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    while (1)
    {
        bool presence_detected = false;
        ret = LD2410B_GetPresence(&presence_detected);
        if (ret == ESP_OK)
        {
            sensor_message_t message = {
                .type = SENSOR_MESSAGE_LD2410B,
                .timestamp_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS),
                .data.ld2410b = {
                    .presence_detected = presence_detected,
                },
            };

            ret = SensorBus_Publish(&message);
            if (ret != ESP_OK)
            {
                ESP_LOGW(TAG, "Failed to publish presence state: %s", esp_err_to_name(ret));
            }
        }
        else
        {
            ESP_LOGW(TAG, "Failed to read OUT GPIO level: %s", esp_err_to_name(ret));
        }

        vTaskDelay(pdMS_TO_TICKS(LD2410B_POLL_PERIOD_MS));
    }
}
