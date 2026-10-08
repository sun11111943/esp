# V100C 快速开始指南

## 30秒接线指南

```
ESP32-P4 Function开发板          V100C模块
──────────────────────          ─────────
序号26: GPIO32 (TX)  ─────────> RX
序号29: GPIO33 (RX)  <───────── TX
GND (任意GND引脚)    ─────────> GND
                        ┌───── VCC
                        │
                   5V/2A电源
```

## 快速测试步骤

### 1. 硬件准备
- [ ] ESP32-P4 Function开发板
- [ ] 银尔达V100C 4G模块
- [ ] 支持语音通话的手机卡（非物联网卡）
- [ ] 5V/2A以上电源
- [ ] 杜邦线若干

### 2. 接线
- [ ] GPIO32 (序号26) → V100C RX
- [ ] GPIO33 (序号29) → V100C TX
- [ ] GND → V100C GND
- [ ] 5V电源 → V100C VCC

### 3. 插入SIM卡
- [ ] 将手机卡插入V100C模块
- [ ] 确保SIM卡支持语音通话
- [ ] 确保SIM卡已激活

### 4. 编译烧录
```bash
# 编译
idf.py build

# 烧录
idf.py -p COMx flash monitor
```

### 5. 测试打电话
程序会自动：
1. 初始化V100C模块
2. 等待5秒
3. 拨打"13173449126"

## 代码示例

### 基本打电话
```c
#include "v100c.h"

void app_main(void)
{
    // 初始化
    V100C_Init();
    xTaskCreate(V100C_Task_Run, "v100c_task", 4096, NULL, 5, NULL);

    // 拨打电话
    vTaskDelay(pdMS_TO_TICKS(5000));
    V100C_MakeCall("13173449126");
}
```

### 接听来电
```c
void my_callback(v100c_call_state_t state, const char *phone_number)
{
    if (state == V100C_CALL_RINGING) {
        V100C_AnswerCall();  // 自动接听
    }
}

// 注册回调
V100C_RegisterCallback(my_callback);
```

### 挂断电话
```c
V100C_HangupCall();
```

## 常见问题快速解决

### 问题1: 串口无输出
**检查：**
- USB线是否连接
- 串口波特率是否为115200
- 开发板是否正常供电

### 问题2: V100C初始化失败
**检查：**
- TX/RX是否交叉连接
- GND是否连接
- 电源是否充足（5V/2A）
- SIM卡是否插入

### 问题3: 拨打电话失败
**检查：**
- SIM卡是否支持语音通话
- SIM卡是否有余额
- 信号是否良好（查看CSQ值）

## 串口日志示例

正常启动日志：
```
I (1234) V100C: UART2 initialized (TX:32, RX:33, Baud:115200)
I (4234) V100C: V100C module initialized successfully
I (4234) APP: V100C模块已初始化，可以开始打电话
I (9234) APP: 通话状态: 正在拨号 13173449126
I (12345) APP: 通话状态: 通话中 13173449126
```

## 引脚配置修改

如需使用其他引脚，修改 `board_pins.h`：

```c
// 改为GPIO4和GPIO5
#define BSP_V100C_UART_TX_GPIO GPIO_NUM_4
#define BSP_V100C_UART_RX_GPIO GPIO_NUM_5
```

## 详细文档

- [完整README](README.md)
- [引脚配置详情](PIN_CONFIG.md)
- [接线图](WIRING.md)

## 技术支持

如有问题，请检查：
1. 硬件连接是否正确
2. 电源是否充足
3. SIM卡是否正常
4. 串口日志输出