#include "voice_sr.h"
#include "audio_codec_init.h"
#include "cloud_asr.h"
#include "recorder.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_wn_iface.h"
#include "esp_vad.h"
#include "model_path.h"
#include <string.h>
#include <math.h>

static const char *TAG = "VOICE_SR";
static void create_asr_stop_task(void);

/* ── 状态机 ── */
typedef enum {
    STATE_IDLE,         // 空闲，等待唤醒词
    STATE_ACTIVE,       // 已唤醒，等待用户说话
    STATE_RECORDING,    // 录音中（VAD 自动停止）
    STATE_PROCESSING,   // 云端 ASR 处理中
} voice_state_t;

/* ── 配置 ── */
#define FEED_TASK_STACK     4096
#define FETCH_TASK_STACK    4096
#define FEED_TASK_PRIO      6
#define FETCH_TASK_PRIO     5
#define ACTIVE_TIMEOUT_MS   15000
#define SILENCE_THRESHOLD   500
#define SILENCE_FRAMES      100     // ~3.2s @ 32ms/frame
#define MAX_RECORD_SECONDS  30
#define MAX_RECORD_FRAMES   ((MAX_RECORD_SECONDS * 1000) / 32)

/* ── 静态变量 ── */
static SemaphoreHandle_t s_mutex = NULL;
static bool s_initialized = false;
static voice_state_t s_state = STATE_IDLE;

static voice_result_cb_t s_result_cb = NULL;
static voice_state_cb_t s_state_cb = NULL;

/* ESP-SR AFE */
static const esp_afe_sr_iface_t *s_afe_handle = NULL;
static esp_afe_sr_data_t *s_afe_data = NULL;
static TaskHandle_t s_feed_task = NULL;
static TaskHandle_t s_fetch_task = NULL;

/* 录音控制 */
static int s_record_frame_count = 0;
static int64_t s_active_start_ms = 0;
static int64_t s_processing_start_ms = 0;

/* 实时关键词检测 */
static voice_keyword_cb_t s_keyword_cb = NULL;
static volatile bool s_keyword_triggered = false;
static const char *s_keywords[] = {"泰山", "新生"};
#define KEYWORD_COUNT (sizeof(s_keywords) / sizeof(s_keywords[0]))

/* ASR 停止任务防重复创建 */
static volatile bool s_asr_stop_running = false;

/* ── 前向声明 ── */
static void asr_callback_adapter(const char *text, esp_err_t err);
static void on_partial_result(const char *text);
static void feed_task(void *arg);
static void fetch_task(void *arg);
static void asr_stop_task(void *arg);

/* ── 状态管理 ── */
static const char *state_names[] = {"idle", "active", "recording", "processing"};

static void set_state(voice_state_t new_state)
{
    voice_state_cb_t cb;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state = new_state;
    cb = s_state_cb;
    xSemaphoreGive(s_mutex);

    ESP_LOGI(TAG, "State -> %s", state_names[new_state]);
    if (cb) cb((voice_sr_state_t)new_state);
}

static voice_state_t get_state(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    voice_state_t st = s_state;
    xSemaphoreGive(s_mutex);
    return st;
}

/* ── ESP-SR AFE + WakeNet 初始化 ── */
static esp_err_t init_esp_sr(void)
{
    ESP_LOGI(TAG, "Initializing ESP-SR AFE...");

    srmodel_list_t *models = esp_srmodel_init("model");
    if (!models) {
        ESP_LOGE(TAG, "esp_srmodel_init failed");
        return ESP_FAIL;
    }

    afe_config_t *afe_config = afe_config_init(
        "M", models, AFE_TYPE_SR, AFE_MODE_HIGH_PERF);
    if (!afe_config) {
        ESP_LOGE(TAG, "afe_config_init failed");
        return ESP_FAIL;
    }

    /* 使用更灵敏的唤醒检测模式 */
    afe_config->wakenet_mode = DET_MODE_95;

    s_afe_handle = esp_afe_handle_from_config(afe_config);
    if (!s_afe_handle) {
        ESP_LOGE(TAG, "esp_afe_handle_from_config failed");
        return ESP_FAIL;
    }

    s_afe_data = s_afe_handle->create_from_config(afe_config);
    if (!s_afe_data) {
        ESP_LOGE(TAG, "create_from_config failed");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "ESP-SR AFE initialized");
    return ESP_OK;
}

