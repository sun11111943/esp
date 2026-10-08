#include "esp_err.h"
#include "esp_log.h"
#include "esp_sntp.h"
#include <time.h>
#include "voice_dialog.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/gpio.h"
#include "led.h"
#include "dht11.h"
#include "mq-2.h"
#include "max30102_app.h"
#include "atgm336h.h"
#include "ld2410b.h"
#include "oled_ssd1306.h"
#include "MPU6050/mpu6050.h"
#include "sensor_bus.h"
#include "wifi_manager.h"
#include "local_server_client.h"
#include "huawei_cloud.h"
#include "wristband.h"
#include "ws2812b.h"
#include "k230_nav.h"
#include "s3_ultrasonic.h"
#include "v100c.h"

#define WIFI_SSID      "3001"
#define WIFI_PASSWORD  "ctdt3001"

static void sntp_wait_sync(void)
{
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "ntp.aliyun.com");
    esp_sntp_setservername(1, "cn.ntp.org.cn");
    esp_sntp_setservername(2, "time.windows.com");
    esp_sntp_init();

    ESP_LOGI("SNTP", "Waiting for time sync...");
    int retry = 0;
    const int max_retries = 30;
    while (esp_sntp_get_sync_status() == SNTP_SYNC_STATUS_RESET && retry < max_retries)
    {
        vTaskDelay(pdMS_TO_TICKS(2000));
        retry++;
        if (retry % 5 == 0)
        {
            ESP_LOGI("SNTP", "Still waiting... retry %d/%d", retry, max_retries);
        }
    }

    if (esp_sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED)
    {
        time_t now = 0;
        struct tm timeinfo = {0};
        time(&now);
        localtime_r(&now, &timeinfo);
        ESP_LOGI("SNTP",
                 "Time synchronized: %04d-%02d-%02d %02d:%02d:%02d",
                 timeinfo.tm_year + 1900,
                 timeinfo.tm_mon + 1,
                 timeinfo.tm_mday,
                 timeinfo.tm_hour,
                 timeinfo.tm_min,
                 timeinfo.tm_sec);
    }
    else
    {
        ESP_LOGW("SNTP", "Time sync timeout after %d retries", retry);
    }
}

static QueueHandle_t s_button_queue = NULL;

static void local_server_ping_task(void *arg)
{
    (void)arg;

    (void)local_server_ping_once();

    vTaskDelete(NULL);
}

static const char *v100c_state_name(v100c_call_state_t state)
{
    switch (state) {
        case V100C_CALL_IDLE:
            return "idle";
        case V100C_CALL_DIALING:
            return "dialing";
        case V100C_CALL_RINGING:
            return "ringing";
        case V100C_CALL_ACTIVE:
            return "active";
        case V100C_CALL_RELEASED:
            return "released";
        default:
            return "unknown";
    }
}

static void v100c_event_handler(v100c_call_state_t state, const char *phone_number)
{
    ESP_LOGI("APP",
             "V100C call state: %s phone=%s",
             v100c_state_name(state),
             (phone_number != NULL && phone_number[0] != '\0') ? phone_number : "-");
}

/* Button callback: runs in wristband receive task context, must not block.
 * Posts the event to a queue; the dedicated task below handles TTS playback. */
static void on_wristband_button_pressed(wristband_side_t side)
{
    if (s_button_queue) {
        int value = (int)side;
        xQueueSend(s_button_queue, &value, 0);
    }
    ws2812b_set_warning();
}

/* Dedicated task: consumes button events and speaks via TTS.
 * Runs at priority 4 (below voice_detect at 5) so it yields to voice commands.
 * TTS calls here won't race with the voice detect task because the voice detect
 * task checks s_playback_active and skips processing while TTS is playing. */
static void button_speak_task(void *arg)
{
    (void)arg;

    int side;
    while (1) {
        if (xQueueReceive(s_button_queue, &side, portMAX_DELAY) == pdTRUE) {
            if (side == WRISTBAND_LEFT) {
                ESP_LOGW("APP", "Left wristband button pressed");
                voice_dialog_speak_text("左手手环用户按下紧急按钮");
            } else {
                ESP_LOGW("APP", "Right wristband button pressed");
                voice_dialog_speak_text("右手手环用户按下紧急按钮");
            }
        }
    }
}

