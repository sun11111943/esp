#ifndef _LED_H_
#define _LED_H_


#include "driver/gpio.h"

void led_init(void);
void gpio_toggle(gpio_num_t gpio_num);
#endif // _LED_H_