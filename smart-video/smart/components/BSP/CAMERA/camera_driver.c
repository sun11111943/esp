#include "camera_driver.h"

#include <string.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/i2c_master.h"
#include "driver/isp.h"
#include "driver/jpeg_encode.h"
#include "esp_cam_ctlr_csi.h"
#include "esp_cam_ctlr.h"
#include "esp_sccb_intf.h"
#include "esp_sccb_i2c.h"
#include "esp_cam_sensor_detect.h"
#include "esp_cam_sensor.h"
#include "board_pins.h"

static const char *TAG = "camera";

/* ---------------------------------------------------------------------------
 * Pin definitions (active-low for SC2336 on ESP32-P4-Function-EV-Board)
 * Override via board_pins.h or Kconfig if your board differs.
 * ---------------------------------------------------------------------------*/
#ifndef CAM_SCCB_SDA_GPIO
#define CAM_SCCB_SDA_GPIO       7
#endif

#ifndef CAM_SCCB_SCL_GPIO
#define CAM_SCCB_SCL_GPIO       8
#endif

#ifndef CAM_RESET_GPIO
#define CAM_RESET_GPIO          -1      /* not connected */
#endif

#ifndef CAM_PWDN_GPIO
#define CAM_PWDN_GPIO           -1      /* not connected */
#endif

/* ---------------------------------------------------------------------------
 * Resolution / format constants
 * ---------------------------------------------------------------------------*/
#define CAM_HRES                1280
#define CAM_VRES                720
#define CAM_LANE_BITRATE_MBPS   400
#define CAM_DATA_LANE_NUM       1
#define CAM_SCCB_FREQ_HZ        (100 * 1000)

/* YUV422 = 2 bytes per pixel */
#define FRAME_BUF_SIZE          (CAM_HRES * CAM_VRES * 2)

/* Worst-case JPEG output buffer (200 KB for 720p Q80, high-detail scenes can exceed 100KB) */
#define JPEG_BUF_SIZE           (200 * 1024)

/* JPEG encode quality (1-100) */
#define JPEG_QUALITY            80

/* Capture task parameters */
#define CAPTURE_TASK_STACK      (8 * 1024)
#define CAPTURE_TASK_PRIO       6
#define CAPTURE_TASK_CORE       1

/* Timeout for esp_cam_ctlr_receive (milliseconds) */
#define CSI_RECEIVE_TIMEOUT_MS  2000

/* ---------------------------------------------------------------------------
 * Static state
 * ---------------------------------------------------------------------------*/
static esp_cam_sensor_device_t      *s_sensor      = NULL;
static i2c_master_bus_handle_t       s_i2c_bus     = NULL;
static esp_sccb_io_handle_t          s_sccb_io     = NULL;

static esp_cam_ctlr_handle_t         s_cam_handle  = NULL;
static isp_proc_handle_t             s_isp_proc    = NULL;
static jpeg_encoder_handle_t         s_jpeg_handle = NULL;

/* Frame buffers */
static uint8_t                      *s_yuv_buf     = NULL;   /* ISP output (YUV422) */
static uint8_t                      *s_jpeg_buf[2] = {NULL, NULL};
static volatile int                  s_active_idx  = 0;      /* index of newest JPEG */
static uint32_t                      s_jpeg_len[2] = {0, 0}; /* actual JPEG size */

/* Synchronization */
static SemaphoreHandle_t             s_frame_ready = NULL;
static SemaphoreHandle_t             s_buf_mutex   = NULL;

/* Double-buffer protection: track which buffer is held by consumer */
static volatile bool                 s_buf_held[2] = {false, false};
static volatile int                  s_given_idx   = -1;  /* index given to consumer */

/* Capture task handle */
static TaskHandle_t                  s_capture_task = NULL;

/* CSI transaction (re-used in callbacks) */
static esp_cam_ctlr_trans_t          s_trans;

/* ---------------------------------------------------------------------------
 * CSI callbacks -- called from ISR context
 * ---------------------------------------------------------------------------*/
