#ifndef __K230_NAV_H__
#define __K230_NAV_H__

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t k230_nav_start(void);
esp_err_t k230_nav_send_distance_cm(float distance_cm);
bool k230_nav_get_latest_distance_cm(float *distance_cm, uint32_t max_age_ms);

#ifdef __cplusplus
}
#endif

#endif
