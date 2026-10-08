#ifndef __MQ_2_H_
#define __MQ_2_H_

#include "esp_err.h"

esp_err_t MQ2_Init(void);
esp_err_t MQ2_ReadRaw(int *raw_value);
void MQ2_Task_Run(void *arg);

#endif
