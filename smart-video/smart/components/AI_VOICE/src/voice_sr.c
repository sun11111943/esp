#include "voice_sr.h"
#include "audio_codec.h"
#include "iflytek_spark.h"
#include "iflytek_tts.h"
#include "iflytek_asr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_wn_iface.h"
#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_vad.h"
#include "model_path.h"
#include <string.h>

static const char *TAG = "VOICE_SR";

/* ── 配置 ── */
#define FEED_TASK_STACK         4096
#define FETCH_TASK_STACK        4096
#define FEED_TASK_PRIO          6
#define FETCH_TASK_PRIO         5
#define ACTIVE_TIMEOUT_MS       15000
#define SILENCE_FRAMES          100     /* ~3.2s @ 32ms/frame */
#define MAX_RECORD_SECONDS      30
#define MAX_RECORD_FRAMES       ((MAX_RECORD_SECONDS * 1000) / 32)
#define TTS_COOLDOWN_MS         1500
#define PROCESSING_TIMEOUT_MS   15000

/* 录音缓冲区 (PSRAM) */
#define RECORD_BUF_SIZE         (MAX_RECORD_SECONDS * 16000 * sizeof(int16_t))

/* ── 静态变量 ── */
static SemaphoreHandle_t s_mutex = NULL;
static bool s_initialized = false;
static voice_sr_state_t s_state = VOICE_STATE_IDLE;

static voice_state_cb_t s_state_cb = NULL;

/* ESP-SR AFE */
static const esp_afe_sr_iface_t *s_afe_handle = NULL;
static esp_afe_sr_data_t *s_afe_data = NULL;
static TaskHandle_t s_feed_task = NULL;
static TaskHandle_t s_fetch_task = NULL;

/* 录音缓冲区 */
static int16_t *s_record_buf = NULL;
static size_t s_record_samples = 0;
static int s_record_frame_count = 0;
static int s_silence_count = 0;
static int64_t s_active_start_ms = 0;
static int64_t s_processing_start_ms = 0;
static int64_t s_tts_done_ms = 0;

/* LLM 回复缓冲区 */
#define REPLY_BUF_SIZE  4096
static char *s_reply_buf = NULL;

/* AI 处理任务 */
static TaskHandle_t s_ai_task = NULL;

/* ── 前向声明 ── */
static void feed_task(void *arg);
static void fetch_task(void *arg);
static void ai_task(void *arg);

/* ── 状态管理 ── */
static const char *state_names[] = {"IDLE", "ACTIVE", "RECORDING", "PROCESSING", "SPEAKING"};

static void set_state(voice_sr_state_t new_state)
{
    voice_state_cb_t cb;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state = new_state;
    cb = s_state_cb;
    xSemaphoreGive(s_mutex);

    ESP_LOGI(TAG, "State -> %s", state_names[new_state]);
    if (cb) cb(new_state);
}

static voice_sr_state_t get_state(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    voice_sr_state_t st = s_state;
    xSemaphoreGive(s_mutex);
    return st;
}

