# V100C 4G模块驱动

本驱动用于控制银尔达V100C 4G Cat.1模块，实现接打电话功能。

## 硬件连接

V100C模块通过UART2连接到ESP32-P4：

| V100C引脚 | ESP32-P4引脚 | 开发板序号 | 说明 |
|-----------|--------------|------------|------|
| TX | GPIO33 | 29 | V100C发送 -> ESP32接收 |
| RX | GPIO32 | 26 | ESP32发送 -> V100C接收 |
| GND | GND | 6/9/14等 | 共地 |
| VCC | 3.3V/5V | 1/2/4等 | 供电（建议独立供电，电流>=2A） |

**注意：**
- 需要插入支持语音通话的手机卡（物联网卡不支持打电话）
- SIM卡需正确插入并已激活
- 模块需要几秒钟启动时间
- GPIO32和GPIO33在ESP32-P4 Function开发板上已引出（序号26和29）

**注意：**
- 需要插入支持语音通话的手机卡（物联网卡不支持打电话）
- SIM卡需正确插入并已激活
- 模块需要几秒钟启动时间

## API说明

### 初始化

```c
#include "v100c.h"

// 初始化V100C模块
esp_err_t ret = V100C_Init();
if (ret != ESP_OK) {
    ESP_LOGE(TAG, "V100C init failed");
    return;
}
```

### 注册事件回调

```c
void call_event_handler(v100c_call_state_t state, const char *phone_number)
{
    switch (state) {
        case V100C_CALL_IDLE:
            printf("空闲\n");
            break;
        case V100C_CALL_RINGING:
            printf("来电: %s\n", phone_number);
            break;
        case V100C_CALL_ACTIVE:
            printf("通话中\n");
            break;
        // ...
    }
}

V100C_RegisterCallback(call_event_handler);
```

### 拨打电话

```c
// 拨打电话
esp_err_t ret = V100C_MakeCall("10086");
if (ret != ESP_OK) {
    ESP_LOGE(TAG, "拨号失败");
}
```

### 接听来电

```c
// 接听来电
if (V100C_GetCallState() == V100C_CALL_RINGING) {
    V100C_AnswerCall();
}
```

### 挂断电话

```c
// 挂断电话
V100C_HangupCall();
```

### 查询通话状态

```c
v100c_call_state_t state = V100C_GetCallState();
```

## 通话状态

| 状态 | 说明 |
|------|------|
| V100C_CALL_IDLE | 空闲状态 |
| V100C_CALL_DIALING | 拨号中 |
| V100C_CALL_RINGING | 来电响铃中 |
| V100C_CALL_ACTIVE | 通话中 |
| V100C_CALL_RELEASED | 通话结束 |

## AT命令参考

常用AT命令：

| 命令 | 功能 |
|------|------|
| AT | 测试通信 |
| ATE0 | 关闭回显 |
| ATD号码; | 拨打电话 |
| ATA | 接听来电 |
| ATH | 挂断电话 |
| AT+CLCC | 查询通话状态 |
| AT+CSQ | 查询信号质量 |
| AT+CPIN? | 查询SIM卡状态 |

## 注意事项

1. **供电要求**：V100C模块峰值电流较大，建议使用独立电源供电，电流至少2A
2. **SIM卡**：必须使用支持语音通话的手机卡，物联网卡不支持
3. **启动时间**：模块上电后需要3-5秒启动，初始化函数会自动等待
4. **引脚配置**：可在board_pins.h中修改UART引脚定义
5. **波特率**：默认115200，一般无需修改

## 示例代码

```c
#include "v100c.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void app_main(void)
{
    // 初始化V100C
    V100C_Init();
    V100C_RegisterCallback(my_callback);

    // 创建V100C任务
    xTaskCreate(V100C_Task_Run, "v100c_task", 4096, NULL, 5, NULL);

    // 延迟后拨打电话
    vTaskDelay(pdMS_TO_TICKS(5000));
    V100C_MakeCall("10086");

    // 30秒后挂断
    vTaskDelay(pdMS_TO_TICKS(30000));
    V100C_HangupCall();
}
```