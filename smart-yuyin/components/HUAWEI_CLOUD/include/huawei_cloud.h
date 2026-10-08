#ifndef __HUAWEI_CLOUD_H__
#define __HUAWEI_CLOUD_H__

#include "esp_err.h"
#include <stdbool.h>

typedef struct {
    const char *server_addr;
    const char *device_id;
    const char *device_secret;   /* Device secret from IoTDA console (used for HMAC) */
    int         report_interval_s;
    bool        use_tls;
} huawei_cloud_config_t;

esp_err_t huawei_cloud_start(const huawei_cloud_config_t *config);
esp_err_t huawei_cloud_stop(void);
bool      huawei_cloud_is_connected(void);

#endif