/* ── ESP-SR AFE 初始化 ── */
static esp_err_t init_esp_sr(void)
{
    ESP_LOGI(TAG, "Initializing ESP-SR AFE...");

    srmodel_list_t *models = esp_srmodel_init("model");
    if (!models) {
        ESP_LOGE(TAG, "esp_srmodel_init failed");
        return ESP_FAIL;
    }

    for (int i = 0; i < models->num; i++) {
        ESP_LOGI(TAG, "SR model[%d]: %s", i, models->model_name[i]);
    }

    /* 指定唤醒词模型："你好小智" */
    char *wn_model_name = esp_srmodel_filter(models, ESP_WN_PREFIX, NULL);
    if (wn_model_name) {
        ESP_LOGI(TAG, "Wake word model: %s", wn_model_name);
    }

    afe_config_t *afe_config = afe_config_init(
        "M", models, AFE_TYPE_SR, AFE_MODE_HIGH_PERF);
    if (!afe_config) {
        ESP_LOGE(TAG, "afe_config_init failed");
        return ESP_FAIL;
    }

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

/* ── Feed Task: 麦克风 → AFE ── */
static void feed_task(void *arg)
{
    (void)arg;
    int chunk_size = s_afe_handle->get_feed_chunksize(s_afe_data);
    int16_t *buf = heap_caps_malloc(chunk_size * sizeof(int16_t), MALLOC_CAP_INTERNAL);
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

        /* 软件增益放大，提高唤醒灵敏度 */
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

    /* 不会到达此处，任务通过 vTaskDelete 终止 */
}

/* ── AI 处理任务：ASR(本地) + LLM + TTS ── */
static void ai_task(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "AI task started, processing %d samples (%.1fs)",
             (int)s_record_samples, (float)s_record_samples / 16000);

    /* 尝试本地 ASR (ESP-SR MultiNet) */
    char *asr_text = NULL;
    srmodel_list_t *models = esp_srmodel_init("model");
    if (models) {
        char *mn_model_name = esp_srmodel_filter(models, ESP_MN_PREFIX, ESP_MN_CHINESE);
        if (mn_model_name) {
            ESP_LOGI(TAG, "Found MN model: %s", mn_model_name);
            esp_mn_iface_t *multinet = esp_mn_handle_from_name(mn_model_name);
            if (multinet) {
                model_iface_data_t *mn_data = multinet->create(mn_model_name, 5760);
                if (mn_data) {
                    int chunk_size = multinet->get_samp_chunksize(mn_data);
                    int feed_samples = 0;
                    esp_mn_state_t mn_state = ESP_MN_STATE_DETECTING;

                    while (feed_samples + chunk_size <= (int)s_record_samples &&
                           mn_state == ESP_MN_STATE_DETECTING) {
                        mn_state = multinet->detect(mn_data, &s_record_buf[feed_samples]);
                        feed_samples += chunk_size;
                    }

                    if (mn_state == ESP_MN_STATE_DETECTED) {
                        esp_mn_results_t *results = multinet->get_results(mn_data);
                        if (results && results->num > 0) {
                            asr_text = strdup(results->string);
                            ESP_LOGI(TAG, "MN ASR result: %s", asr_text);
                        }
                    }
                    multinet->destroy(mn_data);
                }
            }
        }
    }

    /* 如果本地 ASR 失败，使用云端 ASR */
    if (!asr_text) {
        ESP_LOGW(TAG, "Local ASR unavailable, trying cloud ASR...");
        char *cloud_text = heap_caps_malloc(1024, MALLOC_CAP_SPIRAM);
        if (cloud_text) {
            esp_err_t asr_ret = iflytek_asr_recognize(s_record_buf, s_record_samples,
                                                      cloud_text, 1024);
            if (asr_ret == ESP_OK && strlen(cloud_text) > 0) {
                asr_text = cloud_text;
                ESP_LOGI(TAG, "Cloud ASR result: %s", asr_text);
            } else {
                ESP_LOGW(TAG, "Cloud ASR failed: %s", esp_err_to_name(asr_ret));
                free(cloud_text);
            }
        }
    }

    /* ASR 完全失败，提示用户 */
    if (!asr_text) {
        iflytek_tts_speak("抱歉，我没有听清，请再说一次");
        set_state(VOICE_STATE_SPEAKING);
        goto done;
    }

    /* 调用 LLM */
    if (s_reply_buf && asr_text) {
        memset(s_reply_buf, 0, REPLY_BUF_SIZE);
        esp_err_t ret = iflytek_spark_chat(asr_text, s_reply_buf, REPLY_BUF_SIZE);
        if (ret == ESP_OK && strlen(s_reply_buf) > 0) {
            ESP_LOGI(TAG, "LLM reply: %.200s%s", s_reply_buf,
                     strlen(s_reply_buf) > 200 ? "..." : "");

            /* TTS 播报回复 */
            set_state(VOICE_STATE_SPEAKING);
            ret = iflytek_tts_speak(s_reply_buf);
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "TTS failed: %s", esp_err_to_name(ret));
                set_state(VOICE_STATE_IDLE);
            }
        } else {
            ESP_LOGE(TAG, "LLM request failed: %s", esp_err_to_name(ret));
            iflytek_tts_speak("AI服务暂时不可用，请稍后再试");
            set_state(VOICE_STATE_SPEAKING);
        }
    }

done:
    if (asr_text) free(asr_text);

    /* 等待 TTS 播报完成 */
    while (get_state() == VOICE_STATE_SPEAKING && iflytek_tts_is_speaking()) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    /* 连续对话：进入 ACTIVE 等待 */
    if (get_state() == VOICE_STATE_SPEAKING) {
        ESP_LOGI(TAG, "TTS done, entering continuous dialog");
        s_tts_done_ms = esp_timer_get_time() / 1000;
        s_active_start_ms = s_tts_done_ms;
        set_state(VOICE_STATE_ACTIVE);
    }

    s_ai_task = NULL;
    vTaskDelete(NULL);
}

