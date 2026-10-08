#include "huawei_cloud.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_log.h"
#include "esp_event.h"
#include "mqtt_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "dht11.h"
#include "mq-2.h"
#include "max30102_app.h"
#include "atgm336h.h"
#include "ld2410b.h"
#include "mpu6050.h"
#include "huawei_hmac.h"

static const char *TAG = "huawei_cloud";

/* ---- Module state ---- */

static bool s_running = false;
static bool s_mqtt_connected = false;
static esp_mqtt_client_handle_t s_mqtt_client = NULL;
static huawei_cloud_config_t s_config = {0};

/* Cached sensor values (latest from SensorBus) */
static float    s_temperature = 0.0f;
static float    s_humidity = 0.0f;
static int      s_smoke_raw = 0;
static int32_t  s_heart_rate = 0;
static int32_t  s_spO2 = 0;
static bool     s_finger_detected = false;
static bool     s_shake_detected = false;
static uint8_t  s_motion_status = 0;
static float    s_accel_x = 0.0f;
static float    s_accel_y = 0.0f;
static float    s_accel_z = 0.0f;
static float    s_gyro_x = 0.0f;
static float    s_gyro_y = 0.0f;
static float    s_gyro_z = 0.0f;
static bool     s_presence_detected = false;
static double   s_latitude = 0.0;
static double   s_longitude = 0.0;
static bool     s_gps_valid = false;

/* Topic buffers */
static char s_report_topic[128];
static char s_cmd_topic[128];

/* Computed auth values */
static char s_client_id[128];
static char s_timestamp[16];
static char s_mqtt_password[65];

/* Forward declaration */
static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                                int32_t event_id, void *event_data);

/* ---- Sensor cache refresh ---- */

static void huawei_refresh_sensor_cache(void)
{
    DHT11_Data dht11 = {0};
    if (DHT11_GetLatestData(&dht11) == ESP_OK && dht11.valid) {
        s_temperature = dht11.temperature_c;
        s_humidity = dht11.humidity_percent;
    }

    int smoke_raw = 0;
    if (MQ2_ReadRaw(&smoke_raw) == ESP_OK) {
        s_smoke_raw = smoke_raw;
    }

    MAX30102_Data max30102 = {0};
    if (MAX30102_GetLatestData(&max30102) == ESP_OK) {
        s_heart_rate = max30102.heart_rate;
        s_spO2 = max30102.spO2;
        s_finger_detected = max30102.finger_detected;
    }

    atgm336h_location_t location = {0};
    if (ATGM336H_GetLatestLocation(&location)) {
        s_latitude = (double)location.latitude;
        s_longitude = (double)location.longitude;
        s_gps_valid = true;
    } else {
        s_gps_valid = false;
    }

    MPU6050_Data mpu6050 = {0};
    if (MPU6050_GetLatestData(&mpu6050) == ESP_OK) {
        s_shake_detected = mpu6050.shake_detected;
        s_motion_status = mpu6050.motion_status;
        s_accel_x = mpu6050.accel_x_g;
        s_accel_y = mpu6050.accel_y_g;
        s_accel_z = mpu6050.accel_z_g;
        s_gyro_x = mpu6050.gyro_x_dps;
        s_gyro_y = mpu6050.gyro_y_dps;
        s_gyro_z = mpu6050.gyro_z_dps;
    }

    bool presence_detected = false;
    if (LD2410B_GetPresence(&presence_detected) == ESP_OK) {
        s_presence_detected = presence_detected;
    }
}

/* ---- Property report JSON builder ---- */

static int build_property_report(char *buf, size_t buf_size)
{
    return snprintf(buf, buf_size,
        "{"
        "\"services\":[{"
            "\"service_id\":\"default\","
            "\"properties\":{"
                "\"temperature\":%.1f,"
                "\"humidity\":%.1f,"
                "\"raw_smoke\":%d,"
                "\"heart_rate\":%ld,"
                "\"spO2\":%ld,"
                "\"finger_detected\":%s,"
                "\"shake\":%s,"
                "\"motion_status\":%u,"
                "\"accel_x\":%.3f,"
                "\"accel_y\":%.3f,"
                "\"accel_z\":%.3f,"
                "\"gyro_x\":%.1f,"
                "\"gyro_y\":%.1f,"
                "\"gyro_z\":%.1f,"
                "\"presence\":%s,"
                "\"latitude\":%.6f,"
                "\"longitude\":%.6f,"
                "\"gps_valid\":%s"
            "}"
        "}]"
        "}",
        (double)s_temperature, (double)s_humidity,
        s_smoke_raw,
        (long)s_heart_rate, (long)s_spO2,
        s_finger_detected ? "true" : "false",
        s_shake_detected ? "true" : "false",
        (unsigned)s_motion_status,
        (double)s_accel_x, (double)s_accel_y, (double)s_accel_z,
        (double)s_gyro_x, (double)s_gyro_y, (double)s_gyro_z,
        s_presence_detected ? "true" : "false",
        s_latitude, s_longitude,
        s_gps_valid ? "true" : "false");
}

