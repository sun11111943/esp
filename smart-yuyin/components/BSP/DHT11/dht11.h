#ifndef __DHT11_H_
#define __DHT11_H_

#include <stdbool.h>
#include "esp_err.h"

typedef struct
{
    float temperature_c;
    float humidity_percent;
    bool valid;
} DHT11_Data;

esp_err_t DHT11_GetLatestData(DHT11_Data *data);
void DHT11_Task_Run(void *arg);

#endif
