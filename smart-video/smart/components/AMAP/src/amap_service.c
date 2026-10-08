#include "amap_service.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sensor_bus.h"
#include "web_page.h"

static const char *TAG = "amap_svc";

static httpd_handle_t s_server = NULL;
static bool s_running = false;

static double s_gcj_lat = 0.0;
static double s_gcj_lng = 0.0;
static bool s_gps_valid = false;

static char s_js_api_key[64] = {0};
static char s_security_code[64] = {0};
static char *s_html_page = NULL;
static double s_default_lat = 39.9042;
static double s_default_lng = 116.4074;

/* Sensor data storage */
static float s_temperature = 0.0f;
static float s_humidity = 0.0f;
static int s_smoke_raw = 0;
static int32_t s_heart_rate = 0;
static int32_t s_spO2 = 0;
static bool s_finger_detected = false;
static bool s_shake_detected = false;
static uint8_t s_motion_status = 0;
static float s_accel_x = 0.0f;
static float s_accel_y = 0.0f;
static float s_accel_z = 0.0f;
static float s_gyro_x = 0.0f;
static float s_gyro_y = 0.0f;
static float s_gyro_z = 0.0f;
static bool s_presence_detected = false;

/* WGS84 -> GCJ02 coordinate conversion */

static const double PI = 3.14159265358979324;
static const double A_AXIS = 6378245.0;
static const double EE = 0.00669342162296594323;

static bool out_of_china(double lat, double lon)
{
    return !(lon > 73.66 && lon < 135.05 && lat > 3.86 && lat < 53.55);
}

static double transform_lat(double x, double y)
{
    double ret = -100.0 + 2.0 * x + 3.0 * y + 0.2 * y * y + 0.1 * x * y + 0.2 * sqrt(fabs(x));
    ret += (20.0 * sin(6.0 * x * PI) + 20.0 * sin(2.0 * x * PI)) * 2.0 / 3.0;
    ret += (20.0 * sin(y * PI) + 40.0 * sin(y / 3.0 * PI)) * 2.0 / 3.0;
    ret += (160.0 * sin(y / 12.0 * PI) + 320 * sin(y * PI / 30.0)) * 2.0 / 3.0;
    return ret;
}

static double transform_lon(double x, double y)
{
    double ret = 300.0 + x + 2.0 * y + 0.1 * x * x + 0.1 * x * y + 0.1 * sqrt(fabs(x));
    ret += (20.0 * sin(6.0 * x * PI) + 20.0 * sin(2.0 * x * PI)) * 2.0 / 3.0;
    ret += (20.0 * sin(x * PI) + 40.0 * sin(x / 3.0 * PI)) * 2.0 / 3.0;
    ret += (150.0 * sin(x / 12.0 * PI) + 300.0 * sin(x / 30.0 * PI)) * 2.0 / 3.0;
    return ret;
}

static void wgs84_to_gcj02(double wgs_lat, double wgs_lon, double *gcj_lat, double *gcj_lon)
{
    double dlat = transform_lat(wgs_lon - 105.0, wgs_lat - 35.0);
    double dlon = transform_lon(wgs_lon - 105.0, wgs_lat - 35.0);
    double radlat = wgs_lat / 180.0 * PI;
    double magic = sin(radlat);
    magic = 1 - EE * magic * magic;
    double sqrtmagic = sqrt(magic);
    dlat = (dlat * 180.0) / ((A_AXIS * (1 - EE)) / (magic * sqrtmagic) * PI);
    dlon = (dlon * 180.0) / (A_AXIS / sqrtmagic * cos(radlat) * PI);

    if (out_of_china(wgs_lat, wgs_lon)) {
        *gcj_lat = wgs_lat;
        *gcj_lon = wgs_lon;
    } else {
        *gcj_lat = wgs_lat + dlat;
        *gcj_lon = wgs_lon + dlon;
    }
}

/* HTTP handlers */

static esp_err_t api_gps_handler(httpd_req_t *req)
{
    char buf[128];
    int len;

    if (s_gps_valid) {
        len = snprintf(buf, sizeof(buf),
                       "{\"lat\":%.6f,\"lng\":%.6f,\"valid\":true,\"source\":\"gps\"}",
                       s_gcj_lat, s_gcj_lng);
    } else {
        len = snprintf(buf, sizeof(buf),
                       "{\"lat\":%.6f,\"lng\":%.6f,\"valid\":false,\"source\":\"default\"}",
                       s_default_lat, s_default_lng);
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, buf, len);
}

static esp_err_t api_sensors_handler(httpd_req_t *req)
{
    char buf[768];
    int len = snprintf(buf, sizeof(buf),
        "{\"dht11\":{\"temperature\":%.1f,\"humidity\":%.1f},"
        "\"mq2\":{\"raw_smoke\":%d},"
        "\"max30102\":{\"heart_rate\":%ld,\"spO2\":%ld,\"finger\":%s},"
        "\"mpu6050\":{\"shake\":%s,\"motion\":%u,"
        "\"accel\":{\"x\":%.3f,\"y\":%.3f,\"z\":%.3f},"
        "\"gyro\":{\"x\":%.1f,\"y\":%.1f,\"z\":%.1f}},"
        "\"ld2410b\":{\"presence\":%s},"
        "\"gps\":{\"lat\":%.6f,\"lng\":%.6f,\"valid\":%s}}",
        (double)s_temperature, (double)s_humidity,
        s_smoke_raw,
        (long)s_heart_rate, (long)s_spO2,
        s_finger_detected ? "true" : "false",
        s_shake_detected ? "true" : "false",
        (unsigned)s_motion_status,
        (double)s_accel_x, (double)s_accel_y, (double)s_accel_z,
        (double)s_gyro_x, (double)s_gyro_y, (double)s_gyro_z,
        s_presence_detected ? "true" : "false",
        s_gcj_lat, s_gcj_lng,
        s_gps_valid ? "true" : "false");

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, buf, len);
}