/* ── Feed Task: I2S 麦克风 → AFE ── */
static void feed_task(void *arg)
{
    (void)arg;
    int chunk_size = s_afe_handle->get_feed_chunksize(s_afe_data);
    int16_t *buf = malloc(chunk_size * sizeof(int16_t));
    if (!buf) {
        ESP_LOGE(TAG, "Feed buf alloc failed");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Feed task started (chunk=%d)", chunk_size);

    int feed_count = 0;
    while (1) {
        esp_err_t ret = audio_codec_read(buf, chunk_size);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "audio_codec_read failed: %s", esp_err_to_name(ret));
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        /* 软件增益放大，提高唤醒词检测灵敏度 */
        for (int i = 0; i < chunk_size; i++) {
            int32_t val = (int32_t)buf[i] * 2;
            if (val > 32767) val = 32767;
            if (val < -32768) val = -32768;
            buf[i] = (int16_t)val;
        }
        s_afe_handle->feed(s_afe_data, buf);
        if (++feed_count % 3000 == 0) {
            ESP_LOGI(TAG, "Feed alive: %d chunks", feed_count);
        }
    }

    free(buf);
}

/* ── Fetch Task: AFE 结果处理 + 唤醒词 + 状态机 ── */
static void fetch_task(void *arg)
{
    (void)arg;
    int silence_count = 0;

    ESP_LOGI(TAG, "Fetch task started");

    while (1) {
        afe_fetch_result_t *result = s_afe_handle->fetch(s_afe_data);
        if (!result || !result->data) {
            continue;
        }

        voice_state_t st = get_state();

        /* ── IDLE: 检测唤醒词 ── */
        if (st == STATE_IDLE) {
            if (result->wakeup_state == WAKENET_DETECTED) {
                ESP_LOGI(TAG, "*** WAKE WORD DETECTED! ***");
                s_record_frame_count = 0;
                silence_count = 0;
                s_active_start_ms = esp_timer_get_time() / 1000;
                set_state(STATE_ACTIVE);
                recorder_start();

                /* 提前建立 WebSocket 连接，减少后续延迟 */
                esp_err_t asr_ret = cloud_asr_start();
                if (asr_ret != ESP_OK) {
                    ESP_LOGE(TAG, "Cloud ASR start failed: %s", esp_err_to_name(asr_ret));
                }
            }
            continue;
        }

        /* ── ACTIVE: 已唤醒，等待用户开始说话 ── */
        if (st == STATE_ACTIVE) {
            int64_t now_ms = esp_timer_get_time() / 1000;
            if (now_ms - s_active_start_ms > ACTIVE_TIMEOUT_MS) {
                ESP_LOGI(TAG, "Active timeout, back to idle");
                s_processing_start_ms = esp_timer_get_time() / 1000;
                set_state(STATE_PROCESSING);
                recorder_stop(0, NULL);
                /* 在独立任务中停止 ASR，避免阻塞 fetch_task 导致 AFE 溢出 */
                create_asr_stop_task();
                continue;
            }

            /* 检测到语音活动 → 确保 ASR 就绪后再录音 */
            if (result->vad_state == VAD_SPEECH) {
                if (!cloud_asr_is_ready()) {
                    ESP_LOGW(TAG, "Speech detected but ASR not ready, skipping");
                    continue;
                }
                ESP_LOGI(TAG, "Speech detected, start recording");
                silence_count = 0;
                s_keyword_triggered = false;
                set_state(STATE_RECORDING);
            }
            continue;
        }

        /* ── RECORDING: 录音 + VAD 静音检测自动停止 ── */
        if (st == STATE_RECORDING) {
            /* 检测 ASR 连接是否在录音中断开 */
            if (!cloud_asr_is_connected()) {
                ESP_LOGW(TAG, "ASR disconnected during recording, stopping");
                size_t duration_ms = s_record_frame_count * 32;
                recorder_stop(duration_ms, NULL);

                /* 强制清理 ASR 状态，阻止重连任务干扰 */
                cloud_asr_reset();

                if (s_result_cb) {
                    s_result_cb(NULL, ESP_ERR_INVALID_STATE);
                }
                set_state(STATE_IDLE);
                continue;
            }

            recorder_write(result->data,
                          s_afe_handle->get_fetch_chunksize(s_afe_data));
            cloud_asr_feed_audio(result->data,
                                s_afe_handle->get_fetch_chunksize(s_afe_data));
            s_record_frame_count++;

            if (result->vad_state == VAD_SILENCE) {
                silence_count++;
            } else {
                silence_count = 0;
            }

            if (silence_count >= SILENCE_FRAMES ||
                s_record_frame_count >= MAX_RECORD_FRAMES) {
                ESP_LOGI(TAG, "Recording done: silence=%d, frames=%d",
                         silence_count, s_record_frame_count);
                s_processing_start_ms = esp_timer_get_time() / 1000;
                set_state(STATE_PROCESSING);

                size_t duration_ms = s_record_frame_count * 32;
                recorder_stop(duration_ms, NULL);

                /* 在独立任务中停止 ASR，避免阻塞 fetch_task 导致 AFE 溢出 */
                create_asr_stop_task();
            }
        }

        /* ── PROCESSING: 等待 ASR 回调，继续消耗 AFE 缓冲区 ── */
        if (st == STATE_PROCESSING) {
            int64_t now_ms = esp_timer_get_time() / 1000;
            if (now_ms - s_processing_start_ms > 15000) {
                ESP_LOGW(TAG, "Processing timeout (15s), back to idle");
                cloud_asr_reset();
                set_state(STATE_IDLE);
            }
            continue;
        }
    }
}

