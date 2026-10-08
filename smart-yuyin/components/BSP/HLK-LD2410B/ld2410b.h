#ifndef __LD2410B_H__
#define __LD2410B_H__

#include <stdbool.h>
#include "esp_err.h"

esp_err_t LD2410B_Init(void);
esp_err_t LD2410B_GetPresence(bool *presence_detected);
void LD2410B_Task_Run(void *arg);

#endif
