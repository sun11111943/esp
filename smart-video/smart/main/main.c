#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "led.h"
#include "dht11.h"
#include "mq-2.h"
#include "max30102_app.h"
#include "myiic.h"
#include "atgm336h.h"
#include "ld2410b.h"
#include "MPU6050/mpu6050.h"
#include "sensor_bus.h"
#include "wifi_manager.h"
#include "amap_service.h"
#include "ai_voice.h"
#include "lwip/dns.h"
#include "esp_netif.h"
#include <netdb.h>

#define WIFI_SSID      "3001"
#define WIFI_PASSWORD  "ctdt3001"
#define AMAP_REST_KEY  "12cc689567dfa048b2a5c5aa873ae1f3"
#define AMAP_JS_KEY    "31a4a022209afbc1d6e84cb0738089b9"
#define AMAP_SECURITY_CODE "4f1d6d986747d64b2772fe1065c8d5eb"

void app_main(void)
{
    /* NOTE: 传感器任务暂时屏蔽，方便调试 AI Voice
    esp_err_t ret = SensorBus_Init(16);
    if (ret != ESP_OK)
    {
        ESP_LOGE("APP", "Failed to init sensor bus: %s", esp_err_to_name(ret));
        return;
    }
    */

    led_init();

    wifi_manager_config_t wifi_cfg = {
        .ssid = WIFI_SSID,
        .password = WIFI_PASSWORD,
        .max_retry = 10,
    };
    if (wifi_manager_init(&wifi_cfg) == ESP_OK) {
        wifi_manager_wait_connected();
        /* NOTE: 高德地图服务暂时屏蔽，方便调试 AI Voice
        amap_service_config_t amap_cfg = {
            .rest_api_key = AMAP_REST_KEY,
            .js_api_key = AMAP_JS_KEY,
            .security_js_code = AMAP_SECURITY_CODE,
            .default_lat = 36.2019,
            .default_lng = 117.0879,
        };
        amap_service_start(&amap_cfg);
        */
    }

    /* 预初始化 I2C 总线（确保 ai_voice 使用时总线已就绪） */
    MAX30102_IIC_Init();

    /* NOTE: 传感器任务暂时屏蔽，方便调试 AI Voice
    xTaskCreate(SensorBus_Task_Run, "sensor_log_task", 4096, NULL, 4, NULL);
    xTaskCreate(DHT11_Task_Run, "dht11_task", 4096, NULL, 5, NULL);
    xTaskCreate(MQ2_Task_Run, "mq-2_task", 4096, NULL, 5, NULL);
    xTaskCreate(MAX30102_Task_Run, "max30102_task", 6144, NULL, 5, NULL);
    xTaskCreate(MPU6050_Task_Run, "mpu6050_task", 4096, NULL, 5, NULL);
    xTaskCreate(LD2410B_Task_Run, "ld2410b_task", 3072, NULL, 5, NULL);
    xTaskCreate(ATGM336H_Task_Run, "gps_task", 4096, NULL, 5, NULL);
    */

    /* ---- AI Voice (离线唤醒 + 讯飞星火AI) ---- */
    if (wifi_manager_is_connected()) {
        ESP_LOGI("APP", "Initializing AI Voice system...");
        if (ai_voice_init() == ESP_OK) {
            ai_voice_start();
        } else {
            ESP_LOGE("APP", "AI Voice init failed");
        }
    } else {
        ESP_LOGW("APP", "WiFi not connected, AI Voice disabled");
    }
}