static bool IRAM_ATTR s_on_get_new_trans(esp_cam_ctlr_handle_t handle,
                                          esp_cam_ctlr_trans_t *trans,
                                          void *user_data)
{
    /* Provide the YUV frame buffer to the CSI controller.
     * ISP processes RAW8 -> YUV422 and writes directly into this buffer. */
    trans->buffer  = s_yuv_buf;
    trans->buflen  = FRAME_BUF_SIZE;
    return false;
}

static bool IRAM_ATTR s_on_trans_finished(esp_cam_ctlr_handle_t handle,
                                           esp_cam_ctlr_trans_t *trans,
                                           void *user_data)
{
    /* Nothing to do here -- the capture task calls esp_cam_ctlr_receive()
     * which blocks until this callback fires. */
    return false;
}

/* ---------------------------------------------------------------------------
 * Sensor auto-detect and init
 * ---------------------------------------------------------------------------*/
static esp_err_t s_sensor_init(i2c_master_bus_handle_t i2c_bus)
{
    esp_err_t ret;

    /* Use the external I2C bus handle (shared with other sensors) */
    s_i2c_bus = i2c_bus;

    /* Auto-detect sensor via linker array */
    esp_cam_sensor_config_t cam_cfg = {
        .reset_pin   = CAM_RESET_GPIO,
        .pwdn_pin    = CAM_PWDN_GPIO,
        .xclk_pin    = -1,
    };

    for (esp_cam_sensor_detect_fn_t *p = &__esp_cam_sensor_detect_fn_array_start;
         p < &__esp_cam_sensor_detect_fn_array_end; ++p) {

        sccb_i2c_config_t i2c_cfg = {
            .scl_speed_hz    = CAM_SCCB_FREQ_HZ,
            .device_address  = p->sccb_addr,
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        };
        ret = sccb_new_i2c_io(s_i2c_bus, &i2c_cfg, &cam_cfg.sccb_handle);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "sccb_new_i2c_io failed for addr 0x%02x: %s",
                     p->sccb_addr, esp_err_to_name(ret));
            continue;
        }

        cam_cfg.sensor_port = p->port;
        s_sensor = (*(p->detect))(&cam_cfg);
        if (s_sensor) {
            ESP_LOGI(TAG, "Sensor detected at 0x%02x, port %d", p->sccb_addr, p->port);
            s_sccb_io = cam_cfg.sccb_handle;
            break;
        }
        esp_sccb_del_i2c_io(cam_cfg.sccb_handle);
    }

    if (!s_sensor) {
        ESP_LOGE(TAG, "No camera sensor detected");
        return ESP_ERR_NOT_FOUND;
    }

    /* Query supported formats and pick one with "720" and "RAW8" */
    esp_cam_sensor_format_array_t fmt_array = {0};
    ret = esp_cam_sensor_query_format(s_sensor, &fmt_array);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Query format failed: %s", esp_err_to_name(ret));
        return ret;
    }

    const esp_cam_sensor_format_t *selected = NULL;
    const esp_cam_sensor_format_t *fallback = NULL;
    for (int i = 0; i < fmt_array.count; i++) {
        ESP_LOGI(TAG, "  fmt[%d]: %s", i, fmt_array.format_array[i].name);
        if (!fallback) {
            fallback = &fmt_array.format_array[i];
        }
        if (strstr(fmt_array.format_array[i].name, "720") &&
            strstr(fmt_array.format_array[i].name, "RAW8")) {
            selected = &fmt_array.format_array[i];
            break;
        }
    }
    if (!selected) {
        selected = fallback;
    }
    if (!selected) {
        ESP_LOGE(TAG, "No supported format found");
        return ESP_ERR_NOT_FOUND;
    }

    ESP_LOGI(TAG, "Selected format: %s", selected->name);
    ret = esp_cam_sensor_set_format(s_sensor, selected);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Set format failed: %s", esp_err_to_name(ret));
        return ret;
    }

    return ESP_OK;
}

/* ---------------------------------------------------------------------------
 * CSI controller init
 * ---------------------------------------------------------------------------*/
