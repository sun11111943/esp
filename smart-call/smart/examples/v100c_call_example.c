/**
 * V100C 打电话示例代码
 *
 * 硬件连接：
 * - V100C TX -> ESP32-P4 GPIO32
 * - V100C RX -> ESP32-P4 GPIO33
 * - V100C GND -> ESP32-P4 GND
 *
 * 通信协议：
 * - ESP32-P4 -> V100C: JSON命令 {"cmd":"call","phone":"xxx"} 或 {"cmd":"hangup"}
 * - V100C -> ESP32-P4: JSON状态 {"status":"ready/dialing/connected/ringing/...","phone":"xxx"}
 */

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "v100c.h"

static const char *TAG = "EXAMPLE";

#define TEST_PHONE_NUMBER "13173449126"

void call_event_callback(v100c_call_state_t state, const char *phone_number)
{
    switch (state) {
        case V100C_CALL_IDLE:
            ESP_LOGI(TAG, "状态: 空闲");
            break;
        case V100C_CALL_DIALING:
            ESP_LOGI(TAG, "状态: 正在拨号 %s", phone_number ? phone_number : "");
            break;
        case V100C_CALL_RINGING:
            ESP_LOGI(TAG, "状态: 来电 %s", phone_number ? phone_number : "");
            // 来电自动由V100C脚本处理（响2声自动接听）
            break;
        case V100C_CALL_ACTIVE:
            ESP_LOGI(TAG, "状态: 通话中 %s", phone_number ? phone_number : "");
            break;
        case V100C_CALL_RELEASED:
            ESP_LOGI(TAG, "状态: 通话结束");
            break;
        default:
            break;
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "V100C 示例启动");

    esp_err_t ret = V100C_Init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "V100C初始化失败: %s", esp_err_to_name(ret));
        return;
    }

    V100C_RegisterCallback(call_event_callback);
    xTaskCreate(V100C_Task_Run, "v100c_task", 4096, NULL, 5, NULL);

    // 等待V100C就绪
    vTaskDelay(pdMS_TO_TICKS(15000));

    // 拨打电话
    ESP_LOGI(TAG, "拨打: %s", TEST_PHONE_NUMBER);
    V100C_MakeCall(TEST_PHONE_NUMBER);

    // 30秒后挂断
    vTaskDelay(pdMS_TO_TICKS(30000));
    V100C_HangupCall();
    ESP_LOGI(TAG, "已挂断");

    // 保持运行，等待来电
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
