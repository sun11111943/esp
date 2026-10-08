#include "huawei_hmac.h"

#include <string.h>
#include <stdio.h>
#include <time.h>
#include "esp_log.h"

#include "mbedtls/md.h"

static const char *TAG = "huawei_hmac";

/* Fallback timestamp when SNTP is not synced.
 * Update this to roughly match current time so HMAC works even without SNTP.
 * Format: YYYYMMDDHH */
#define TIMESTAMP_FALLBACK "2026052900"

esp_err_t huawei_hmac_compute_password(const char *timestamp,
                                       const char *device_secret,
                                       char *out_password,
                                       size_t out_size)
{
    if (!timestamp || !device_secret || !out_password || out_size < 65) {
        return ESP_ERR_INVALID_ARG;
    }

    unsigned char hmac_result[32];

    /* HMAC-SHA256(key=timestamp, data=device_secret) -> hex lowercase */
    int ret = mbedtls_md_hmac(
        mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
        (const unsigned char *)timestamp, strlen(timestamp),
        (const unsigned char *)device_secret, strlen(device_secret),
        hmac_result);
    if (ret != 0) {
        ESP_LOGE(TAG, "HMAC-SHA256 failed: -0x%04x", -ret);
        return ESP_FAIL;
    }

    /* Convert to lowercase hex string (64 chars) */
    for (int i = 0; i < 32; i++) {
        sprintf(out_password + (i * 2), "%02x", hmac_result[i]);
    }
    out_password[64] = '\0';

    return ESP_OK;
}

void huawei_hmac_get_timestamp(char *buf, size_t buf_size)
{
    time_t now = 0;
    struct tm timeinfo = {0};
    time(&now);

    if (now > 1704067200 && localtime_r(&now, &timeinfo) != NULL) {
        snprintf(buf, buf_size, "%04d%02d%02d%02d",
                 timeinfo.tm_year + 1900,
                 timeinfo.tm_mon + 1,
                 timeinfo.tm_mday,
                 timeinfo.tm_hour);
        ESP_LOGI(TAG, "Timestamp: %s (UTC+0 hour=%02d)", buf, timeinfo.tm_hour);
    } else {
        strncpy(buf, TIMESTAMP_FALLBACK, buf_size);
        buf[buf_size - 1] = '\0';
        ESP_LOGW(TAG, "SNTP not synced, using fallback: %s", buf);
    }
}
