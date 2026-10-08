#include <stdio.h>
#include "LED.h"
#include "driver/gpio.h"
void led_init(void)
{
    esp_err_t err;
    gpio_config_t gpio_conf = {
        .pin_bit_mask = (1ULL << GPIO_NUM_2)|(1ULL << GPIO_NUM_4)|(1ULL << GPIO_NUM_5)|(1ULL << GPIO_NUM_18),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
        };
    err =  gpio_config(&gpio_conf);
    if(err != ESP_OK) 
        {
            printf("GPIO init error!\r\n");
        }
    gpio_set_level(GPIO_NUM_2, 1)
    ;
    gpio_set_level(GPIO_NUM_4, 1)
    ;
    gpio_set_level(GPIO_NUM_5, 1)
    ;
    gpio_set_level(GPIO_NUM_18, 1)
    ;
}

void gpio_toggle(gpio_num_t gpio_num)
{
    int level = gpio_get_level(gpio_num);
    gpio_set_level(gpio_num, !level);
}