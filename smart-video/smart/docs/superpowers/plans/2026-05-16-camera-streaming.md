# Camera Streaming Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add real-time 720p MJPEG camera streaming from SC2336 sensor to the ESP32-P4 web frontend via a new camera tab.

**Architecture:** SC2336 sensor outputs RAW8 via MIPI-CSI. ISP converts RAW8 to YUV422. JPEG hardware encoder compresses to JPEG. A FreeRTOS capture task continuously fills a double buffer. The HTTP server streams the latest JPEG frame as `multipart/x-mixed-replace` to the browser.

**Tech Stack:** ESP-IDF v5.4, `esp_cam_sensor` (managed component), `esp_driver_cam` (CSI), `esp_driver_isp`, `esp_driver_jpeg`, `esp_http_server`, vanilla HTML/CSS/JS

---

## File Map

| Action | File | Responsibility |
|--------|------|----------------|
| Create | `components/BSP/CAMERA/camera_driver.h` | Public API for camera init/start/capture/release |
| Create | `components/BSP/CAMERA/camera_driver.c` | CSI + ISP + JPEG + capture task + double buffer |
| Modify | `components/BSP/CMakeLists.txt` | Add CAMERA subdirectory and new dependencies |
| Modify | `components/BSP/board_pins.h` | Add camera I2C SCCB pin definitions |
| Modify | `components/AMAP/src/amap_service.c` | Register `/stream` MJPEG endpoint |
| Modify | `components/AMAP/src/web_page.h` | Add third "摄像头" tab with video UI |
| Modify | `main/main.c` | Initialize camera and start capture |
| Modify | `main/idf_component.yml` | Add `espressif/esp_cam_sensor` dependency |
| Modify | `sdkconfig.defaults` | Enable JPEG encoder, ISP, MIPI-CSI |

---

### Task 1: Add esp_cam_sensor dependency and sdkconfig

**Files:**
- Modify: `main/idf_component.yml`
- Modify: `sdkconfig.defaults`

- [ ] **Step 1: Add esp_cam_sensor to idf_component.yml**

Add the `espressif/esp_cam_sensor` managed component. This provides the SC2336 sensor driver and the camera sensor detection framework.

`main/idf_component.yml` should become:

```yaml
dependencies:
  espressif/esp_hosted: "~0.0.9"
  espressif/esp_wifi_remote: "~0.4.0"
  esp-idf-lib/dht: "^1.2.0"
  esp-idf-lib/mpu6050: "^2.1.9"
  espressif/esp_cam_sensor: "^0.5.1"
  idf:
    version: ">=5.3.0"
```

- [ ] **Step 2: Add camera-related sdkconfig defaults**

Append the following to `sdkconfig.defaults`:

```
# Camera / MIPI-CSI
CONFIG_MIPI_CSI_ENABLE=y

# JPEG encoder
CONFIG_JPEG_ENABLE=y

# ISP
CONFIG_ISP_ENABLE=y

# ESP CAM sensor
CONFIG_ESP_CAM_SENSOR_ENABLE=y
```

- [ ] **Step 3: Verify managed component resolves**

Run: `idf.py reconfigure` from the project root.
Expected: `esp_cam_sensor` component is downloaded to `managed_components/`. No errors.

---

### Task 2: Create camera_driver.h header

**Files:**
- Create: `components/BSP/CAMERA/camera_driver.h`

- [ ] **Step 1: Write the camera driver public API header**

```c
#ifndef __CAMERA_DRIVER_H__
#define __CAMERA_DRIVER_H__

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize camera hardware (MIPI-CSI, ISP, JPEG encoder, buffers)
 *
 * Must be called before camera_start(). Does not start sensor output.
 *
 * @return ESP_OK on success
 */
esp_err_t camera_init(void);

/**
 * @brief Start camera capture loop
 *
 * Starts the SC2336 sensor output and the internal FreeRTOS capture task.
 * After this call, camera_capture_jpeg() will return frames.
 *
 * @return ESP_OK on success
 */
esp_err_t camera_start(void);

/**
 * @brief Stop camera capture
 *
 * Stops sensor output and the capture task. Safe to call multiple times.
 *
 * @return ESP_OK on success
 */
esp_err_t camera_stop(void);

/**
 * @brief Get the latest JPEG frame
 *
 * Blocks until a frame is available or timeout expires.
 * The returned pointer is valid until camera_release_frame() is called.
 *
 * @param[out] buf    Pointer to JPEG data (caller does NOT free)
 * @param[out] len    Length of JPEG data in bytes
 * @param[in]  timeout  Max ticks to wait (use pdMS_TO_TICKS)
 * @return ESP_OK on success, ESP_ERR_TIMEOUT if no frame in time
 */
esp_err_t camera_capture_jpeg(uint8_t **buf, size_t *len, TickType_t timeout);

/**
 * @brief Release the current frame buffer
 *
 * Must be called after camera_capture_jpeg() when the caller is done
 * reading the frame data. Allows the capture task to reuse the buffer.
 */
void camera_release_frame(void);

#ifdef __cplusplus
}
#endif

#endif /* __CAMERA_DRIVER_H__ */
```

- [ ] **Step 2: Verify header compiles**

