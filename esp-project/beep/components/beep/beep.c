#include <stdio.h>
#include "beep.h"
#include "driver/gpio.h"

void beep_init(void)
{
    gpio_config_t gpio_conf = {
        .pin_bit_mask = (1ULL << GPIO_NUM_2),
        .mode = GPIO_MODE_INPUT_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&gpio_conf);
    if(err != ESP_OK)
    {
        printf("GPIO init error!\r\n");
    }
    gpio_set_level(GPIO_NUM_2, 1);
}