static esp_err_t index_handler(httpd_req_t *req)
{
    if (s_html_page == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "HTML not ready");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, s_html_page, strlen(s_html_page));
}

/* SensorBus subscriber task - single task handles all sensor types */

static void amap_bus_task(void *arg)
{
    (void)arg;

    sensor_message_t msg;
    uint32_t recv_count = 0;
    uint32_t gps_count = 0;

    ESP_LOGI(TAG, "SensorBus subscriber task started");

    while (s_running) {
        if (SensorBus_Receive(&msg, pdMS_TO_TICKS(1000)) == pdTRUE) {
            recv_count++;
            switch (msg.type) {
                case SENSOR_MESSAGE_ATGM336H:
                    gps_count++;
                    if (msg.data.atgm336h.valid) {
                        wgs84_to_gcj02(msg.data.atgm336h.latitude,
                                       msg.data.atgm336h.longitude,
                                       &s_gcj_lat, &s_gcj_lng);
                        s_gps_valid = true;
                    }
                    break;
                case SENSOR_MESSAGE_DHT11:
                    s_temperature = msg.data.dht11.temperature_c;
                    s_humidity = msg.data.dht11.humidity_percent;
                    break;
                case SENSOR_MESSAGE_MQ2:
                    s_smoke_raw = msg.data.mq2.raw_smoke;
                    break;
                case SENSOR_MESSAGE_MAX30102:
                    s_heart_rate = msg.data.max30102.heart_rate;
                    s_spO2 = msg.data.max30102.spO2;
                    s_finger_detected = msg.data.max30102.finger_detected;
                    break;
                case SENSOR_MESSAGE_MPU6050:
                    s_shake_detected = msg.data.mpu6050.shake_detected;
                    s_motion_status = msg.data.mpu6050.motion_status;
                    s_accel_x = msg.data.mpu6050.accel_x_g;
                    s_accel_y = msg.data.mpu6050.accel_y_g;
                    s_accel_z = msg.data.mpu6050.accel_z_g;
                    s_gyro_x = msg.data.mpu6050.gyro_x_dps;
                    s_gyro_y = msg.data.mpu6050.gyro_y_dps;
                    s_gyro_z = msg.data.mpu6050.gyro_z_dps;
                    break;
                case SENSOR_MESSAGE_LD2410B:
                    s_presence_detected = msg.data.ld2410b.presence_detected;
                    break;
            }
        }
    }

    vTaskDelete(NULL);
}

/* Public API */

esp_err_t amap_service_start(const amap_service_config_t *config)
{
    if (s_running) {
        ESP_LOGW(TAG, "Service already running");
        return ESP_OK;
    }

    if (config == NULL || config->js_api_key == NULL || config->js_api_key[0] == '\0') {
        ESP_LOGE(TAG, "JS API key is required");
        return ESP_ERR_INVALID_ARG;
    }

    strlcpy(s_js_api_key, config->js_api_key, sizeof(s_js_api_key));
    if (config->security_js_code) {
        strlcpy(s_security_code, config->security_js_code, sizeof(s_security_code));
    }
    s_default_lat = config->default_lat;
    s_default_lng = config->default_lng;

    /* Build HTML page with API keys injected */
    size_t html_size = strlen(WEB_PAGE_TEMPLATE) + sizeof(s_js_api_key) + sizeof(s_security_code) + 16;
    s_html_page = malloc(html_size);
    if (s_html_page == NULL) {
        ESP_LOGE(TAG, "Failed to allocate HTML page buffer");
        return ESP_ERR_NO_MEM;
    }
    snprintf(s_html_page, html_size, WEB_PAGE_TEMPLATE, s_js_api_key, s_security_code);

    s_running = true;

    /* Start SensorBus subscriber task */
    xTaskCreate(amap_bus_task, "amap_bus", 4096, NULL, 4, NULL);

    /* Start HTTP server */
    httpd_config_t http_cfg = HTTPD_DEFAULT_CONFIG();
    http_cfg.server_port = 80;
    http_cfg.max_uri_handlers = 10;

    esp_err_t ret = httpd_start(&s_server, &http_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start HTTP server: %s", esp_err_to_name(ret));
        s_running = false;
        free(s_html_page);
        s_html_page = NULL;
        return ret;
    }

    httpd_uri_t uri_index = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = index_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t uri_api = {
        .uri = "/api/gps",
        .method = HTTP_GET,
        .handler = api_gps_handler,
        .user_ctx = NULL,
    };

    httpd_register_uri_handler(s_server, &uri_index);
    httpd_register_uri_handler(s_server, &uri_api);

    httpd_uri_t uri_sensors = {
        .uri = "/api/sensors",
        .method = HTTP_GET,
        .handler = api_sensors_handler,
        .user_ctx = NULL,
    };
    httpd_register_uri_handler(s_server, &uri_sensors);

    ESP_LOGI(TAG, "Amap service started, HTTP server on port 80");
    return ESP_OK;
}

esp_err_t amap_service_stop(void)
{
    if (!s_running) {
        return ESP_OK;
    }

    s_running = false;

    if (s_server != NULL) {
        httpd_stop(s_server);
        s_server = NULL;
    }

    if (s_html_page != NULL) {
        free(s_html_page);
        s_html_page = NULL;
    }

    s_gps_valid = false;
    ESP_LOGI(TAG, "Amap service stopped");
    return ESP_OK;
}
