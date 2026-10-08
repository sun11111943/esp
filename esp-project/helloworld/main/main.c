#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
void app_main(void)
{
    while(1)
    {
        ESP_LOGI("main", "Hello, World!");
        ESP_LOGE("main", "Hello, World!");
        printf("Hello, World!\r\n");
        vTaskDelay(500 / portTICK_PERIOD_MS);
    }
}
