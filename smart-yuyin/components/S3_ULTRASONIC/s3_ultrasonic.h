#ifndef __S3_ULTRASONIC_H__
#define __S3_ULTRASONIC_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define S3_RADAR_ZONE_COUNT 8

typedef enum {
    S3_RADAR_ZONE_FRONT = 0,
    S3_RADAR_ZONE_FRONT_RIGHT,
    S3_RADAR_ZONE_RIGHT,
    S3_RADAR_ZONE_BACK_RIGHT,
    S3_RADAR_ZONE_BACK,
    S3_RADAR_ZONE_BACK_LEFT,
    S3_RADAR_ZONE_LEFT,
    S3_RADAR_ZONE_FRONT_LEFT,
} s3_radar_zone_t;

typedef struct {
    uint8_t detected_mask;
    uint16_t distance_mm[S3_RADAR_ZONE_COUNT];
    int nearest_zone;
    uint16_t nearest_distance_mm;
} s3_radar_state_t;

esp_err_t s3_ultrasonic_start(void);
esp_err_t s3_ultrasonic_set_radar_enabled(bool enabled);
bool s3_ultrasonic_get_radar_enabled(void);
bool s3_ultrasonic_parse_distance_line(const char *line, float *distance_cm);
bool s3_ultrasonic_parse_radar_line(const char *line, s3_radar_state_t *state);
int s3_ultrasonic_format_k230_distance(char *buffer, size_t buffer_size, float distance_cm);

#ifdef __cplusplus
}
#endif

#endif
