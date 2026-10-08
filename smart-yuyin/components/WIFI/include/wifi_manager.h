#pragma once
#include "esp_err.h"
#include <stdbool.h>

typedef struct {
    const char *ssid;
    const char *password;
    int max_retry;
} wifi_manager_config_t;

esp_err_t wifi_manager_init(const wifi_manager_config_t *config);
esp_err_t wifi_manager_wait_connected(void);
bool wifi_manager_is_connected(void);
