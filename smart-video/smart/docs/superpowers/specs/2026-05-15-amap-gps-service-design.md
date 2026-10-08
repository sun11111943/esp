# Amap GPS Service Design

## Overview

为ESP32-P4开发板添加高德地图定位显示功能。ESP32作为HTTP服务器，提供GPS坐标API和嵌入式Web页面，在浏览器中实时显示设备在高德地图上的位置。

## Architecture

```
ATGM336H GPS模块 (UART) → atgm336h解析NMEA → SensorBus发布GPS数据
                                                    ↓
amap_service组件订阅SensorBus → WGS84→GCJ02坐标转换
                                    ↓
HTTP Server (端口80)
├── GET /          → 嵌入式HTML页面（每3秒刷新位置）
└── GET /api/gps   → JSON: {"lat":39.90,"lng":116.40,"valid":true}
```

前端HTML页面直接用`<img>`标签请求高德静态地图API显示地图图片，ESP32不代理图片数据。

## Component: `components/AMAP/`

### Files

| 文件 | 说明 |
|------|------|
| `CMakeLists.txt` | 组件构建配置 |
| `include/amap_service.h` | 公共API头文件 |
| `src/amap_service.c` | HTTP服务器、坐标转换、GPS数据管理 |
| `src/web_page.h` | 嵌入式HTML页面（C字符串常量） |

### Public API

```c
// amap_service.h
esp_err_t amap_service_start(const char *amap_api_key);
esp_err_t amap_service_stop(void);
```

- `amap_service_start`: 启动HTTP服务器，开始订阅SensorBus GPS数据
- `amap_service_stop`: 停止HTTP服务器，释放资源

### WGS84→GCJ02 Coordinate Conversion

在`amap_service.c`中实现本地坐标转换算法：
- 输入：WGS84经纬度（来自GPS模块）
- 输出：GCJ02经纬度（高德坐标系）
- 算法：标准的WGS84→GCJ02偏移算法（`delta_lat`/`delta_lon`计算）
- 不需要调用任何外部API

### HTTP Server

基于ESP-IDF的`httpd`组件（`esp_http_server.h`），监听80端口。

**Endpoint: GET /**
- 返回嵌入式HTML页面
- Content-Type: text/html

**Endpoint: GET /api/gps**
- 返回当前GPS坐标的JSON
- Content-Type: application/json
- 响应格式：
  - GPS有效：`{"lat":39.9042,"lng":116.4074,"valid":true}`
  - GPS无效：`{"lat":0,"lng":0,"valid":false}`

### Web Page (Embedded HTML)

嵌入在`web_page.h`中的HTML/JS页面：
- 每3秒fetch `/api/gps` 获取最新坐标
- 用高德静态地图API（REST API Key）生成地图图片：
  ```
  https://restapi.amap.com/v3/staticmap?location=lng,lat&zoom=15&size=600*400&markers=mid,0xFF0000,:lng,lat&key=YOUR_KEY
  ```
- GPS无效时显示"定位中..."提示
- 显示当前经纬度文本信息

### Integration with main.c

```c
#include "amap_service.h"

// WiFi连接成功后启动
amap_service_start("YOUR_AMAP_REST_API_KEY");
```

在`app_main()`中，WiFi连接成功后调用。组件内部自动创建任务订阅SensorBus获取GPS数据。

## Dependencies

- ESP-IDF `esp_http_server` 组件（已内置）
- 已有的`sensor_bus`组件（获取GPS数据）
- 已有的`wifi_manager`组件（确保网络连接）
- 高德地图Web服务REST API Key（用户提供）

## Resource Usage

- HTTP服务器任务栈：4096 bytes
- SensorBus订阅任务栈：2048 bytes（复用现有架构）
- 无大缓冲区分配（不代理地图图片）
- GPS数据每3秒更新一次
