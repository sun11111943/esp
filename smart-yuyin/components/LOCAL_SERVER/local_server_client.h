#ifndef __LOCAL_SERVER_CLIENT_H__
#define __LOCAL_SERVER_CLIENT_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t local_server_ping_once(void);
esp_err_t local_server_ask_weather(char *response, size_t response_size);
esp_err_t local_server_ask_weather_city(const char *city, char *response, size_t response_size);
esp_err_t local_server_upload_wav(const int16_t *pcm,
                                  size_t pcm_bytes,
                                  int sample_rate,
                                  int channels,
                                  int bits_per_sample,
                                  char *response,
                                  size_t response_size);
esp_err_t local_server_upload_wav_with_location(const int16_t *pcm,
                                                size_t pcm_bytes,
                                                int sample_rate,
                                                int channels,
                                                int bits_per_sample,
                                                bool has_location,
                                                float latitude,
                                                float longitude,
                                                char *response,
                                                size_t response_size);

#ifdef __cplusplus
}
#endif

#endif
