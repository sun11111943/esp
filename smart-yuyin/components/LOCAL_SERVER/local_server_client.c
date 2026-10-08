#include "local_server_client.h"

#include "esp_http_client.h"
#include "esp_log.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LOCAL_SERVER_PING_URL          "http://192.168.3.237:8000/ping"
#define LOCAL_SERVER_WEATHER_URL       "http://192.168.3.237:8000/ask?text=%E5%A4%A9%E6%B0%94"
#define LOCAL_SERVER_TAIAN_WEATHER_URL "http://192.168.3.237:8000/ask?city=taian"
#define LOCAL_SERVER_JINAN_WEATHER_URL "http://192.168.3.237:8000/ask?city=jinan"
#define LOCAL_SERVER_UPLOAD_AUDIO_URL  "http://192.168.3.237:8000/upload_audio"

static const char *TAG = "LOCAL_SERVER";

static esp_err_t local_server_get(const char *label, const char *url, char *response, size_t response_size)
{
    char local_response[256] = {0};
    char *body = response;
    size_t body_size = response_size;

    if (body == NULL || body_size == 0) {
        body = local_response;
        body_size = sizeof(local_response);
    }
    body[0] = '\0';

    esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = 5000,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        ESP_LOGE(TAG, "%s: failed to create HTTP client", label);
        return ESP_ERR_NO_MEM;
    }

    esp_err_t ret = esp_http_client_open(client, 0);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "%s: HTTP open failed: %s", label, esp_err_to_name(ret));
        esp_http_client_cleanup(client);
        return ret;
    }

    int content_length = esp_http_client_fetch_headers(client);
    int read_len = esp_http_client_read_response(client, body, body_size - 1);
    int status_code = esp_http_client_get_status_code(client);

    if (read_len >= 0) {
        body[read_len] = '\0';
        ESP_LOGI(TAG,
                 "%s: HTTP status=%d length=%d body=%s",
                 label,
                 status_code,
                 content_length,
                 body);
    } else {
        ESP_LOGE(TAG, "%s: HTTP read failed: %d", label, read_len);
        ret = ESP_FAIL;
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (ret != ESP_OK) {
        return ret;
    }
    return (status_code >= 200 && status_code < 300) ? ESP_OK : ESP_FAIL;
}

esp_err_t local_server_ping_once(void)
{
    return local_server_get("ping", LOCAL_SERVER_PING_URL, NULL, 0);
}

esp_err_t local_server_ask_weather(char *response, size_t response_size)
{
    return local_server_ask_weather_city(NULL, response, response_size);
}

esp_err_t local_server_ask_weather_city(const char *city, char *response, size_t response_size)
{
    const char *url = LOCAL_SERVER_WEATHER_URL;
    const char *label = "weather";

    if (city != NULL && strcmp(city, "taian") == 0) {
        url = LOCAL_SERVER_TAIAN_WEATHER_URL;
        label = "weather-taian";
    } else if (city != NULL && strcmp(city, "jinan") == 0) {
        url = LOCAL_SERVER_JINAN_WEATHER_URL;
        label = "weather-jinan";
    }

    return local_server_get(label, url, response, response_size);
}

static void wav_put_u16(uint8_t *dst, uint16_t value)
{
    dst[0] = (uint8_t)(value & 0xff);
    dst[1] = (uint8_t)((value >> 8) & 0xff);
}

static void wav_put_u32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value & 0xff);
    dst[1] = (uint8_t)((value >> 8) & 0xff);
    dst[2] = (uint8_t)((value >> 16) & 0xff);
    dst[3] = (uint8_t)((value >> 24) & 0xff);
}

static void wav_make_header(uint8_t header[44],
                            size_t pcm_bytes,
                            int sample_rate,
                            int channels,
                            int bits_per_sample)
{
    uint32_t byte_rate = (uint32_t)(sample_rate * channels * bits_per_sample / 8);
    uint16_t block_align = (uint16_t)(channels * bits_per_sample / 8);

    memcpy(&header[0], "RIFF", 4);
    wav_put_u32(&header[4], (uint32_t)(36 + pcm_bytes));
    memcpy(&header[8], "WAVE", 4);
    memcpy(&header[12], "fmt ", 4);
    wav_put_u32(&header[16], 16);
    wav_put_u16(&header[20], 1);
    wav_put_u16(&header[22], (uint16_t)channels);
    wav_put_u32(&header[24], (uint32_t)sample_rate);
    wav_put_u32(&header[28], byte_rate);
    wav_put_u16(&header[32], block_align);
    wav_put_u16(&header[34], (uint16_t)bits_per_sample);
    memcpy(&header[36], "data", 4);
    wav_put_u32(&header[40], (uint32_t)pcm_bytes);
}

