#pragma once
/**
 * @file obstacle_detect.h
 * @brief 基于 YDLIDAR 扫描数据的障碍物检测
 *
 * 支持将 360 度划分为多个检测区域, 每个区域独立设置距离阈值.
 */

#include "ydlidar.h"
#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OBSTACLE_MAX_ZONES  8

typedef struct {
    float start_angle;
    float end_angle;
    float threshold_mm;
} obstacle_zone_cfg_t;

typedef struct {
    float min_dist_mm;
    float min_angle;
    int   valid_count;
    bool  detected;
} obstacle_zone_result_t;

typedef struct {
    obstacle_zone_result_t zones[OBSTACLE_MAX_ZONES];
    int   num_zones;
    float global_min_dist;
    float global_min_angle;
    bool  any_detected;
} obstacle_result_t;

esp_err_t obstacle_detect(const ydlidar_point_t    *points,
                          size_t                    count,
                          const obstacle_zone_cfg_t *zones,
                          int                       num_zones,
                          obstacle_result_t         *result);

#ifdef __cplusplus
}
#endif