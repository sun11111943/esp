#ifndef __MAX30102_APP_H__
#define __MAX30102_APP_H__

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifndef MAX30102_SAMPLE_RATE_HZ
#define MAX30102_SAMPLE_RATE_HZ 100
#endif

#ifndef MAX30102_WINDOW_SIZE
#define MAX30102_WINDOW_SIZE 200
#endif

typedef struct
{
    uint32_t red_dc;
    uint32_t ir_dc;
    int32_t heart_rate;
    int32_t spO2;
    bool heart_rate_valid;
    bool spO2_valid;
    bool finger_detected;
} MAX30102_Data;

esp_err_t MAX30102_GetLatestData(MAX30102_Data *data);
void MAX30102_Task_Run(void *arg);

#endif
