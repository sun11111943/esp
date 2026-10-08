# Camera Streaming Feature Design

**Date:** 2026-05-16
**Target:** ESP32-P4-Function-EV-Board v1.4
**Camera Sensor:** SC2336 (SmartSens, 2MP, MIPI-CSI)

## Overview

Add real-time camera streaming to the existing smart IoT project. The camera feed is served as an MJPEG HTTP stream and displayed in a new "摄像头" tab alongside the existing map and sensor tabs.

## Requirements

- Drive the SC2336 camera sensor via MIPI-CSI at 720p (1280x720)
- Stream live video to the browser using MJPEG over HTTP
- Add a dedicated camera tab in the existing bottom tab bar UI
- Support fullscreen, screenshot, and stream refresh in the frontend

## Architecture

### Data Flow

```
SC2336 Sensor (MIPI-CSI)
       |
  MIPI-CSI Controller (ESP32-P4 hardware)
       |
  ISP Image Processing (auto white balance / exposure / color)
       |
  JPEG Hardware Encoder
       |
  Frame Buffers (PSRAM, double-buffered)
       |
  HTTP Server Endpoint GET /stream
       |
  Browser <img src="/stream"> (MJPEG)
```

### New Files

```
components/BSP/CAMERA/
  sc2336.c          -- SC2336 sensor I2C register initialization
  sc2336.h          -- Sensor configuration header
  camera_driver.c   -- MIPI-CSI + ISP + JPEG encoding + frame capture
  camera_driver.h   -- Camera driver public API
```

### Modified Files

- `components/BSP/CMakeLists.txt` -- Add CAMERA subdirectory
- `components/BSP/board_pins.h` -- Add camera pin definitions (I2C control, MIPI-CSI clock, PWDN, RESET)
- `components/AMAP/src/amap_service.c` -- Register `/stream` endpoint
- `components/AMAP/src/web_page.h` -- Add third "摄像头" tab
- `main/main.c` -- Initialize camera driver

## Component 1: Camera Driver

### SC2336 Sensor Initialization

SC2336 is configured via SCCB (I2C-like) control lines on the MIPI-CSI interface.

**Power-on sequence:**
1. Assert PWDN pin high, then release RESET
2. Wait 20ms for sensor stabilization
3. Read Chip ID via I2C (registers 0x3107-0x3108) to verify communication
4. Write register table to configure:
   - Output resolution: 1280x720
   - MIPI-CSI lanes: 1 data lane + 1 clock lane
   - Frame rate: 15-25fps (adjusted by MIPI clock)
   - Color format: YUV422 or RAW (ISP handles conversion)
5. Write start-stream register to begin frame output

### MIPI-CSI Channel Configuration

ESP32-P4 MIPI-CSI controller settings:
- **D-PHY clock frequency:** Per SC2336 MIPI output clock (typically 400-800MHz)
- **Data lanes:** 1 lane
- **Virtual channel:** VC0 (default)
- **Data type:** RAW10 or YUV422 (matching SC2336 output)

### JPEG Hardware Encoding

ESP32-P4 built-in JPEG encoder:
- **Input:** YUV frames from ISP output
- **Output:** JPEG compressed data
- **Quality:** Configurable (recommended 80-85 for balance)
- **Frame size:** ~30-80KB per 720p JPEG frame (varies with scene complexity)

### Frame Buffer Management

Double-buffering strategy:
- `frame_buf[0]` and `frame_buf[1]`, each 100KB in PSRAM
- Encoder writes to one buffer while HTTP stream reads from the other
- Synchronization via mutex and semaphore
- `SemaphoreHandle_t` signals HTTP stream task when a frame is ready

### Public API

```c
// camera_driver.h
esp_err_t camera_init(void);
esp_err_t camera_start(void);
esp_err_t camera_stop(void);
esp_err_t camera_capture_jpeg(uint8_t **buf, size_t *len, TickType_t timeout);
void camera_release_frame(void);
```

- `camera_init()` -- Initialize MIPI-CSI, ISP, JPEG encoder, allocate buffers
- `camera_start()` -- Start SC2336 sensor, begin frame capture loop
- `camera_capture_jpeg()` -- Get pointer and length of one JPEG frame (blocks until ready)
- `camera_release_frame()` -- Release current frame buffer, allow new frame write
- Internal FreeRTOS task continuously reads frames from MIPI-CSI, processes through ISP and JPEG encoder, stores in double buffer

## Component 2: HTTP Streaming Endpoint

### New Endpoint: `GET /stream`

Registered on the existing HTTP server (port 80).

**Response format:**
```
HTTP/1.1 200 OK
Content-Type: multipart/x-mixed-replace; boundary=frame

--frame
Content-Type: image/jpeg
Content-Length: 51234

<JPEG data>
--frame
Content-Type: image/jpeg
Content-Length: 48721

<JPEG data>
...
```

Standard MJPEG stream format, natively supported by browser `<img>` tags.

### Stream Handler Logic

1. Client sends GET `/stream`
2. Server sets header `Content-Type: multipart/x-mixed-replace; boundary=frame`
3. Loop:
   - Call `camera_capture_jpeg()` to get one JPEG frame
   - Write boundary + Content-Type + Content-Length + frame data
   - Call `camera_release_frame()`
   - If client disconnects (send returns error), break loop and clean up
4. Each connection is an independent handler invocation; multiple clients can watch simultaneously (each reads the latest frame from the double buffer independently)

### Concurrency Control

- `camera_capture_jpeg()` uses semaphore internally; multiple `/stream` clients can wait for the same frame
- Frame data is not overwritten until all consumers have read it (reference count or wait-for-all-release)
- Maximum concurrent connections limited to 3 to prevent resource exhaustion

### Timeout Handling

- If no new frame is ready within 5 seconds (camera error), send a boundary keep-alive or return 503 error

## Component 3: Frontend Camera Tab

### Tab Bar Extension

Bottom tab bar expands from 2 to 3 tabs:

| Tab | Icon | Text | Function |
|-----|------|------|----------|
| Map Navigation | Location icon | 地图 | Amap navigation |
| Sensors | Sensor icon | 传感器 | Sensor data cards |
| Camera | Camera icon | 摄像头 | Live video stream |

### Camera Tab Page Layout

Top to bottom:

1. **Status bar** -- "实时监控" title + connection status indicator (green dot = connected, red = disconnected)

2. **Video stream area** -- Occupies main page space
   - `<img src="/stream">` tag receives MJPEG stream
   - Width 100%, height auto (maintains 16:9 aspect ratio)
   - Black background, centered display
   - "正在连接摄像头..." loading hint while stream initializes

3. **Bottom control bar** -- 3 action buttons:
   - **Fullscreen** -- Uses Fullscreen API to enter fullscreen mode
   - **Screenshot** -- Draws current frame to hidden canvas, triggers JPEG download
   - **Refresh** -- Disconnects and reconnects stream (for recovery from errors)

### Implementation Details

- **Screenshot:** Create hidden `<canvas>`, draw `<img>` current frame, use `canvas.toDataURL('image/jpeg')` to generate download link
- **Connection status:** Listen to `<img>` `error` and `load` events. 3 consecutive errors show "摄像头未就绪" prompt
- **Fullscreen adaptation:** In fullscreen mode, hide tab bar and status bar, video fills entire screen
- **Page visibility:** When switching to other tabs, pause stream (remove src); when switching back, reload. Saves bandwidth and CPU
- **CSS styling:** Follows existing blue/purple theme, glassmorphism effects, and card style for visual consistency
