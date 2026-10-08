#include "tts_player.h"
#include "audio_codec_init.h"
#include "esp_tts.h"
#include "esp_tts_voice_xiaole.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_partition.h"
#include <string.h>

static const char *TAG = "TTS";

#define TTS_TASK_STACK      4096
#define TTS_TASK_PRIO       4
#define TTS_SPEED           3
#define TTS_QUEUE_DEPTH     5

static esp_tts_handle_t s_tts_handle = NULL;
static esp_tts_voice_t *s_voice = NULL;
static volatile bool s_speaking = false;
static volatile bool s_quit_requested = false;
static QueueHandle_t s_tts_queue = NULL;
static TaskHandle_t s_tts_task_handle = NULL;
static esp_partition_mmap_handle_t s_mmap_handle = 0;
static void *s_voicedata = NULL;

/* TTS 播放任务：从队列取文本并同步播放 */
static void tts_play_task(void *arg)
{
    (void)arg;
    char *text = NULL;

    while (!s_quit_requested) {
        if (xQueueReceive(s_tts_queue, &text, pdMS_TO_TICKS(100)) == pdTRUE) {
            if (!text) continue;

            s_speaking = true;
            ESP_LOGI(TAG, "Speaking: %s", text);

            if (esp_tts_parse_chinese(s_tts_handle, text)) {
                int len[1] = {0};
                do {
                    short *pcm = esp_tts_stream_play(s_tts_handle, len, TTS_SPEED);
                    if (len[0] > 0) {
                        audio_codec_write(pcm, len[0]);
                    }
                } while (len[0] > 0);
            } else {
                ESP_LOGE(TAG, "TTS parse failed");
            }

            esp_tts_stream_reset(s_tts_handle);
            s_speaking = false;
            free(text);

            ESP_LOGI(TAG, "Speak done");
        }
    }

    /* 退出前清空队列中的剩余文本 */
    while (xQueueReceive(s_tts_queue, &text, 0) == pdTRUE) {
        if (text) free(text);
    }

    s_tts_task_handle = NULL;
    vTaskDelete(NULL);
}

esp_err_t tts_player_init(void)
{
    if (s_tts_handle) {
        ESP_LOGW(TAG, "Already initialized");
        return ESP_OK;
    }

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "voice_data");
    if (!part) {
        ESP_LOGE(TAG, "voice_data partition not found");
        return ESP_ERR_NOT_FOUND;
    }

    s_voicedata = NULL;
    esp_err_t ret = esp_partition_mmap(part, 0, part->size,
                                       ESP_PARTITION_MMAP_DATA,
                                       (const void **)&s_voicedata, &s_mmap_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Partition mmap failed: %s", esp_err_to_name(ret));
        goto err_mmap;
    }

    s_voice = esp_tts_voice_set_init(&esp_tts_voice_xiaole,
                                     (int16_t *)s_voicedata);
    if (!s_voice) {
        ESP_LOGE(TAG, "Voice set init failed");
        ret = ESP_FAIL;
        goto err_voice;
    }

    s_tts_handle = esp_tts_create(s_voice);
    if (!s_tts_handle) {
        ESP_LOGE(TAG, "TTS create failed");
        ret = ESP_FAIL;
        goto err_create;
    }

    /* 创建异步播放队列和任务 */
    s_tts_queue = xQueueCreate(TTS_QUEUE_DEPTH, sizeof(char *));
    if (!s_tts_queue) {
        ESP_LOGE(TAG, "Failed to create TTS queue");
        ret = ESP_ERR_NO_MEM;
        goto err_queue;
    }

    xTaskCreate(tts_play_task, "tts_play", TTS_TASK_STACK, NULL,
                TTS_TASK_PRIO, &s_tts_task_handle);

    ESP_LOGI(TAG, "TTS initialized (xiaole voice, async mode)");
    return ESP_OK;

err_queue:
    esp_tts_destroy(s_tts_handle);
    s_tts_handle = NULL;
err_create:
    esp_tts_voice_set_free(s_voice);
    s_voice = NULL;
err_voice:
    esp_partition_munmap(s_mmap_handle);
    s_mmap_handle = 0;
    s_voicedata = NULL;
err_mmap:
    return ret;
}

/* 异步播放：将文本入队，立即返回 */
esp_err_t tts_player_speak(const char *text)
{
    if (!s_tts_handle || !text || !s_tts_queue) return ESP_ERR_INVALID_STATE;

    char *copy = strdup(text);
    if (!copy) return ESP_ERR_NO_MEM;

    if (xQueueSend(s_tts_queue, &copy, 0) != pdTRUE) {
        free(copy);
        ESP_LOGW(TAG, "TTS queue full, dropping: %s", text);
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Queued: %s", text);

    return ESP_OK;
}

bool tts_player_is_speaking(void)
{
    return s_speaking;
}

esp_err_t tts_player_deinit(void)
{
    if (!s_tts_handle) {
        ESP_LOGW(TAG, "Not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    /* 等待当前播放完成 */
    while (s_speaking) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    /* 通知播放任务退出 */
    s_quit_requested = true;

    /* 等待任务自行退出（任务退出前会清空队列） */
    int wait_ms = 0;
    while (s_tts_task_handle && wait_ms < 2000) {
        vTaskDelay(pdMS_TO_TICKS(50));
        wait_ms += 50;
    }

    /* 如果任务仍未退出，强制删除 */
    if (s_tts_task_handle) {
        ESP_LOGW(TAG, "TTS task did not exit, force deleting");
        vTaskDelete(s_tts_task_handle);
        s_tts_task_handle = NULL;
    }

    /* 删除队列 */
    if (s_tts_queue) {
        vQueueDelete(s_tts_queue);
        s_tts_queue = NULL;
    }

    /* 释放 TTS 引擎 */
    if (s_tts_handle) {
        esp_tts_destroy(s_tts_handle);
        s_tts_handle = NULL;
    }

    if (s_voice) {
        esp_tts_voice_set_free(s_voice);
        s_voice = NULL;
    }

    /* 解除 mmap 映射 */
    if (s_mmap_handle) {
        esp_partition_munmap(s_mmap_handle);
        s_mmap_handle = 0;
        s_voicedata = NULL;
    }

    s_quit_requested = false;

    ESP_LOGI(TAG, "TTS deinitialized");
    return ESP_OK;
}