static esp_err_t s_csi_init(void)
{
    esp_cam_ctlr_csi_config_t csi_cfg = {
        .ctlr_id               = 0,
        .h_res                 = CAM_HRES,
        .v_res                 = CAM_VRES,
        .lane_bit_rate_mbps    = CAM_LANE_BITRATE_MBPS,
        .input_data_color_type = CAM_CTLR_COLOR_RAW8,
        .output_data_color_type= CAM_CTLR_COLOR_YUV422,
        .data_lane_num         = CAM_DATA_LANE_NUM,
        .byte_swap_en          = false,
        .queue_items           = 2,
    };

    esp_err_t ret = esp_cam_new_csi_ctlr(&csi_cfg, &s_cam_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "CSI init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    esp_cam_ctlr_evt_cbs_t cbs = {
        .on_get_new_trans  = s_on_get_new_trans,
        .on_trans_finished = s_on_trans_finished,
    };
    ret = esp_cam_ctlr_register_event_callbacks(s_cam_handle, &cbs, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Register callbacks failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = esp_cam_ctlr_enable(s_cam_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "CSI enable failed: %s", esp_err_to_name(ret));
        return ret;
    }

    return ESP_OK;
}

/* ---------------------------------------------------------------------------
 * ISP init
 * ---------------------------------------------------------------------------*/
static esp_err_t s_isp_init(void)
{
    esp_isp_processor_cfg_t isp_cfg = {
        .clk_hz                = 80 * 1000 * 1000,
        .input_data_source     = ISP_INPUT_DATA_SOURCE_CSI,
        .input_data_color_type = ISP_COLOR_RAW8,
        .output_data_color_type= ISP_COLOR_YUV422,
        .has_line_start_packet = false,
        .has_line_end_packet   = false,
        .h_res                 = CAM_HRES,
        .v_res                 = CAM_VRES,
    };

    esp_err_t ret = esp_isp_new_processor(&isp_cfg, &s_isp_proc);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ISP init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = esp_isp_enable(s_isp_proc);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ISP enable failed: %s", esp_err_to_name(ret));
        return ret;
    }

    return ESP_OK;
}

/* ---------------------------------------------------------------------------
 * JPEG encoder init
 * ---------------------------------------------------------------------------*/