/* ---- Reconnect MQTT if timestamp changed (e.g. SNTP synced after first attempt) ---- */

static void reconnect_if_time_changed(void)
{
    char current_ts[16];
    huawei_hmac_get_timestamp(current_ts, sizeof(current_ts));

    if (strcmp(current_ts, s_timestamp) != 0) {
        ESP_LOGI(TAG, "Timestamp changed: %s -> %s", s_timestamp, current_ts);
        strncpy(s_timestamp, current_ts, sizeof(s_timestamp) - 1);
        s_timestamp[sizeof(s_timestamp) - 1] = '\0';

        /* Rebuild client_id */
        snprintf(s_client_id, sizeof(s_client_id), "%s_0_0_%s",
                 s_config.device_id, s_timestamp);

        /* Recompute HMAC password with new timestamp */
        esp_err_t ret = huawei_hmac_compute_password(s_timestamp,
                                                      s_config.device_secret,
                                                      s_mqtt_password,
                                                      sizeof(s_mqtt_password));
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to recompute HMAC password");
            return;
        }

        ESP_LOGI(TAG, "New client ID: %s", s_client_id);

        /* Restart MQTT client with new credentials */
        if (s_mqtt_client) {
            ESP_LOGI(TAG, "Restarting MQTT client");
            esp_mqtt_client_stop(s_mqtt_client);
            esp_mqtt_client_destroy(s_mqtt_client);
            s_mqtt_connected = false;

            char uri[256];
            snprintf(uri, sizeof(uri), "%s://%s:%d",
                     s_config.use_tls ? "mqtts" : "mqtt",
                     s_config.server_addr,
                     s_config.use_tls ? 8883 : 1883);

            esp_mqtt_client_config_t mqtt_cfg = {
                .broker.address.uri = uri,
                .credentials.client_id = s_client_id,
                .credentials.username = s_config.device_id,
                .credentials.authentication.password = s_mqtt_password,
                .session.keepalive = 120,
                .session.last_will.qos = 0,
            };
            if (s_config.use_tls) {
                mqtt_cfg.broker.verification.use_global_ca_store = true;
                mqtt_cfg.broker.verification.skip_cert_common_name_check = true;
            }

            s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
            if (s_mqtt_client) {
                esp_mqtt_client_register_event(s_mqtt_client, ESP_EVENT_ANY_ID,
                                                mqtt_event_handler, NULL);
                esp_mqtt_client_start(s_mqtt_client);
            }
        }
    }
}

/* ---- MQTT event handler ---- */

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                                int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch (event->event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "MQTT connected to Huawei Cloud IoTDA");
            s_mqtt_connected = true;
            /* Subscribe to downlink command topic */
            esp_mqtt_client_subscribe(s_mqtt_client, s_cmd_topic, 0);
            break;

        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "MQTT disconnected");
            s_mqtt_connected = false;
            break;

        case MQTT_EVENT_DATA:
            ESP_LOGI(TAG, "Downlink command received: topic=%.*s data=%.*s",
                     event->topic_len, event->topic,
                     event->data_len, event->data);
            break;

        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "MQTT error: type=%d", event->error_handle->error_type);
            if (event->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
                ESP_LOGE(TAG, "TCP transport error: 0x%x",
                         event->error_handle->esp_tls_last_esp_err);
            }
            break;

        default:
            break;
    }
}

/* ---- MQTT periodic report task ---- */

