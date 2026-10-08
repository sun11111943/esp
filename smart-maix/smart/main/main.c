#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_log.h"
#include "mic_array.h"

static const char *TAG = "APP";

void app_main(void)
{
    ESP_LOGI(TAG, "Starting sound source localization...");

    xTaskCreateWithCaps(mic_array_task, "mic_array_task", 8192, NULL, 5, NULL,
                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
