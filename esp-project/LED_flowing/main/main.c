#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "LED.h"

void app_main(void)
{
    uint8_t i = 0;
   led_init();

    while(1) 
    {
      i++;
      if(i%4 == 1)
      {
        gpio_set_level(GPIO_NUM_2, 0);
        gpio_set_level(GPIO_NUM_4,1);
        gpio_set_level(GPIO_NUM_5,1);
        gpio_set_level(GPIO_NUM_18,1);
      }
      else if(i%4 == 2)
      {
        gpio_set_level(GPIO_NUM_2, 1);
        gpio_set_level(GPIO_NUM_4, 0);
        gpio_set_level(GPIO_NUM_5, 1);
        gpio_set_level(GPIO_NUM_18,1);
      }
      else if(i%4 == 3)
      {
        gpio_set_level(GPIO_NUM_2,1);
        gpio_set_level(GPIO_NUM_4,1);
        gpio_set_level(GPIO_NUM_5,0);
        gpio_set_level(GPIO_NUM_18,1);
      }
      else if(i%4 == 0)
      {
        gpio_set_level(GPIO_NUM_2,1);
        gpio_set_level(GPIO_NUM_4,1);
        gpio_set_level(GPIO_NUM_5,1);
        gpio_set_level(GPIO_NUM_18,0);
      }
        vTaskDelay(500 / portTICK_PERIOD_MS);
    }
}