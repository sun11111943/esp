/**
 * @file obstacle_detect.c
 * @brief 障碍物检测实现
 */

#include "obstacle_detect.h"
#include <math.h>

static bool angle_in_range(float angle, float start, float end)
{
    /* 处理跨 0 度的情况, 如 315 -> 45 */
    if (start <= end)
        return (angle >= start && angle < end);
    else
        return (angle >= start || angle < end);
}

esp_err_t obstacle_detect(const ydlidar_point_t    *points,
                          size_t                    count,
                          const obstacle_zone_cfg_t *zones,
                          int                       num_zones,
                          obstacle_result_t         *result)
{
    if (!points || !zones || !result || num_zones <= 0)
        return ESP_ERR_INVALID_ARG;
    if (num_zones > OBSTACLE_MAX_ZONES)
        num_zones = OBSTACLE_MAX_ZONES;

    result->num_zones      = num_zones;
    result->global_min_dist = UINT16_MAX;
    result->global_min_angle = 0;
    result->any_detected    = false;

    for (int z = 0; z < num_zones; z++) {
        obstacle_zone_result_t *r = &result->zones[z];
        r->min_dist_mm = UINT16_MAX;
        r->min_angle   = 0;
        r->valid_count = 0;
        r->detected    = false;

        for (size_t i = 0; i < count; i++) {
            if (points[i].distance == 0) continue;
            if (!angle_in_range(points[i].angle, zones[z].start_angle, zones[z].end_angle))
                continue;

            r->valid_count++;
            if (points[i].distance < r->min_dist_mm) {
                r->min_dist_mm = points[i].distance;
                r->min_angle   = points[i].angle;
            }
        }

        if (r->valid_count > 0 && r->min_dist_mm < zones[z].threshold_mm) {
            r->detected = true;
            result->any_detected = true;
        }

        if (r->valid_count > 0 && r->min_dist_mm < result->global_min_dist) {
            result->global_min_dist  = r->min_dist_mm;
            result->global_min_angle = r->min_angle;
        }
    }

    if (result->global_min_dist == UINT16_MAX)
        result->global_min_dist = 0;

    return ESP_OK;
}