/* ── ASR 回调适配器 ── */
static void asr_callback_adapter(const char *text, esp_err_t err)
{
    /* 关键词已触发时跳过回调，防止双重回调 */
    if (s_keyword_triggered) {
        ESP_LOGI(TAG, "Keyword already triggered, skipping ASR callback");
        set_state(STATE_IDLE);
        return;
    }
    if (err != ESP_OK) {
        recorder_stop(0, NULL);
    }
    if (s_result_cb) {
        s_result_cb(text, err);
    }
    set_state(STATE_IDLE);
}

/* ── 中间结果回调：实时关键词检测 ── */
static void on_partial_result(const char *text)
{
    if (!text || !s_keyword_cb) return;
    if (get_state() != STATE_RECORDING) return;
    if (s_keyword_triggered) return;

    for (int i = 0; i < KEYWORD_COUNT; i++) {
        if (strstr(text, s_keywords[i]) != NULL) {
            ESP_LOGI(TAG, "Keyword [%s] detected in partial: %s", s_keywords[i], text);
            s_keyword_triggered = true;
            s_keyword_cb(s_keywords[i], text);

            /* 关键词检测到后立即停止录音 */
            size_t duration_ms = s_record_frame_count * 32;
            recorder_stop(duration_ms, NULL);

            /* 标记 ASR 会话无效（不能在 ws_event_handler 上下文中直接调用
             * cloud_asr_reset()，会死锁。设置标志让 fetch_task 调用） */
            cloud_asr_notify_keyword();

            /* 关键词已识别，直接回调结果 */
            if (s_result_cb) {
                s_result_cb(s_keywords[i], ESP_OK);
            }
            set_state(STATE_IDLE);
            return;
        }
    }
}

