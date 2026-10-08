#include "mq-2.h"
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_adc/adc_oneshot.h"
#include "board_pins.h"
#include "sensor_bus.h"

#define MQ2_ADC_ATTEN ADC_ATTEN_DB_12
#define MQ2_READ_INTERVAL_MS 2000

static const char *TAG = "MQ-2";
static adc_oneshot_unit_handle_t s_mq2_adc_handle;
static bool s_mq2_is_initialized = false;
static adc_unit_t s_mq2_adc_unit = ADC_UNIT_1;
static adc_channel_t s_mq2_adc_channel = ADC_CHANNEL_0;

esp_err_t MQ2_Init(void)
{
    if (s_mq2_is_initialized)
    {
        return ESP_OK;
    }

    esp_err_t ret = adc_oneshot_io_to_channel(BSP_MQ2_ADC_GPIO, &s_mq2_adc_unit, &s_mq2_adc_channel);
    if (ret != ESP_OK)
    {
        return ret;
    }

    adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = s_mq2_adc_unit,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ret = adc_oneshot_new_unit(&init_config, &s_mq2_adc_handle);
    if (ret != ESP_OK)
    {
        return ret;
    }

    adc_oneshot_chan_cfg_t channel_config = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten = MQ2_ADC_ATTEN,
    };
    ret = adc_oneshot_config_channel(s_mq2_adc_handle, s_mq2_adc_channel, &channel_config);
    if (ret != ESP_OK)
    {
        adc_oneshot_del_unit(s_mq2_adc_handle);
        s_mq2_adc_handle = NULL;
        return ret;
    }

    s_mq2_is_initialized = true;
    ESP_LOGI(TAG, "MQ-2 ready on ADC GPIO=%d (unit=%d channel=%d)", BSP_MQ2_ADC_GPIO, s_mq2_adc_unit, s_mq2_adc_channel);
    return ESP_OK;
}

esp_err_t MQ2_ReadRaw(int *raw_value)
{
    if (raw_value == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = MQ2_Init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    return adc_oneshot_read(s_mq2_adc_handle, s_mq2_adc_channel, raw_value);
}

void MQ2_Task_Run(void *arg)
{
    (void)arg;

    esp_err_t ret = MQ2_Init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to init MQ-2: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    while (1)
    {
        int raw_value = 0;
        ret = MQ2_ReadRaw(&raw_value);

        if (ret == ESP_OK)
        {
            sensor_message_t message = {
                .type = SENSOR_MESSAGE_MQ2,
                .timestamp_ms = xTaskGetTickCount() * portTICK_PERIOD_MS,
                .data.mq2 = {
                    .raw_smoke = raw_value,
                },
            };
            ret = SensorBus_Publish(&message);
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Failed to publish MQ-2 data: %s", esp_err_to_name(ret));
            }
        }
        else
        {
            ESP_LOGE(TAG, "Failed to read MQ-2: %s", esp_err_to_name(ret));
        }

        vTaskDelay(pdMS_TO_TICKS(MQ2_READ_INTERVAL_MS));
    }
}
