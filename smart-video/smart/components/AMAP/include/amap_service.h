#ifndef __AMAP_SERVICE_H__
#define __AMAP_SERVICE_H__

#include "esp_err.h"

typedef struct {
    const char *rest_api_key;
    const char *js_api_key;
    const char *security_js_code;
    double default_lat;
    double default_lng;
} amap_service_config_t;

esp_err_t amap_service_start(const amap_service_config_t *config);
esp_err_t amap_service_stop(void);

#endif