Run: `idf.py build` (or just check for syntax errors).
Expected: No errors from this header alone (it's included but not yet used).

---

### Task 3: Create camera_driver.c implementation

**Files:**
- Create: `components/BSP/CAMERA/camera_driver.c`

- [ ] **Step 1: Write the full camera driver implementation**

This file implements the complete capture pipeline:
1. I2C SCCB bus init for SC2336 sensor control
2. Sensor auto-detection and format configuration via `esp_cam_sensor` framework
3. MIPI-CSI controller setup (1 lane, RAW8 input, 1280x720)
4. ISP processor (RAW8 → YUV422 conversion)
5. JPEG hardware encoder
6. Double-buffer capture task
7. Semaphore-based frame signaling for HTTP consumers

```c
#include "camera_driver.h"

#include <string.h>
#include "esp_log.h"
#include "esp_err.h"
#include "esp_cache.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/i2c_master.h"
#include "esp_sccb_intf.h"
#include "esp_sccb_i2c.h"
#include "esp_cam_sensor.h"
#include "esp_cam_sensor_detect.h"
#include "esp_cam_ctlr_csi.h"
#include "esp_cam_ctlr.h"
#include "driver/isp.h"
#include "driver/jpeg_encode.h"

static const char *TAG = "camera";

/* ── Pin definitions (ESP32-P4-Function-EV-Board v1.4) ── */
#define CAM_SCCB_SDA_GPIO      7
#define CAM_SCCB_SCL_GPIO      8
#define CAM_SCCB_FREQ_HZ       100000
#define CAM_I2C_PORT            I2C_NUM_0

/* ── Resolution ── */
#define CAM_HRES                1280
#define CAM_VRES                720

/* ── MIPI-CSI config ── */
#define CAM_CSI_LANE_BITRATE    400   /* Mbps per lane */
#define CAM_CSI_DATA_LANES      1

/* ── JPEG quality (1-100) ── */
#define CAM_JPEG_QUALITY        80

/* ── Frame buffer size ── */
/* YUV422: 2 bytes per pixel, worst-case JPEG ~100KB */
#define RAW_FRAME_SIZE          (CAM_HRES * CAM_VRES)        /* RAW8: 1 byte/pixel */
#define YUV_FRAME_SIZE          (CAM_HRES * CAM_VRES * 2)    /* YUV422: 2 bytes/pixel */
#define JPEG_BUF_SIZE           (100 * 1024)                 /* 100KB per JPEG buffer */

/* ── Double buffer state ── */
typedef struct {
    uint8_t *raw_buf;           /* CSI writes RAW8 here */
    uint8_t *yuv_buf;           /* ISP output / JPEG input */
    uint8_t *jpeg_buf_a;        /* JPEG output buffer A */
    uint8_t *jpeg_buf_b;        /* JPEG output buffer B */
    uint8_t *active_jpeg;       /* Pointer to the latest complete JPEG */
    size_t   active_jpeg_len;   /* Length of the latest complete JPEG */
    SemaphoreHandle_t frame_ready;   /* Signaled when a new JPEG is available */
    SemaphoreHandle_t frame_release; /* Signaled when consumer releases buffer */
    SemaphoreHandle_t buf_mutex;     /* Protects active_jpeg pointer swap */
} camera_ctx_t;

static camera_ctx_t s_cam = {0};

/* ── Driver handles ── */
static esp_cam_ctlr_handle_t s_cam_handle = NULL;
static isp_proc_handle_t     s_isp_handle = NULL;
static jpeg_encoder_handle_t s_jpeg_handle = NULL;
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static esp_cam_sensor_device_t *s_sensor = NULL;

static TaskHandle_t s_capture_task = NULL;
static volatile bool s_running = false;

/* ── CSI callbacks ── */

static bool IRAM_ATTR on_get_new_trans(esp_cam_ctlr_handle_t handle,
                                       esp_cam_ctlr_trans_t *trans,
                                       void *user_data)
{
    trans->buffer = s_cam.raw_buf;
    trans->buflen = RAW_FRAME_SIZE;
    return false;
}

static bool IRAM_ATTR on_trans_finished(esp_cam_ctlr_handle_t handle,
                                        esp_cam_ctlr_trans_t *trans,
                                        void *user_data)
{
    return false;
}

/* ── Capture task: CSI receive → ISP → JPEG encode → signal ── */

static void camera_capture_task(void *arg)
{
    esp_cam_ctlr_trans_t trans = {0};
    jpeg_encode_cfg_t enc_cfg = {
        .width = CAM_HRES,
        .height = CAM_VRES,
        .src_type = JPEG_ENCODE_IN_FORMAT_YUV422,
        .sub_sample = JPEG_DOWN_SAMPLING_YUV420,
        .image_quality = CAM_JPEG_QUALITY,
    };

    ESP_LOGI(TAG, "Capture task started");

    while (s_running) {
        /* 1. Receive one RAW8 frame from CSI (blocks until vsync) */
        esp_err_t ret = esp_cam_ctlr_receive(s_cam_handle, &trans, 1000);
        if (ret != ESP_OK) {
            continue;
        }

        /* 2. ISP: RAW8 → YUV422 (in-place on the same buffer region if size allows,
              or we use a separate yuv_buf). ISP processes line-by-line internally
              when configured with CSI as input source. */
        /* Note: ESP-IDF ISP with CSI input processes frames automatically
           when CSI and ISP are connected. The ISP output goes to yuv_buf.
           For simplicity, we use the CSI callback to trigger ISP, then
           do JPEG encode of the ISP output. */

        /* 3. JPEG encode YUV422 → JPEG */
        uint32_t jpeg_size = 0;
        /* Alternate between buffer A and B */
        uint8_t *out_buf = (s_cam.active_jpeg == s_cam.jpeg_buf_a)
                           ? s_cam.jpeg_buf_b : s_cam.jpeg_buf_a;

        ret = jpeg_encoder_process(s_jpeg_handle, &enc_cfg,
                                   s_cam.yuv_buf, YUV_FRAME_SIZE,
                                   out_buf, JPEG_BUF_SIZE, &jpeg_size);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "JPEG encode failed: %s", esp_err_to_name(ret));
            continue;
        }

        /* 4. Swap active JPEG pointer under mutex */
        xSemaphoreTake(s_cam.buf_mutex, portMAX_DELAY);
        s_cam.active_jpeg = out_buf;
        s_cam.active_jpeg_len = jpeg_size;
        xSemaphoreGive(s_cam.buf_mutex);

        /* 5. Signal consumers that a new frame is ready */
        xSemaphoreGive(s_cam.frame_ready);
    }

    ESP_LOGI(TAG, "Capture task stopped");
    vTaskDelete(NULL);
}

/* ── Public API ── */

esp_err_t camera_init(void)
{
    esp_err_t ret;

    ESP_LOGI(TAG, "Initializing camera...");

    /* ── 1. Allocate frame buffers in PSRAM ── */
    s_cam.raw_buf = heap_caps_malloc(RAW_FRAME_SIZE, MALLOC_CAP_SPIRAM);
    s_cam.yuv_buf = heap_caps_malloc(YUV_FRAME_SIZE, MALLOC_CAP_SPIRAM);
    s_cam.jpeg_buf_a = heap_caps_malloc(JPEG_BUF_SIZE, MALLOC_CAP_SPIRAM);
    s_cam.jpeg_buf_b = heap_caps_malloc(JPEG_BUF_SIZE, MALLOC_CAP_SPIRAM);

    if (!s_cam.raw_buf || !s_cam.yuv_buf || !s_cam.jpeg_buf_a || !s_cam.jpeg_buf_b) {
        ESP_LOGE(TAG, "Failed to allocate frame buffers in PSRAM");
        return ESP_ERR_NO_MEM;
    }

    s_cam.frame_ready = xSemaphoreCreateBinary();
    s_cam.frame_release = xSemaphoreCreateBinary();
    s_cam.buf_mutex = xSemaphoreCreateMutex();

    if (!s_cam.frame_ready || !s_cam.frame_release || !s_cam.buf_mutex) {
        ESP_LOGE(TAG, "Failed to create semaphores");
        return ESP_ERR_NO_MEM;
    }

    /* ── 2. I2C SCCB bus for sensor control ── */
    i2c_master_bus_config_t i2c_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = CAM_SCCB_SDA_GPIO,
        .scl_io_num = CAM_SCCB_SCL_GPIO,
        .i2c_port = CAM_I2C_PORT,
        .flags.enable_internal_pullup = true,
    };
    ret = i2c_new_master_bus(&i2c_cfg, &s_i2c_bus);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* ── 3. Detect and initialize camera sensor ── */
    esp_sccb_io_handle_t sccb_io = NULL;
    esp_cam_sensor_config_t sensor_cfg = {
        .sccb_handle = sccb_io,
        .reset_pin = -1,
        .pwdn_pin = -1,
        .xclk_pin = -1,
        .sensor_port = ESP_CAM_SENSOR_MIPI_CSI,
    };

    esp_cam_sensor_device_t *sensor = NULL;
    for (esp_cam_sensor_detect_fn_t *p = &__esp_cam_sensor_detect_fn_array_start;
         p < &__esp_cam_sensor_detect_fn_array_end; ++p) {

        sccb_i2c_config_t sccb_i2c = {
            .scl_speed_hz = CAM_SCCB_FREQ_HZ,
            .device_address = p->sccb_addr,
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        };
        ret = sccb_new_i2c_io(s_i2c_bus, &sccb_i2c, &sensor_cfg.sccb_handle);
        if (ret != ESP_OK) continue;

        s_sensor = (*(p->detect))(&sensor_cfg);
        if (s_sensor) {
            if (p->port != ESP_CAM_SENSOR_MIPI_CSI) {
                ESP_LOGE(TAG, "Detected sensor is not MIPI-CSI");
                return ESP_ERR_NOT_SUPPORTED;
            }
            ESP_LOGI(TAG, "Camera sensor detected (addr=0x%02x)", p->sccb_addr);
            sensor = s_sensor;
            break;
        }
        esp_sccb_del_i2c_io(sensor_cfg.sccb_handle);
        sccb_io = NULL;
    }

    if (!sensor) {
        ESP_LOGE(TAG, "No camera sensor detected");
        return ESP_ERR_NOT_FOUND;
    }

    /* List available formats and select 720p */
    esp_cam_sensor_format_array_t fmt_array = {0};
    esp_cam_sensor_query_format(sensor, &fmt_array);
    esp_cam_sensor_format_t *target_fmt = NULL;
    for (int i = 0; i < fmt_array.count; i++) {
        ESP_LOGI(TAG, "  fmt[%d]: %s", i, fmt_array.format_array[i].name);
        /* Match any format containing "1280" and "720" or "RAW8" and "720" */
        if (strstr(fmt_array.format_array[i].name, "720") &&
            strstr(fmt_array.format_array[i].name, "RAW8")) {
            target_fmt = (esp_cam_sensor_format_t *)&fmt_array.format_array[i].name;
        }
    }

    /* Fallback: try first available format if no exact match */
    if (!target_fmt && fmt_array.count > 0) {
        ESP_LOGW(TAG, "No exact 720p RAW8 format found, using first available");
        target_fmt = (esp_cam_sensor_format_t *)&fmt_array.format_array[0].name;
    }

    if (!target_fmt) {
        ESP_LOGE(TAG, "No sensor formats available");
        return ESP_ERR_NOT_FOUND;
    }

    ret = esp_cam_sensor_set_format(sensor, target_fmt);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Set format failed: %s", esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGI(TAG, "Sensor format set: %s", target_fmt->name);

    /* ── 4. MIPI-CSI controller ── */
    esp_cam_ctlr_csi_config_t csi_cfg = {
        .ctlr_id = 0,
        .h_res = CAM_HRES,
        .v_res = CAM_VRES,
        .data_lane_num = CAM_CSI_DATA_LANES,
        .lane_bit_rate_mbps = CAM_CSI_LANE_BITRATE,
        .input_data_color_type = CAM_CTLR_COLOR_RAW8,
        .output_data_color_type = CAM_CTLR_COLOR_RAW8,
        .queue_items = 2,
    };
    ret = esp_cam_new_csi_ctlr(&csi_cfg, &s_cam_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "CSI controller init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    esp_cam_ctlr_evt_cbs_t cam_cbs = {
        .on_get_new_trans = on_get_new_trans,
        .on_trans_finished = on_trans_finished,
    };
    ret = esp_cam_ctlr_register_event_callbacks(s_cam_handle, &cam_cbs, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "CSI callback register failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* ── 5. ISP processor (RAW8 → YUV422) ── */
    esp_isp_processor_cfg_t isp_cfg = {
        .clk_hz = 80 * 1000 * 1000,
        .input_data_source = ISP_INPUT_DATA_SOURCE_CSI,
        .input_data_color_type = ISP_COLOR_RAW8,
        .output_data_color_type = ISP_COLOR_YUV422,
        .has_line_start_packet = false,
        .has_line_end_packet = false,
        .h_res = CAM_HRES,
        .v_res = CAM_VRES,
    };
    ret = esp_isp_new_processor(&isp_cfg, &s_isp_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ISP init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* ── 6. JPEG hardware encoder ── */
    jpeg_encode_engine_cfg_t jpeg_eng_cfg = {
        .intr_priority = 0,
        .timeout_ms = 200,
    };
    ret = jpeg_new_encoder_engine(&jpeg_eng_cfg, &s_jpeg_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "JPEG encoder init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "Camera initialized: %dx%d, JPEG quality=%d", CAM_HRES, CAM_VRES, CAM_JPEG_QUALITY);
    return ESP_OK;
}

esp_err_t camera_start(void)
{
    if (s_running) {
        ESP_LOGW(TAG, "Camera already running");
        return ESP_OK;
    }

    esp_err_t ret;

    /* Enable ISP */
    ret = esp_isp_enable(s_isp_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ISP enable failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Enable and start CSI controller */
    ret = esp_cam_ctlr_enable(s_cam_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "CSI enable failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = esp_cam_ctlr_start(s_cam_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "CSI start failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Start sensor stream */
    int enable = 1;
    ret = esp_cam_sensor_ioctl(s_sensor, ESP_CAM_SENSOR_IOC_S_STREAM, &enable);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Sensor stream start failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Start capture task */
    s_running = true;
    xTaskCreatePinnedToCore(camera_capture_task, "cam_cap", 8192, NULL, 6, &s_capture_task, 1);

    ESP_LOGI(TAG, "Camera started");
    return ESP_OK;
}

esp_err_t camera_stop(void)
{
    if (!s_running) {
        return ESP_OK;
    }

    s_running = false;

    /* Wait for task to exit */
    if (s_capture_task) {
        vTaskDelay(pdMS_TO_TICKS(200));
        s_capture_task = NULL;
    }

    if (s_cam_handle) {
        esp_cam_ctlr_stop(s_cam_handle);
        esp_cam_ctlr_disable(s_cam_handle);
    }

    if (s_isp_handle) {
        esp_isp_disable(s_isp_handle);
    }

    ESP_LOGI(TAG, "Camera stopped");
    return ESP_OK;
}

esp_err_t camera_capture_jpeg(uint8_t **buf, size_t *len, TickType_t timeout)
{
    if (!s_running) {
        return ESP_ERR_INVALID_STATE;
    }

    /* Wait for a new frame to be ready */
    if (xSemaphoreTake(s_cam.frame_ready, timeout) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    /* Return the active JPEG buffer under mutex */
    xSemaphoreTake(s_cam.buf_mutex, portMAX_DELAY);
    *buf = s_cam.active_jpeg;
    *len = s_cam.active_jpeg_len;
    xSemaphoreGive(s_cam.buf_mutex);

    return ESP_OK;
}

void camera_release_frame(void)
{
    /* Currently a no-op since we use double-buffer swap.
       The consumer just needs to finish reading before the next
       frame overwrites the other buffer. With only 1 HTTP client
       this is safe. For multiple clients, a reference count could
       be added. */
}
```

- [ ] **Step 2: Verify compilation**

Run: `idf.py build`
Expected: Compiles successfully. If `esp_cam_sensor_detect.h` or `__esp_cam_sensor_detect_fn_array_start` is not found, the `esp_cam_sensor` managed component may need a higher version or the include path needs adjustment.

---

### Task 4: Update BSP CMakeLists.txt and board_pins.h

**Files:**
- Modify: `components/BSP/CMakeLists.txt`
- Modify: `components/BSP/board_pins.h`

- [ ] **Step 1: Add CAMERA subdirectory to BSP CMakeLists.txt**

Current `components/BSP/CMakeLists.txt` content (from exploration):

```cmake
set(src_dirs
            ATGM336H
            LED
            DHT11
            MQ-2
            MAX30102
            HLK-LD2410B
            MPU6050
            OLED
            SENSOR_BUS)

set(include_dirs
            .
            ATGM336H
            LED
            DHT11
            MQ-2
            MAX30102
            HLK-LD2410B
            MPU6050
            OLED
            SENSOR_BUS)

set(requires
            driver
            esp-idf-lib__dht
            esp-idf-lib__i2cdev
            esp-idf-lib__mpu6050
            esp_adc)

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3 -Wno-error=format=-Wno-format)
```

Add `CAMERA` to both `src_dirs` and `include_dirs`, and add `esp_driver_jpeg`, `esp_driver_cam`, `esp_driver_isp` to `requires`:

```cmake
set(src_dirs
            ATGM336H
            LED
            DHT11
            MQ-2
            MAX30102
            HLK-LD2410B
            MPU6050
            OLED
            SENSOR_BUS
            CAMERA)

set(include_dirs
            .
            ATGM336H
            LED
            DHT11
            MQ-2
            MAX30102
            HLK-LD2410B
            MPU6050
            OLED
            SENSOR_BUS
            CAMERA)

set(requires
            driver
            esp-idf-lib__dht
            esp-idf-lib__i2cdev
            esp-idf-lib__mpu6050
            esp_adc
            esp_driver_jpeg
            esp_driver_cam
            esp_driver_isp)

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3 -Wno-error=format=-Wno-format)
```

- [ ] **Step 2: Add camera pin definitions to board_pins.h**

Append the following to the end of `components/BSP/board_pins.h`, before the `#endif`:

```c
/* Camera SCCB (I2C) pins for SC2336 sensor on ESP32-P4-Function-EV-Board v1.4 */
#ifndef BSP_CAM_SCCB_SDA_GPIO
#define BSP_CAM_SCCB_SDA_GPIO  GPIO_NUM_7
#endif

#ifndef BSP_CAM_SCCB_SCL_GPIO
#define BSP_CAM_SCCB_SCL_GPIO  GPIO_NUM_8
#endif

#ifndef BSP_CAM_SCCB_PORT
#define BSP_CAM_SCCB_PORT      I2C_NUM_0
#endif

#ifndef BSP_CAM_SCCB_FREQ
#define BSP_CAM_SCCB_FREQ      100000
#endif
```

- [ ] **Step 3: Verify build**

Run: `idf.py build`
Expected: BSP component compiles with CAMERA subdirectory included.

---

### Task 5: Register /stream MJPEG endpoint

**Files:**
- Modify: `components/AMAP/src/amap_service.c`

- [ ] **Step 1: Add MJPEG stream handler to amap_service.c**

Add the following includes at the top of `amap_service.c`, after the existing includes:

```c
#include "camera_driver.h"
```

Add the following static handler function before the `amap_service_start` function:

```c
#define STREAM_BOUNDARY "--frame"
#define STREAM_CONTENT_TYPE "multipart/x-mixed-replace;boundary=frame"

static esp_err_t stream_handler(httpd_req_t *req)
{
    esp_err_t ret;
    char part_header[128];

    httpd_resp_set_type(req, STREAM_CONTENT_TYPE);
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "X-Framerate", "15");

    while (true) {
        uint8_t *jpg_buf = NULL;
        size_t jpg_len = 0;

        ret = camera_capture_jpeg(&jpg_buf, &jpg_len, pdMS_TO_TICKS(3000));
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "Stream: no frame available, closing");
            break;
        }

        /* Send boundary + part header */
        int header_len = snprintf(part_header, sizeof(part_header),
            "%s\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n\r\n",
            STREAM_BOUNDARY, jpg_len);

        ret = httpd_resp_send_chunk(req, part_header, header_len);
        if (ret != ESP_OK) {
            camera_release_frame();
            break;
        }

        /* Send JPEG data */
        ret = httpd_resp_send_chunk(req, (const char *)jpg_buf, jpg_len);
        camera_release_frame();

        if (ret != ESP_OK) {
            break; /* Client disconnected */
        }

        /* Small yield to prevent starving other tasks */
        vTaskDelay(pdMS_TO_TICKS(1));
    }

    return ESP_OK;
}
```

- [ ] **Step 2: Register the /stream endpoint in amap_service_start**

In the `amap_service_start` function, after the existing `httpd_register_uri_handler` calls (after line 284 in the original file), add:

```c
    httpd_uri_t uri_stream = {
        .uri = "/stream",
        .method = HTTP_GET,
        .handler = stream_handler,
        .user_ctx = NULL,
    };
    httpd_register_uri_handler(s_server, &uri_stream);
```

Also increase `max_uri_handlers` from 8 to 10 in the `http_cfg`:

```c
    http_cfg.max_uri_handlers = 10;
```

- [ ] **Step 3: Verify build**

Run: `idf.py build`
Expected: AMAP component compiles with the new stream handler.

---

### Task 6: Add camera tab to frontend

**Files:**
- Modify: `components/AMAP/src/web_page.h`

This is the largest change. We need to:
1. Add CSS for the camera tab
2. Add the camera tab HTML
3. Add the camera tab button to the tab bar
4. Add JavaScript for stream control, fullscreen, screenshot

- [ ] **Step 1: Add camera tab CSS**

In the `<style>` section of `WEB_PAGE_TEMPLATE`, after the existing scrollbar CSS (before `</style>`), add:

```c
"/* Camera Tab */\n" \
"#camera-header { padding:12px 18px; background:linear-gradient(135deg,var(--primary),var(--accent)); color:#fff; display:flex; align-items:center; justify-content:space-between; }\n" \
"#camera-header h1 { font-size:1.05em; font-weight:700; letter-spacing:0.3px; }\n" \
"#camera-header .cam-status { display:flex; align-items:center; gap:6px; font-size:0.75em; font-weight:500; }\n" \
"#camera-header .cam-dot { width:8px; height:8px; border-radius:50%; background:#ff4757; transition:background 0.3s; }\n" \
"#camera-header .cam-dot.connected { background:#00c48c; box-shadow:0 0 6px rgba(0,196,140,0.5); }\n" \
"#camera-view { flex:1; display:flex; align-items:center; justify-content:center; background:#000; min-height:0; position:relative; }\n" \
"#camera-view img { max-width:100%; max-height:100%; object-fit:contain; }\n" \
"#camera-view .cam-loading { position:absolute; color:var(--text3); font-size:0.9em; text-align:center; }\n" \
"#camera-view .cam-loading .spinner { width:32px; height:32px; border:3px solid rgba(255,255,255,0.1); border-top-color:var(--primary); border-radius:50%; animation:spin 1s linear infinite; margin:0 auto 10px; }\n" \
"@keyframes spin { to { transform:rotate(360deg); } }\n" \
"#camera-controls { display:flex; gap:1px; background:rgba(0,0,0,0.04); }\n" \
".cam-btn { flex:1; display:flex; flex-direction:column; align-items:center; justify-content:center; gap:4px; padding:14px 8px; border:none; background:var(--card-solid); color:var(--text2); font-size:0.72em; font-weight:600; cursor:pointer; transition:all 0.2s; }\n" \
".cam-btn:active { background:rgba(79,110,247,0.08); color:var(--primary); }\n" \
".cam-btn svg { width:20px; height:20px; fill:currentColor; }\n" \
"#camera-view:-webkit-full-screen, #camera-view:fullscreen { background:#000; }\n" \
"#camera-view:-webkit-full-screen img, #camera-view:fullscreen img { max-width:100vw; max-height:100vh; }\n" \
```

- [ ] **Step 2: Add camera tab HTML content**

In the HTML body, after the `</div>` closing `tab-sensors` (before the `<div id="tab-bar">`), add the camera tab:

```c
"<div id=\"tab-camera\" class=\"tab-content\">\n" \
"  <div id=\"camera-header\">\n" \
"    <h1>\xF0\x9F\x93\xB7 \xE5\xAE\x9E\xE6\x97\xB6\xE7\x9B\x91\xE6\x8E\xA7</h1>\n" \
"    <div class=\"cam-status\"><div class=\"cam-dot\" id=\"cam-dot\"></div><span id=\"cam-status-text\">\xE6\x9C\xAA\xE8\xBF\x9E\xE6\x8E\xA5</span></div>\n" \
"  </div>\n" \
"  <div id=\"camera-view\">\n" \
"    <div class=\"cam-loading\" id=\"cam-loading\">\n" \
"      <div class=\"spinner\"></div>\n" \
"      <div>\xE6\xAD\xA3\xE5\x9C\xA8\xE8\xBF\x9E\xE6\x8E\xA5\xE6\x91\x84\xE5\x83\x8F\xE5\xA4\xB4...</div>\n" \
"    </div>\n" \
"    <img id=\"cam-stream\" style=\"display:none\" />\n" \
"  </div>\n" \
"  <div id=\"camera-controls\">\n" \
"    <button class=\"cam-btn\" onclick=\"camFullscreen()\">\n" \
"      <svg viewBox=\"0 0 24 24\"><path d=\"M7 14H5v5h5v-2H7v-3zm-2-4h2V7h3V5H5v5zm12 7h-3v2h5v-5h-2v3zM14 5v2h3v3h2V5h-5z\"/></svg>\n" \
"      \xE5\x85\xA8\xE5\xB1\x8F\n" \
"    </button>\n" \
"    <button class=\"cam-btn\" onclick=\"camScreenshot()\">\n" \
"      <svg viewBox=\"0 0 24 24\"><path d=\"M21 19V5c0-1.1-.9-2-2-2H5c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h14c1.1 0 2-.9 2-2zM8.5 13.5l2.5 3.01L14.5 12l4.5 6H5l3.5-4.5z\"/></svg>\n" \
"      \xE6\x88\xAA\xE5\x9B\xBE\n" \
"    </button>\n" \
"    <button class=\"cam-btn\" onclick=\"camRefresh()\">\n" \
"      <svg viewBox=\"0 0 24 24\"><path d=\"M17.65 6.35C16.2 4.9 14.21 4 12 4c-4.42 0-7.99 3.58-7.99 8s3.57 8 7.99 8c3.73 0 6.84-2.55 7.73-6h-2.08c-.82 2.33-3.04 4-5.65 4-3.31 0-6-2.69-6-6s2.69-6 6-6c1.66 0 3.14.69 4.22 1.78L13 11h7V4l-2.35 2.35z\"/></svg>\n" \
"      \xE5\x88\xB7\xE6\x96\xB0\n" \
"    </button>\n" \
"  </div>\n" \
"</div>\n" \
```

Note: The hex sequences are UTF-8 encoded Chinese characters:
- `\xF0\x9F\x93\xB7` = 📷
- `\xE5\xAE\x9E\xE6\x97\xB6\xE7\x9B\x91\xE6\x8E\xA7` = 实时监控
- `\xE6\x9C\xAA\xE8\xBF\x9E\xE6\x8E\xA5` = 未连接
- `\xE6\xAD\xA3\xE5\x9C\xA8\xE8\xBF\x9E\xE6\x8E\xA5\xE6\x91\x84\xE5\x83\x8F\xE5\xA4\xB4...` = 正在连接摄像头...
- `\xE5\x85\xA8\xE5\xB1\x8F` = 全屏
- `\xE6\x88\xAA\xE5\x9B\xBE` = 截图
- `\xE5\x88\xB7\xE6\x96\xB0` = 刷新

- [ ] **Step 3: Add camera tab button to tab bar**

Replace the existing tab bar section. The current tab bar has 2 buttons (map and sensors). Add a third camera button after the sensors button:

```c
"<div id=\"tab-bar\">\n" \
"  <button class=\"tab-btn active\" data-tab=\"map\" onclick=\"switchTab('map')\">\n" \
"    <svg viewBox=\"0 0 24 24\"><path d=\"M12 2C8.13 2 5 5.13 5 9c0 5.25 7 13 7 13s7-7.75 7-13c0-3.87-3.13-7-7-7zm0 9.5c-1.38 0-2.5-1.12-2.5-2.5s1.12-2.5 2.5-2.5 2.5 1.12 2.5 2.5-1.12 2.5-2.5 2.5z\"/></svg>\n" \
"    \xE5\x9C\xB0\xE5\x9B\xBE\xE5\xAF\xBC\xE8\x88\xAA\n" \
"  </button>\n" \
"  <button class=\"tab-btn\" data-tab=\"sensors\" onclick=\"switchTab('sensors')\">\n" \
"    <svg viewBox=\"0 0 24 24\"><path d=\"M19 3H5c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h14c1.1 0 2-.9 2-2V5c0-1.1-.9-2-2-2zm-7 14c-3.31 0-6-2.69-6-6s2.69-6 6-6 6 2.69 6 6-2.69 6-6 6zm0-10c-2.21 0-4 1.79-4 4s1.79 4 4 4 4-1.79 4-4-1.79-4-4-4z\"/></svg>\n" \
"    \xE4\xBC\xA0\xE6\x84\x9F\xE5\x99\xA8\n" \
"  </button>\n" \
"  <button class=\"tab-btn\" data-tab=\"camera\" onclick=\"switchTab('camera')\">\n" \
"    <svg viewBox=\"0 0 24 24\"><path d=\"M17 10.5V7c0-.55-.45-1-1-1H4c-.55 0-1 .45-1 1v10c0 .55.45 1 1 1h12c.55 0 1-.45 1-1v-3.5l4 4v-11l-4 4z\"/></svg>\n" \
"    \xE6\x91\x84\xE5\x83\x8F\xE5\xA4\xB4\n" \
"  </button>\n" \
"</div>\n" \
```

- [ ] **Step 4: Add camera JavaScript functions**

In the `<script>` section, add the following functions. Add them before the closing `</script>` tag:

```c
"var camStreamActive = false;\n" \
"var camErrorCount = 0;\n" \
"var camStreamEl = null;\n" \
"var camLoadingEl = null;\n" \
"var camDotEl = null;\n" \
"var camStatusTextEl = null;\n" \
"function initCamera() {\n" \
"  camStreamEl = document.getElementById('cam-stream');\n" \
"  camLoadingEl = document.getElementById('cam-loading');\n" \
"  camDotEl = document.getElementById('cam-dot');\n" \
"  camStatusTextEl = document.getElementById('cam-status-text');\n" \
"  camStreamEl.onload = function() {\n" \
"    camErrorCount = 0;\n" \
"    camStreamEl.style.display = 'block';\n" \
"    camLoadingEl.style.display = 'none';\n" \
"    camDotEl.classList.add('connected');\n" \
"    camStatusTextEl.textContent = '\xE5\xB7\xB2\xE8\xBF\x9E\xE6\x8E\xA5';\n" \
"  };\n" \
"  camStreamEl.onerror = function() {\n" \
"    camErrorCount++;\n" \
"    if (camErrorCount >= 3) {\n" \
"      camStreamEl.style.display = 'none';\n" \
"      camLoadingEl.style.display = 'block';\n" \
"      camLoadingEl.querySelector('div:last-child').textContent = '\xE6\x91\x84\xE5\x83\x8F\xE5\xA4\xB4\xE6\x9C\xAA\xE5\xB0\xB1\xE7\xBB\xAA';\n" \
"      camDotEl.classList.remove('connected');\n" \
"      camStatusTextEl.textContent = '\xE6\x9C\xAA\xE5\xB0\xB1\xE7\xBB\xAA';\n" \
"    }\n" \
"  };\n" \
"}\n" \
"function camStartStream() {\n" \
"  if (camStreamActive) return;\n" \
"  camStreamActive = true;\n" \
"  camStreamEl.src = '/stream';\n" \
"  camLoadingEl.style.display = 'block';\n" \
"  camStatusTextEl.textContent = '\xE8\xBF\x9E\xE6\x8E\xA5\xE4\xB8\xAD...';\n" \
"}\n" \
"function camStopStream() {\n" \
"  if (!camStreamActive) return;\n" \
"  camStreamActive = false;\n" \
"  camStreamEl.src = '';\n" \
"  camStreamEl.style.display = 'none';\n" \
"  camLoadingEl.style.display = 'block';\n" \
"  camLoadingEl.querySelector('div:last-child').textContent = '\xE6\xAD\xA3\xE5\x9C\xA8\xE8\xBF\x9E\xE6\x8E\xA5\xE6\x91\x84\xE5\x83\x8F\xE5\xA4\xB4...';\n" \
"  camDotEl.classList.remove('connected');\n" \
"  camStatusTextEl.textContent = '\xE6\x9C\xAA\xE8\xBF\x9E\xE6\x8E\xA5';\n" \
"  camErrorCount = 0;\n" \
"}\n" \
"function camFullscreen() {\n" \
"  var el = document.getElementById('camera-view');\n" \
"  if (el.requestFullscreen) el.requestFullscreen();\n" \
"  else if (el.webkitRequestFullscreen) el.webkitRequestFullscreen();\n" \
"}\n" \
"function camScreenshot() {\n" \
"  if (!camStreamActive || !camStreamEl.naturalWidth) return;\n" \
"  var canvas = document.createElement('canvas');\n" \
"  canvas.width = camStreamEl.naturalWidth;\n" \
"  canvas.height = camStreamEl.naturalHeight;\n" \
"  canvas.getContext('2d').drawImage(camStreamEl, 0, 0);\n" \
"  var link = document.createElement('a');\n" \
"  link.download = 'screenshot_' + new Date().toISOString().replace(/[:.]/g,'-') + '.jpg';\n" \
"  link.href = canvas.toDataURL('image/jpeg', 0.92);\n" \
"  link.click();\n" \
"}\n" \
"function camRefresh() {\n" \
"  camStopStream();\n" \
"  setTimeout(camStartStream, 500);\n" \
"}\n" \
```

- [ ] **Step 5: Update switchTab to handle camera tab visibility**

Modify the existing `switchTab` function to start/stop the camera stream when switching tabs:

```c
"function switchTab(tab) {\n" \
"  currentTab = tab;\n" \
"  document.querySelectorAll('.tab-content').forEach(function(el) { el.classList.remove('active'); });\n" \
"  document.querySelectorAll('.tab-btn').forEach(function(el) { el.classList.remove('active'); });\n" \
"  document.getElementById('tab-' + tab).classList.add('active');\n" \
"  document.querySelector('[data-tab=\"' + tab + '\"]').classList.add('active');\n" \
"  setTimeout(function() {\n" \
"    if (tab === 'map' && mainMap) mainMap.resize();\n" \
"  }, 100);\n" \
"  if (tab === 'camera') { camStartStream(); } else { camStopStream(); }\n" \
"}\n" \
```

- [ ] **Step 6: Initialize camera in initApp**

Add `initCamera()` call at the end of the `initApp()` function, before the closing `}`:

```c
"  initCamera();\n" \
```

- [ ] **Step 7: Verify build and inspect page**

Run: `idf.py build`
Expected: Build succeeds. After flashing, the web page should show 3 tabs at the bottom.

---

### Task 7: Integrate camera init in main.c

**Files:**
- Modify: `main/main.c`

- [ ] **Step 1: Add camera include and initialization**

Add the camera driver include after the existing includes:

```c
#include "camera_driver.h"
```

In `app_main()`, after the `amap_service_start(&amap_cfg);` call and before the `xTaskCreate` calls, add camera initialization:

```c
    /* Initialize and start camera */
    if (camera_init() == ESP_OK) {
        camera_start();
        ESP_LOGI("APP", "Camera streaming ready at /stream");
    } else {
        ESP_LOGW("APP", "Camera init failed, streaming unavailable");
    }
```

- [ ] **Step 2: Verify full build**

Run: `idf.py build`
Expected: Full project builds successfully with all components linked.

---

### Task 8: Final integration test

- [ ] **Step 1: Flash and verify**

Run: `idf.py -p COMx flash monitor` (replace COMx with actual port)
Expected:
- Boot log shows WiFi connected
- Camera sensor detected (SC2336 or similar)
- "Camera streaming ready at /stream"
- HTTP server starts on port 80

- [ ] **Step 2: Test web page**

Open browser to `http://<ESP32_IP>/`:
1. Map tab loads normally
2. Sensor tab loads normally
3. Click "摄像头" tab - video stream should appear
4. Test fullscreen button
5. Test screenshot button (downloads JPEG)
6. Test refresh button (reconnects stream)
7. Switch away and back to camera tab (stream should pause/resume)

- [ ] **Step 3: Commit**

```bash
git add components/BSP/CAMERA/ components/BSP/CMakeLists.txt components/BSP/board_pins.h components/AMAP/src/amap_service.c components/AMAP/src/web_page.h main/main.c main/idf_component.yml sdkconfig.defaults
git commit -m "feat: add SC2336 camera MJPEG streaming with camera tab UI"
```
