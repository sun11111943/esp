#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "v100c.h"

static const char *TAG = "APP";

// 测试电话号码 - 修改为你想拨打的号码
#define TEST_PHONE_NUMBER "18769291617"

static void v100c_event_handler(v100c_call_state_t state, const char *phone_number)
{
    switch (state) {
        case V100C_CALL_IDLE:
            ESP_LOGI(TAG, "通话状态: 空闲");
            break;
        case V100C_CALL_DIALING:
            ESP_LOGI(TAG, "通话状态: 正在拨号 %s", phone_number ? phone_number : "");
            break;
        case V100C_CALL_RINGING:
            ESP_LOGI(TAG, "通话状态: 来电响铃 %s", phone_number ? phone_number : "");
            break;
        case V100C_CALL_ACTIVE:
            ESP_LOGI(TAG, "通话状态: 通话中 %s", phone_number ? phone_number : "");
            break;
        case V100C_CALL_RELEASED:
            ESP_LOGI(TAG, "通话状态: 通话结束");
            break;
        default:
            break;
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "V100C 电话测试程序");
    ESP_LOGI(TAG, "========================================");

    // 初始化 V100C
    esp_err_t ret = V100C_Init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "V100C 初始化失败: %s", esp_err_to_name(ret));
        return;
    }

    // 注册回调
    V100C_RegisterCallback(v100c_event_handler);

    // 启动 V100C 任务
    xTaskCreate(V100C_Task_Run, "v100c_task", 4096, NULL, 5, NULL);

    ESP_LOGI(TAG, "V100C 模块已初始化");
    ESP_LOGI(TAG, "等待 10 秒让模块完全启动...");
    vTaskDelay(pdMS_TO_TICKS(10000));

    // 发送短信 "OK" (十六进制: 4F4B)
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "发送短信到: %s, 内容: OK", TEST_PHONE_NUMBER);
    ESP_LOGI(TAG, "========================================");
    V100C_SendSMS(TEST_PHONE_NUMBER, "4F4B");

    // 等待短信发送完成，模块空闲后再拨号
    ESP_LOGI(TAG, "等待 5 秒让短信发送完成...");
    vTaskDelay(pdMS_TO_TICKS(5000));

    // 拨打电话
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "拨打电话: %s", TEST_PHONE_NUMBER);
    ESP_LOGI(TAG, "========================================");
    V100C_MakeCall(TEST_PHONE_NUMBER);

    // 通话 30 秒后挂断
    ESP_LOGI(TAG, "等待 30 秒后自动挂断...");
    vTaskDelay(pdMS_TO_TICKS(30000));

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "挂断电话");
    ESP_LOGI(TAG, "========================================");
    V100C_HangupCall();

    ESP_LOGI(TAG, "测试完成，进入待机模式...");
    ESP_LOGI(TAG, "可以通过串口发送 JSON 命令:");
    ESP_LOGI(TAG, "  拨号: {\"cmd\":\"call\",\"phone\":\"13800138000\"}");
    ESP_LOGI(TAG, "  挂断: {\"cmd\":\"hangup\"}");

    // 保持运行
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