static esp_err_t s_jpeg_init(void)
{
    jpeg_encode_engine_cfg_t eng_cfg = {
        .intr_priority = 0,
        .timeout_ms    = 200,
    };

    esp_err_t ret = jpeg_new_encoder_engine(&eng_cfg, &s_jpeg_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "JPEG encoder init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    return ESP_OK;
}

/* ---------------------------------------------------------------------------
 * Buffer allocation
 * ---------------------------------------------------------------------------*/
static esp_err_t s_alloc_buffers(void)
{
    /* YUV422 frame buffer (~1.8 MB for 720p) -- must be DMA-capable for CSI */
    s_yuv_buf = heap_caps_aligned_alloc(64, FRAME_BUF_SIZE,
                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    if (!s_yuv_buf) {
        ESP_LOGE(TAG, "Failed to allocate YUV frame buffer (%d bytes)", FRAME_BUF_SIZE);
        return ESP_ERR_NO_MEM;
    }
    memset(s_yuv_buf, 0, FRAME_BUF_SIZE);
    ESP_LOGI(TAG, "YUV buffer: %p (%d bytes)", s_yuv_buf, FRAME_BUF_SIZE);

    /* Two JPEG output buffers (100 KB each) in PSRAM */
    for (int i = 0; i < 2; i++) {
        s_jpeg_buf[i] = heap_caps_malloc(JPEG_BUF_SIZE, MALLOC_CAP_SPIRAM);
        if (!s_jpeg_buf[i]) {
            ESP_LOGE(TAG, "Failed to allocate JPEG buffer %d (%d bytes)", i, JPEG_BUF_SIZE);
            return ESP_ERR_NO_MEM;
        }
        memset(s_jpeg_buf[i], 0, JPEG_BUF_SIZE);
        ESP_LOGI(TAG, "JPEG buffer[%d]: %p (%d bytes)", i, s_jpeg_buf[i], JPEG_BUF_SIZE);
    }

    return ESP_OK;
}

/* ---------------------------------------------------------------------------
 * Capture task -- runs continuously on core 1
 *
 *  1. Call esp_cam_ctlr_receive() -- blocks until CSI delivers a YUV422 frame
 *     (ISP converts RAW8 -> YUV422 automatically when connected to CSI)
 *  2. Feed the YUV422 frame to the hardware JPEG encoder
 *  3. Swap the active JPEG buffer index under mutex
 *  4. Signal the frame_ready semaphore
 * ---------------------------------------------------------------------------*/
static void s_capture_task_fn(void *arg)
{
    ESP_LOGI(TAG, "Capture task started on core %d", xPortGetCoreID());

    while (1) {
        /* Block until a frame arrives from CSI + ISP */
        esp_err_t ret = esp_cam_ctlr_receive(s_cam_handle, &s_trans,
                                              CSI_RECEIVE_TIMEOUT_MS);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "CSI receive failed: %s", esp_err_to_name(ret));
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        /* Determine which JPEG buffer to write into (the one NOT being read).
         * If the target buffer is still held by a consumer, skip this frame. */
        int write_idx;
        xSemaphoreTake(s_buf_mutex, portMAX_DELAY);
        write_idx = (s_active_idx == 0) ? 1 : 0;
        if (s_buf_held[write_idx]) {
            xSemaphoreGive(s_buf_mutex);
            continue;  /* consumer still reading, skip frame */
        }
        xSemaphoreGive(s_buf_mutex);

        /* Encode YUV422 -> JPEG */
        jpeg_encode_cfg_t enc_cfg = {
            .width        = CAM_HRES,
            .height       = CAM_VRES,
            .src_type     = JPEG_ENCODE_IN_FORMAT_YUV422,
            .sub_sample   = JPEG_DOWN_SAMPLING_YUV420,
            .image_quality= JPEG_QUALITY,
        };
        uint32_t jpeg_size = 0;
        ret = jpeg_encoder_process(s_jpeg_handle, &enc_cfg,
                                   s_yuv_buf, FRAME_BUF_SIZE,
                                   s_jpeg_buf[write_idx], JPEG_BUF_SIZE,
                                   &jpeg_size);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "JPEG encode failed: %s", esp_err_to_name(ret));
            continue;
        }

        /* Swap active buffer under mutex */
        xSemaphoreTake(s_buf_mutex, portMAX_DELAY);
        s_jpeg_len[write_idx] = jpeg_size;
        s_active_idx = write_idx;
        xSemaphoreGive(s_buf_mutex);

        /* Signal that a new frame is available */
        xSemaphoreGive(s_frame_ready);
    }
}

/* ---------------------------------------------------------------------------
 * Public API
 * ---------------------------------------------------------------------------*/