static void huawei_mqtt_task(void *arg)
{
    (void)arg;

    /* Wait for MQTT connection */
    while (s_running && !s_mqtt_connected) {
        /* Check if SNTP synced while waiting */
        reconnect_if_time_changed();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }

    if (!s_running) {
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Starting property report every %d seconds", s_config.report_interval_s);

    while (s_running) {
        /* Check if timestamp changed (SNTP synced) */
        reconnect_if_time_changed();

        if (s_mqtt_connected) {
            char payload[1024];
            huawei_refresh_sensor_cache();
            int len = build_property_report(payload, sizeof(payload));

            int msg_id = esp_mqtt_client_publish(s_mqtt_client, s_report_topic,
                                                 payload, len, 1, 0);
            if (msg_id >= 0) {
                ESP_LOGD(TAG, "Property report published (msg_id=%d, %d bytes)", msg_id, len);
            } else {
                ESP_LOGW(TAG, "Property report publish failed");
            }
        }

        vTaskDelay(pdMS_TO_TICKS(s_config.report_interval_s * 1000));
    }

    vTaskDelete(NULL);
}

/* ---- Public API ---- */

esp_err_t huawei_cloud_start(const huawei_cloud_config_t *config)
{
    if (s_running) {
        ESP_LOGW(TAG, "Huawei Cloud service already running");
        return ESP_OK;
    }

    if (!config || !config->server_addr || !config->device_id || !config->device_secret) {
        ESP_LOGE(TAG, "Invalid config: server_addr, device_id, and device_secret are required");
        return ESP_ERR_INVALID_ARG;
    }

    /* Store config */
    s_config = *config;
    if (s_config.report_interval_s <= 0) {
        s_config.report_interval_s = 5;
    }

    /* Build client_id with timestamp: {device_id}_0_0_{YYYYMMDDHH} */
    huawei_hmac_get_timestamp(s_timestamp, sizeof(s_timestamp));
    snprintf(s_client_id, sizeof(s_client_id), "%s_0_0_%s",
             s_config.device_id, s_timestamp);

    /* Compute HMAC-SHA256 password: hex(HMAC-SHA256(timestamp, device_secret)) */
    esp_err_t ret = huawei_hmac_compute_password(s_timestamp,
                                                  s_config.device_secret,
                                                  s_mqtt_password,
                                                  sizeof(s_mqtt_password));
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to compute HMAC password");
        return ret;
    }

    /* Build MQTT topics */
    snprintf(s_report_topic, sizeof(s_report_topic),
             "$oc/devices/%s/sys/properties/report", s_config.device_id);
    snprintf(s_cmd_topic, sizeof(s_cmd_topic),
             "$oc/devices/%s/sys/commands/#", s_config.device_id);

    ESP_LOGI(TAG, "Client ID: %s", s_client_id);
    ESP_LOGI(TAG, "Username: %s", s_config.device_id);

    /* Build MQTT URI */
    char uri[256];
    snprintf(uri, sizeof(uri), "%s://%s:%d",
             s_config.use_tls ? "mqtts" : "mqtt",
             s_config.server_addr,
             s_config.use_tls ? 8883 : 1883);

    ESP_LOGI(TAG, "URI: %s", uri);

    /* Configure MQTT client */
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = uri,
        .credentials.client_id = s_client_id,
        .credentials.username = s_config.device_id,
        .credentials.authentication.password = s_mqtt_password,
        .session.keepalive = 120,
        .session.last_will.qos = 0,
    };

    /* TLS config: use global CA store for server verification */
    if (s_config.use_tls) {
        mqtt_cfg.broker.verification.use_global_ca_store = true;
        mqtt_cfg.broker.verification.skip_cert_common_name_check = true;
    }

    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_mqtt_client) {
        ESP_LOGE(TAG, "Failed to init MQTT client");
        return ESP_FAIL;
    }

    esp_mqtt_client_register_event(s_mqtt_client, ESP_EVENT_ANY_ID,
                                    mqtt_event_handler, NULL);

    s_running = true;

    /* Start MQTT client */
    ret = esp_mqtt_client_start(s_mqtt_client);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start MQTT client: %s", esp_err_to_name(ret));
        s_running = false;
        esp_mqtt_client_destroy(s_mqtt_client);
        s_mqtt_client = NULL;
        return ret;
    }

    /* Start report task */
    xTaskCreate(huawei_mqtt_task, "hw_mqtt", 4096, NULL, 4, NULL);

    ESP_LOGI(TAG, "Huawei Cloud IoTDA service started");
    return ESP_OK;
}

esp_err_t huawei_cloud_stop(void)
{
    if (!s_running) {
        return ESP_OK;
    }

    s_running = false;
    s_mqtt_connected = false;

    if (s_mqtt_client) {
        esp_mqtt_client_stop(s_mqtt_client);
        esp_mqtt_client_destroy(s_mqtt_client);
        s_mqtt_client = NULL;
    }

    ESP_LOGI(TAG, "Huawei Cloud IoTDA service stopped");
    return ESP_OK;
}

bool huawei_cloud_is_connected(void)
{
    return s_mqtt_connected;
}