void app_main(void)
{
    esp_err_t ret = SensorBus_Init(16);
    if (ret != ESP_OK)
    {
        ESP_LOGE("APP", "Failed to init sensor bus: %s", esp_err_to_name(ret));
        return;
    }

    led_init();

    wifi_manager_config_t wifi_cfg = {
        .ssid = WIFI_SSID,
        .password = WIFI_PASSWORD,
        .max_retry = 10,
    };
    ret = wifi_manager_init(&wifi_cfg);
    if (ret == ESP_OK)
    {
        ret = wifi_manager_wait_connected();
        if (ret == ESP_OK)
        {
            xTaskCreate(local_server_ping_task, "local_ping", 4096, NULL, 4, NULL);
        }
    }
    if (ret != ESP_OK)
    {
        ESP_LOGW("APP", "WiFi/local ping skipped: %s", esp_err_to_name(ret));
    }

    esp_err_t v100c_ret = V100C_Init();
    if (v100c_ret == ESP_OK) {
        V100C_RegisterCallback(v100c_event_handler);
        xTaskCreate(V100C_Task_Run, "v100c_task", 4096, NULL, 4, NULL);
    } else {
        ESP_LOGW("APP", "V100C phone module skipped: %s", esp_err_to_name(v100c_ret));
    }

    if (ret == ESP_OK)
    {
        sntp_wait_sync();

        /* 手环 UDP 通信初始化 */
        s_button_queue = xQueueCreate(4, sizeof(int));
        xTaskCreate(button_speak_task, "btn_speak", 4096, NULL, 4, NULL);

        esp_err_t wb_ret = wristband_init();
        if (wb_ret == ESP_OK) {
            wristband_register_button_callback(on_wristband_button_pressed);
            ESP_LOGI("APP", "Wristband module initialized");
        } else {
            ESP_LOGW("APP", "Wristband init failed: %s", esp_err_to_name(wb_ret));
        }

#ifdef CONFIG_HUAWEI_CLOUD_ENABLED
        huawei_cloud_config_t cloud_cfg = {
            .server_addr = CONFIG_HUAWEI_CLOUD_SERVER_ADDR,
            .device_id = CONFIG_HUAWEI_CLOUD_DEVICE_ID,
            .device_secret = CONFIG_HUAWEI_CLOUD_DEVICE_SECRET,
            .report_interval_s = CONFIG_HUAWEI_CLOUD_REPORT_INTERVAL_S,
#ifdef CONFIG_HUAWEI_CLOUD_USE_TLS
            .use_tls = true,
#else
            .use_tls = false,
#endif
        };
        esp_err_t cloud_ret = huawei_cloud_start(&cloud_cfg);
        if (cloud_ret != ESP_OK)
        {
            ESP_LOGW("APP", "Huawei Cloud start failed: %s", esp_err_to_name(cloud_ret));
        }
#endif
    }

    xTaskCreate(SensorBus_Task_Run, "sensor_log_task", 4096, NULL, 4, NULL);
    xTaskCreate(DHT11_Task_Run, "dht11_task", 4096, NULL, 5, NULL);
    xTaskCreate(MQ2_Task_Run, "mq-2_task", 4096, NULL, 5, NULL);
    xTaskCreate(MAX30102_Task_Run, "max30102_task", 6144, NULL, 5, NULL);
    xTaskCreate(MPU6050_Task_Run, "mpu6050_task", 4096, NULL, 5, NULL);
    xTaskCreate(LD2410B_Task_Run, "ld2410b_task", 3072, NULL, 5, NULL);
    xTaskCreate(ATGM336H_Task_Run, "gps_task", 4096, NULL, 5, NULL);
    xTaskCreate(OLED_SSD1306_Task_Run, "oled_task", 4096, NULL, 4, NULL);

    ret = voice_dialog_start();
    if (ret != ESP_OK)
    {
        ESP_LOGE("APP", "Failed to start voice dialog: %s", esp_err_to_name(ret));
        return;
    }

    ret = k230_nav_start();
    if (ret != ESP_OK)
    {
        ESP_LOGW("APP", "K230 navigation UART skipped: %s", esp_err_to_name(ret));
    } else {
        esp_err_t ultrasonic_ret = s3_ultrasonic_start();
        if (ultrasonic_ret != ESP_OK)
        {
            ESP_LOGW("APP", "S3 ultrasonic UART skipped: %s", esp_err_to_name(ultrasonic_ret));
        }
    }
}