/* ── ASR 停止任务（独立任务中运行，避免阻塞 fetch_task） ── */
static void asr_stop_task(void *arg)
{
    (void)arg;
    esp_err_t ret = cloud_asr_stop();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Cloud ASR stop failed: %s", esp_err_to_name(ret));
        if (s_result_cb) {
            s_result_cb(NULL, ret);
        }
        set_state(STATE_IDLE);
    }
    /* 成功时由 asr_callback_adapter 设置状态 */
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_asr_stop_running = false;
    xSemaphoreGive(s_mutex);
    vTaskDelete(NULL);
}

static void create_asr_stop_task(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_asr_stop_running) {
        xSemaphoreGive(s_mutex);
        ESP_LOGW(TAG, "asr_stop_task already running, skipping");
        return;
    }
    s_asr_stop_running = true;
    xSemaphoreGive(s_mutex);
    xTaskCreate(asr_stop_task, "asr_stop", 4096, NULL, 5, NULL);
}

/* ── 公共 API ── */

esp_err_t voice_sr_init(void)
{
    if (s_initialized) {
        ESP_LOGW(TAG, "Already initialized");
        return ESP_OK;
    }

    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) {
        ESP_LOGE(TAG, "Failed to create mutex");
        return ESP_ERR_NO_MEM;
    }

    /* 初始化音频 codec */
    esp_err_t ret = audio_codec_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Audio codec init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 初始化 ESP-SR AFE + WakeNet */
    ret = init_esp_sr();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ESP-SR init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 初始化云端 ASR */
    ret = cloud_asr_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Cloud ASR init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 注册中间结果回调（用于实时关键词检测） */
    cloud_asr_register_partial_callback(on_partial_result);

    /* 初始化录音器 */
    ret = recorder_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Recorder init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 启动 AFE feed/fetch 任务 */
    xTaskCreate(feed_task, "sr_feed", FEED_TASK_STACK, NULL,
                FEED_TASK_PRIO, &s_feed_task);
    xTaskCreate(fetch_task, "sr_fetch", FETCH_TASK_STACK, NULL,
                FETCH_TASK_PRIO, &s_fetch_task);

    s_initialized = true;
    s_state = STATE_IDLE;
    ESP_LOGI(TAG, "Voice SR initialized (ESP-SR + Cloud ASR)");
    return ESP_OK;
}

esp_err_t voice_sr_start(void)
{
    if (!s_initialized) return ESP_ERR_INVALID_STATE;

    voice_state_t st = get_state();
    if (st != STATE_IDLE) {
        ESP_LOGW(TAG, "Not idle (state=%d), cannot start", st);
        return ESP_ERR_INVALID_STATE;
    }

    s_record_frame_count = 0;
    esp_err_t ret = recorder_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Recorder start failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "Recording started (manual)");
    set_state(STATE_RECORDING);
    return ESP_OK;
}

esp_err_t voice_sr_stop(void)
{
    voice_state_t st = get_state();
    if (st == STATE_IDLE || st == STATE_PROCESSING) return ESP_OK;

    ESP_LOGI(TAG, "Recording stopped, sending to cloud...");
    s_processing_start_ms = esp_timer_get_time() / 1000;
    set_state(STATE_PROCESSING);

    size_t duration_ms = s_record_frame_count * 32;
    recorder_stop(duration_ms, NULL);

    /* 在独立任务中停止 ASR，避免阻塞调用者 */
    create_asr_stop_task();

    return ESP_OK;
}

bool voice_sr_is_recording(void)
{
    return get_state() == STATE_RECORDING;
}

voice_sr_state_t voice_sr_get_state(void)
{
    return (voice_sr_state_t)get_state();
}

void voice_sr_register_result_callback(voice_result_cb_t cb)
{
    s_result_cb = cb;
    if (s_initialized) {
        cloud_asr_register_callback(asr_callback_adapter);
    }
}

void voice_sr_register_state_callback(voice_state_cb_t cb)
{
    s_state_cb = cb;
}

void voice_sr_register_keyword_callback(voice_keyword_cb_t cb)
{
    s_keyword_cb = cb;
}