/* ── Fetch Task: AFE 结果处理 + 唤醒词 + 状态机 ── */
static void fetch_task(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "Fetch task started");

    while (1) {
        afe_fetch_result_t *result = s_afe_handle->fetch(s_afe_data);
        if (!result || !result->data) {
            continue;
        }

        voice_sr_state_t st = get_state();
        int chunk_size = s_afe_handle->get_fetch_chunksize(s_afe_data);

        /* ── IDLE: 检测唤醒词 ── */
        if (st == VOICE_STATE_IDLE) {
            if (result->wakeup_state == WAKENET_DETECTED) {
                ESP_LOGI(TAG, "*** WAKE WORD DETECTED! ***");
                s_record_frame_count = 0;
                s_silence_count = 0;
                s_record_samples = 0;
                s_tts_done_ms = 0;
                s_active_start_ms = esp_timer_get_time() / 1000;
                set_state(VOICE_STATE_ACTIVE);

                /* 打断当前播报 */
                iflytek_tts_stop();
            }
            continue;
        }

        /* ── ACTIVE: 已唤醒，等待用户说话 ── */
        if (st == VOICE_STATE_ACTIVE) {
            int64_t now_ms = esp_timer_get_time() / 1000;

            /* 超时回到 IDLE */
            if (now_ms - s_active_start_ms > ACTIVE_TIMEOUT_MS) {
                ESP_LOGI(TAG, "Active timeout, back to idle");
                set_state(VOICE_STATE_IDLE);
                continue;
            }

            /* TTS 冷却期 */
            if (s_tts_done_ms == 0) {
                s_tts_done_ms = now_ms;
                continue;
            }
            if (now_ms - s_tts_done_ms < TTS_COOLDOWN_MS) {
                continue;
            }

            /* VAD 检测到语音 → 开始录音 */
            if (result->vad_state == VAD_SPEECH) {
                ESP_LOGI(TAG, "Speech detected, start recording");
                s_silence_count = 0;
                s_record_samples = 0;
                set_state(VOICE_STATE_RECORDING);
            }
            continue;
        }

        /* ── RECORDING: 录音 + VAD 静音检测自动停止 ── */
        if (st == VOICE_STATE_RECORDING) {
            /* 缓存 AFE 输出的干净音频 */
            if (s_record_buf &&
                (s_record_samples + chunk_size) <= (RECORD_BUF_SIZE / sizeof(int16_t))) {
                memcpy(&s_record_buf[s_record_samples], result->data,
                       chunk_size * sizeof(int16_t));
                s_record_samples += chunk_size;
            }
            s_record_frame_count++;

            if (result->vad_state == VAD_SILENCE) {
                s_silence_count++;
            } else {
                s_silence_count = 0;
            }

            if (s_silence_count >= SILENCE_FRAMES ||
                s_record_frame_count >= MAX_RECORD_FRAMES) {
                ESP_LOGI(TAG, "Recording done: silence=%d, frames=%d, samples=%d",
                         s_silence_count, s_record_frame_count, (int)s_record_samples);

                s_processing_start_ms = esp_timer_get_time() / 1000;
                set_state(VOICE_STATE_PROCESSING);

                /* 启动 AI 处理任务 */
                if (s_ai_task) {
                    vTaskDelete(s_ai_task);
                    s_ai_task = NULL;
                }
                xTaskCreate(ai_task, "ai_task", 8192, NULL, 4, &s_ai_task);
            }
            continue;
        }

        /* ── PROCESSING: 等待 AI 处理完成，继续消耗 AFE 缓冲区 ── */
        if (st == VOICE_STATE_PROCESSING) {
            int64_t now_ms = esp_timer_get_time() / 1000;
            if (now_ms - s_processing_start_ms > PROCESSING_TIMEOUT_MS) {
                ESP_LOGW(TAG, "Processing timeout, back to idle");
                set_state(VOICE_STATE_IDLE);
            }
            continue;
        }

        /* ── SPEAKING: TTS 播报中，继续消耗 AFE 缓冲区 ── */
        if (st == VOICE_STATE_SPEAKING) {
            /* 检测唤醒词打断 */
            if (result->wakeup_state == WAKENET_DETECTED) {
                ESP_LOGI(TAG, "*** WAKE DURING SPEAKING - INTERRUPT ***");
                iflytek_tts_stop();
                s_record_frame_count = 0;
                s_silence_count = 0;
                s_record_samples = 0;
                s_tts_done_ms = 0;
                s_active_start_ms = esp_timer_get_time() / 1000;
                set_state(VOICE_STATE_ACTIVE);
            }
            continue;
        }
    }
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

    esp_err_t ret;

    /* 分配录音缓冲区 (PSRAM) */
    s_record_buf = heap_caps_malloc(RECORD_BUF_SIZE, MALLOC_CAP_SPIRAM);
    if (!s_record_buf) {
        ESP_LOGE(TAG, "Failed to allocate record buffer (%d bytes)", RECORD_BUF_SIZE);
        ret = ESP_ERR_NO_MEM;
        goto err_cleanup;
    }
    ESP_LOGI(TAG, "Record buffer: %d bytes (PSRAM)", RECORD_BUF_SIZE);

    /* 分配 LLM 回复缓冲区 */
    s_reply_buf = heap_caps_malloc(REPLY_BUF_SIZE, MALLOC_CAP_SPIRAM);
    if (!s_reply_buf) {
        ESP_LOGE(TAG, "Failed to allocate reply buffer");
        ret = ESP_ERR_NO_MEM;
        goto err_cleanup;
    }

    /* 初始化音频 codec */
    ret = audio_codec_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Audio codec init failed: %s", esp_err_to_name(ret));
        goto err_cleanup;
    }

    /* 初始化 ESP-SR AFE */
    ret = init_esp_sr();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ESP-SR init failed: %s", esp_err_to_name(ret));
        goto err_cleanup;
    }

    s_initialized = true;
    s_state = VOICE_STATE_IDLE;
    ESP_LOGI(TAG, "Voice SR initialized (ESP-SR + iFlytek)");
    return ESP_OK;