esp_err_t camera_init(i2c_master_bus_handle_t i2c_bus)
{
    esp_err_t ret;

    if (!i2c_bus) {
        ESP_LOGE(TAG, "I2C bus handle is NULL");
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Initializing camera driver");

    /* Create synchronization primitives */
    s_frame_ready = xSemaphoreCreateBinary();
    s_buf_mutex   = xSemaphoreCreateMutex();
    if (!s_frame_ready || !s_buf_mutex) {
        ESP_LOGE(TAG, "Failed to create semaphores");
        return ESP_ERR_NO_MEM;
    }

    /* Allocate frame buffers */
    ret = s_alloc_buffers();
    if (ret != ESP_OK) {
        return ret;
    }

    /* Initialize JPEG hardware encoder */
    ret = s_jpeg_init();
    if (ret != ESP_OK) {
        return ret;
    }

    /* Initialize ISP (must be before CSI so it's ready when CSI starts) */
    ret = s_isp_init();
    if (ret != ESP_OK) {
        return ret;
    }

    /* Initialize CSI controller */
    ret = s_csi_init();
    if (ret != ESP_OK) {
        return ret;
    }

    /* Initialize camera sensor (auto-detect + format set) */
    ret = s_sensor_init(i2c_bus);
    if (ret != ESP_OK) {
        return ret;
    }

    ESP_LOGI(TAG, "Camera driver initialized successfully");
    return ESP_OK;
}

esp_err_t camera_start(void)
{
    esp_err_t ret;

    ESP_LOGI(TAG, "Starting camera stream");

    /* Start sensor output */
    int enable_flag = 1;
    ret = esp_cam_sensor_ioctl(s_sensor, ESP_CAM_SENSOR_IOC_S_STREAM, &enable_flag);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Sensor stream start failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Start CSI controller */
    ret = esp_cam_ctlr_start(s_cam_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "CSI start failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Prepare the initial transaction buffer */
    s_trans.buffer  = s_yuv_buf;
    s_trans.buflen  = FRAME_BUF_SIZE;

    /* Start capture task */
    BaseType_t xret = xTaskCreatePinnedToCore(
        s_capture_task_fn,
        "cam_capture",
        CAPTURE_TASK_STACK,
        NULL,
        CAPTURE_TASK_PRIO,
        &s_capture_task,
        CAPTURE_TASK_CORE
    );
    if (xret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create capture task");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Camera stream started");
    return ESP_OK;
}

esp_err_t camera_stop(void)
{
    ESP_LOGI(TAG, "Stopping camera stream");

    /* Stop capture task */
    if (s_capture_task) {
        vTaskDelete(s_capture_task);
        s_capture_task = NULL;
    }

    /* Stop CSI */
    if (s_cam_handle) {
        esp_cam_ctlr_stop(s_cam_handle);
        esp_cam_ctlr_disable(s_cam_handle);
    }

    /* Stop ISP */
    if (s_isp_proc) {
        esp_isp_disable(s_isp_proc);
    }

    /* Stop sensor stream */
    if (s_sensor) {
        int disable_flag = 0;
        esp_cam_sensor_ioctl(s_sensor, ESP_CAM_SENSOR_IOC_S_STREAM, &disable_flag);
    }

    /* Release JPEG encoder */
    if (s_jpeg_handle) {
        jpeg_del_encoder_engine(s_jpeg_handle);
        s_jpeg_handle = NULL;
    }

    /* Free buffers */
    if (s_yuv_buf) {
        heap_caps_free(s_yuv_buf);
        s_yuv_buf = NULL;
    }
    for (int i = 0; i < 2; i++) {
        if (s_jpeg_buf[i]) {
            heap_caps_free(s_jpeg_buf[i]);
            s_jpeg_buf[i] = NULL;
        }
    }

    /* Delete semaphores */
    if (s_frame_ready) {
        vSemaphoreDelete(s_frame_ready);
        s_frame_ready = NULL;
    }
    if (s_buf_mutex) {
        vSemaphoreDelete(s_buf_mutex);
        s_buf_mutex = NULL;
    }

    ESP_LOGI(TAG, "Camera stream stopped");
    return ESP_OK;
}

esp_err_t camera_capture_jpeg(uint8_t **buf, size_t *len, TickType_t timeout)
{
    if (!buf || !len) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Wait for a new frame */
    if (xSemaphoreTake(s_frame_ready, timeout) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    /* Return pointer to the active JPEG buffer under mutex.
     * Mark the buffer as held so the capture task won't overwrite it. */
    xSemaphoreTake(s_buf_mutex, portMAX_DELAY);
    int idx = s_active_idx;
    s_buf_held[idx] = true;
    s_given_idx = idx;
    *buf = s_jpeg_buf[idx];
    *len = s_jpeg_len[idx];
    xSemaphoreGive(s_buf_mutex);

    return ESP_OK;
}

void camera_release_frame(void)
{
    /* Release the buffer that was given by camera_capture_jpeg,
     * allowing the capture task to reuse it. */
    if (s_given_idx >= 0 && s_given_idx < 2) {
        s_buf_held[s_given_idx] = false;
        s_given_idx = -1;
    }
}