esp_err_t local_server_upload_wav_with_location(const int16_t *pcm,
                                                size_t pcm_bytes,
                                                int sample_rate,
                                                int channels,
                                                int bits_per_sample,
                                                bool has_location,
                                                float latitude,
                                                float longitude,
                                                char *response,
                                                size_t response_size)
{
    if (pcm == NULL || pcm_bytes == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    char local_response[256] = {0};
    char *body = response;
    size_t body_size = response_size;
    if (body == NULL || body_size == 0) {
        body = local_response;
        body_size = sizeof(local_response);
    }
    body[0] = '\0';

    char upload_url[192] = LOCAL_SERVER_UPLOAD_AUDIO_URL;
    if (has_location) {
        int len = snprintf(upload_url,
                           sizeof(upload_url),
                           "%s?gps=1&lat=%.6f&lon=%.6f",
                           LOCAL_SERVER_UPLOAD_AUDIO_URL,
                           (double)latitude,
                           (double)longitude);
        if (len < 0 || len >= (int)sizeof(upload_url)) {
            ESP_LOGW(TAG, "upload-audio: location URL truncated, sending without location");
            strncpy(upload_url, LOCAL_SERVER_UPLOAD_AUDIO_URL, sizeof(upload_url) - 1);
            upload_url[sizeof(upload_url) - 1] = '\0';
        }
    }

    esp_http_client_config_t config = {
        .url = upload_url,
        .timeout_ms = 5000,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        ESP_LOGE(TAG, "upload-audio: failed to create HTTP client");
        return ESP_ERR_NO_MEM;
    }

    esp_http_client_set_method(client, HTTP_METHOD_POST);
    esp_http_client_set_header(client, "Content-Type", "audio/wav");

    size_t wav_bytes = 44 + pcm_bytes;
    esp_err_t ret = esp_http_client_open(client, (int)wav_bytes);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "upload-audio: HTTP open failed: %s", esp_err_to_name(ret));
        esp_http_client_cleanup(client);
        return ret;
    }

    uint8_t header[44] = {0};
    wav_make_header(header, pcm_bytes, sample_rate, channels, bits_per_sample);

    int written = esp_http_client_write(client, (const char *)header, sizeof(header));
    if (written != sizeof(header)) {
        ESP_LOGE(TAG, "upload-audio: failed to write wav header, written=%d", written);
        ret = ESP_FAIL;
    }

    if (ret == ESP_OK) {
        written = esp_http_client_write(client, (const char *)pcm, (int)pcm_bytes);
        if (written != (int)pcm_bytes) {
            ESP_LOGE(TAG, "upload-audio: failed to write pcm, written=%d expected=%u",
                     written,
                     (unsigned)pcm_bytes);
            ret = ESP_FAIL;
        }
    }

    int content_length = -1;
    int read_len = -1;
    int status_code = -1;
    if (ret == ESP_OK) {
        content_length = esp_http_client_fetch_headers(client);
        read_len = esp_http_client_read_response(client, body, body_size - 1);
        status_code = esp_http_client_get_status_code(client);

        if (read_len >= 0) {
            body[read_len] = '\0';
            ESP_LOGI(TAG,
                     "upload-audio: HTTP status=%d length=%d body=%s",
                     status_code,
                     content_length,
                     body);
        } else {
            ESP_LOGE(TAG, "upload-audio: HTTP read failed: %d", read_len);
            ret = ESP_FAIL;
        }
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (ret != ESP_OK) {
        return ret;
    }
    return (status_code >= 200 && status_code < 300) ? ESP_OK : ESP_FAIL;
}

esp_err_t local_server_upload_wav(const int16_t *pcm,
                                  size_t pcm_bytes,
                                  int sample_rate,
                                  int channels,
                                  int bits_per_sample,
                                  char *response,
                                  size_t response_size)
{
    return local_server_upload_wav_with_location(pcm,
                                                 pcm_bytes,
                                                 sample_rate,
                                                 channels,
                                                 bits_per_sample,
                                                 false,
                                                 0.0f,
                                                 0.0f,
                                                 response,
                                                 response_size);
}