err_cleanup:
    voice_sr_deinit();
    return ret;
}

esp_err_t voice_sr_start(void)
{
    if (!s_initialized) return ESP_ERR_INVALID_STATE;

    /* 启动 AFE feed/fetch 任务 */
    xTaskCreate(feed_task, "sr_feed", FEED_TASK_STACK, NULL,
                FEED_TASK_PRIO, &s_feed_task);
    xTaskCreate(fetch_task, "sr_fetch", FETCH_TASK_STACK, NULL,
                FETCH_TASK_PRIO, &s_fetch_task);

    ESP_LOGI(TAG, "Voice SR started, waiting for wake word...");
    return ESP_OK;
}

esp_err_t voice_sr_stop(void)
{
    if (s_feed_task) {
        vTaskDelete(s_feed_task);
        s_feed_task = NULL;
    }
    if (s_fetch_task) {
        vTaskDelete(s_fetch_task);
        s_fetch_task = NULL;
    }
    if (s_ai_task) {
        vTaskDelete(s_ai_task);
        s_ai_task = NULL;
    }
    iflytek_tts_stop();
    if (s_mutex) {
        set_state(VOICE_STATE_IDLE);
    }
    ESP_LOGI(TAG, "Voice SR stopped");
    return ESP_OK;
}

esp_err_t voice_sr_deinit(void)
{
    voice_sr_stop();

    if (s_afe_data && s_afe_handle) {
        s_afe_handle->destroy(s_afe_data);
        s_afe_data = NULL;
    }

    if (s_record_buf) {
        free(s_record_buf);
        s_record_buf = NULL;
    }

    if (s_reply_buf) {
        free(s_reply_buf);
        s_reply_buf = NULL;
    }

    if (s_mutex) {
        vSemaphoreDelete(s_mutex);
        s_mutex = NULL;
    }

    audio_codec_deinit();

    s_initialized = false;
    ESP_LOGI(TAG, "Voice SR deinitialized");
    return ESP_OK;
}

bool voice_sr_is_recording(void)
{
    return get_state() == VOICE_STATE_RECORDING;
}

voice_sr_state_t voice_sr_get_state(void)
{
    return get_state();
}

void voice_sr_register_state_callback(voice_state_cb_t cb)
{
    s_state_cb = cb;
}

void voice_sr_interrupt_speaking(void)
{
    if (get_state() == VOICE_STATE_SPEAKING) {
        iflytek_tts_stop();
        s_tts_done_ms = esp_timer_get_time() / 1000;
        s_active_start_ms = s_tts_done_ms;
        set_state(VOICE_STATE_ACTIVE);
    }
}
