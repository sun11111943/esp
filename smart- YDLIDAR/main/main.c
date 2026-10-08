#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "ydlidar.h"
#include "obstacle_detect.h"

static const char *TAG = "app";

static const obstacle_zone_cfg_t zones[] = {
    { .start_angle = 315, .end_angle = 45,  .threshold_mm = 1000 },
    { .start_angle = 45,  .end_angle = 135, .threshold_mm = 600 },
    { .start_angle = 135, .end_angle = 225, .threshold_mm = 600 },
    { .start_angle = 225, .end_angle = 315, .threshold_mm = 600 },
};

static const char *zone_names[] = { "FRONT", "RIGHT", "BACK", "LEFT" };

void app_main(void)
{
    ESP_LOGI(TAG, "YDLIDAR X2 + ESP32-P4 (RX only)");

    ydlidar_config_t cfg = YDLIDAR_DEFAULT_CONFIG();
    ydlidar_handle_t lidar = NULL;

    esp_err_t r = ydlidar_init(&cfg, &lidar);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "init failed: %s", esp_err_to_name(r));
        return;
    }

    ESP_LOGI(TAG, "waiting for scan data...");

    static ydlidar_point_t pts[YDLIDAR_MAX_POINTS];
    obstacle_result_t obs;
    size_t cnt = 0;

    while (1) {
        r = ydlidar_get_scan(lidar, pts, YDLIDAR_MAX_POINTS, &cnt, 5000);
        if (r != ESP_OK) {
            ESP_LOGW(TAG, "scan timeout");
            continue;
        }

        obstacle_detect(pts, cnt, zones, 4, &obs);

        if (obs.any_detected) {
            printf("[OBSTACLE] ");
            for (int i = 0; i < obs.num_zones; i++) {
                if (obs.zones[i].detected) {
                    printf("%s(%.0fmm) ", zone_names[i], obs.zones[i].min_dist_mm);
                }
            }
            printf("  closest: %.0fmm @ %.0f deg\n",
                   obs.global_min_dist, obs.global_min_angle);
        }
    }
}