#include "voice_dialog.h"

#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_board_init.h"
#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "esp_partition.h"
#include "esp_tts.h"
#include "esp_tts_voice_template.h"
#include "cJSON.h"
#include "model_path.h"
#include "dht11.h"
#include "mq-2.h"
#include "max30102_app.h"
#include "atgm336h.h"
#include "mpu6050.h"
#include "local_server_client.h"
#include "ws2812b.h"
#include "wristband.h"
#include "v100c.h"

#define VOICE_DIALOG_SAMPLE_RATE      16000
#define VOICE_DIALOG_BITS_PER_SAMPLE  16
#define VOICE_DIALOG_CHANNELS         2
#define VOICE_DIALOG_MN_TIMEOUT_MS    9000
#define VOICE_DIALOG_FEED_STACK       (8 * 1024)
#define VOICE_DIALOG_DETECT_STACK     (8 * 1024)
#define VOICE_DIALOG_PLAY_VOLUME      100
#define VOICE_DIALOG_WAKEUP_GAIN      2
#define VOICE_DIALOG_FREE_RECORD_MS   9000
#define VOICE_DIALOG_SPEECH_START_LEVEL 250
#define VOICE_DIALOG_SPEECH_END_LEVEL   160
#define VOICE_DIALOG_SPEECH_END_MS      900
#define VOICE_DIALOG_LOCAL_MATCH_GRACE_MS 2000
#define VOICE_DIALOG_FREE_UPLOAD_TIMEOUT_MS 20000
#define VOICE_DIALOG_FALL_ALARM_POLL_MS     100
#define VOICE_DIALOG_FALL_ALARM_COOLDOWN_MS 5000
#define VOICE_DIALOG_FALL_ALARM_DELTA_G     1.20f
#define VOICE_DIALOG_FALL_ALARM_STACK       (5 * 1024)
#define VOICE_DIALOG_FALL_SMS_COOLDOWN_MS   60000
#define VOICE_DIALOG_GAS_ALARM_POLL_MS      2000
#define VOICE_DIALOG_GAS_ALARM_COOLDOWN_MS  10000
#define VOICE_DIALOG_GAS_ALARM_THRESHOLD    2500
#define VOICE_DIALOG_GAS_ALARM_STACK        (5 * 1024)
#define VOICE_DIALOG_EMERGENCY_PHONE        "18769291617"
#define VOICE_DIALOG_MANUAL_SMS_HEX         "E5BD93E5898DE98187E588B0E58DB1E999A9"
#define VOICE_DIALOG_FALL_SMS_HEX           "E5BD93E5898DE69194E58092E4BA86EFBC8CE8AFB7E6B182E5B8AEE58AA9"

typedef enum {
    VOICE_CMD_REPORT_TEMPERATURE = 1,
    VOICE_CMD_REPORT_HUMIDITY,
    VOICE_CMD_REPORT_HEART_RATE,
    VOICE_CMD_REPORT_SPO2,
    VOICE_CMD_QUERY_WEATHER,
    VOICE_CMD_QUERY_TAIAN_WEATHER,
    VOICE_CMD_QUERY_JINAN_WEATHER,
    VOICE_CMD_LIGHT_ON,
    VOICE_CMD_LIGHT_OFF,
    VOICE_CMD_TURN_LEFT,
    VOICE_CMD_TURN_RIGHT,
    VOICE_CMD_MAKE_CALL,
    VOICE_CMD_SEND_SMS,
    VOICE_CMD_RADAR_ON,
    VOICE_CMD_RADAR_OFF,
    VOICE_CMD_AUDIO_SPEAKER,
    VOICE_CMD_AUDIO_BLUETOOTH,
} voice_command_id_t;

typedef struct {
    int16_t *pcm;
    size_t bytes;
} voice_free_upload_job_t;

static const char *TAG = "VOICE_DIALOG";

static const esp_afe_sr_iface_t *s_afe_handle = NULL;
static esp_afe_sr_data_t *s_afe_data = NULL;
static srmodel_list_t *s_models = NULL;
static volatile bool s_task_running = false;
static volatile bool s_wakeup_active = false;
static volatile bool s_playback_active = false;
static bool s_started = false;
static esp_tts_voice_t *s_tts_voice = NULL;
static esp_tts_handle_t s_tts_handle = NULL;
static esp_partition_mmap_handle_t s_tts_mmap = 0;
static int16_t *s_free_record_buffer = NULL;
static size_t s_free_record_bytes = 0;
static size_t s_free_record_upload_bytes = 0;
static volatile bool s_free_recording = false;
static volatile bool s_free_record_busy = false;
static volatile bool s_free_uploading = false;
static volatile bool s_cloud_reply_done = false;
static volatile bool s_free_record_has_voice = false;
static volatile bool s_free_record_speech_done = false;
static volatile uint32_t s_free_record_silence_ms = 0;
static volatile TickType_t s_free_record_speech_done_tick = 0;
static volatile TickType_t s_free_upload_start_tick = 0;
static volatile TickType_t s_free_record_level_log_tick = 0;
static voice_dialog_radar_command_cb_t s_radar_command_callback = NULL;

extern const uint8_t wakeup_wozainne_pcm_start[] asm("_binary_wakeup_wozainne_pcm_start");
extern const uint8_t wakeup_wozainne_pcm_end[] asm("_binary_wakeup_wozainne_pcm_end");

static void voice_dialog_play_tone(int freq_hz, int duration_ms)
{
    const int samples = (VOICE_DIALOG_SAMPLE_RATE * duration_ms) / 1000;
    const int bytes = samples * VOICE_DIALOG_CHANNELS * sizeof(int16_t);
    int16_t *pcm = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (pcm == NULL) {
        pcm = malloc(bytes);
    }
    if (pcm == NULL) {
        ESP_LOGW(TAG, "No memory for tone buffer");
        return;
    }

    const float amplitude = 3000.0f;
    for (int i = 0; i < samples; ++i) {
        float phase = (2.0f * (float)M_PI * (float)freq_hz * (float)i) / (float)VOICE_DIALOG_SAMPLE_RATE;
        int16_t sample = (int16_t)(sinf(phase) * amplitude);
        pcm[i * 2] = sample;
        pcm[i * 2 + 1] = sample;
    }

    esp_err_t ret = esp_audio_play(pcm, bytes, portMAX_DELAY);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Tone playback failed: %s", esp_err_to_name(ret));
    }
    free(pcm);
}

static void voice_dialog_play_wakeup_reply(void)
{
    int length = (int)(wakeup_wozainne_pcm_end - wakeup_wozainne_pcm_start);
    if (length <= 0) {
        voice_dialog_play_tone(740, 120);
        return;
    }

    int16_t *pcm = heap_caps_malloc(length, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (pcm == NULL) {
        pcm = malloc(length);
    }
    if (pcm == NULL) {
        ESP_LOGW(TAG, "No memory for wakeup reply buffer");
        voice_dialog_play_tone(740, 120);
        return;
    }

    const int16_t *src = (const int16_t *)wakeup_wozainne_pcm_start;
    int samples = length / sizeof(int16_t);
    for (int i = 0; i < samples; ++i) {
        int32_t sample = (int32_t)src[i] * VOICE_DIALOG_WAKEUP_GAIN;
        if (sample > INT16_MAX) {
            sample = INT16_MAX;
        } else if (sample < INT16_MIN) {
            sample = INT16_MIN;
        }
        pcm[i] = (int16_t)sample;
    }

    esp_err_t ret = esp_audio_play(pcm, length, portMAX_DELAY);
    free(pcm);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Wakeup reply playback failed: %s", esp_err_to_name(ret));
        voice_dialog_play_tone(740, 120);
    }
}

static esp_err_t voice_dialog_tts_init(void)
{
    if (s_tts_handle != NULL)
    {
        return ESP_OK;
    }

    const esp_partition_t *partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                                ESP_PARTITION_SUBTYPE_ANY,
                                                                "voice_data");
    if (partition == NULL)
    {
        ESP_LOGE(TAG, "TTS voice_data partition not found");
        return ESP_ERR_NOT_FOUND;
    }

    const void *voice_data = NULL;
    esp_err_t ret = esp_partition_mmap(partition,
                                       0,
                                       partition->size,
                                       ESP_PARTITION_MMAP_DATA,
                                       &voice_data,
                                       &s_tts_mmap);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to map TTS voice_data: %s", esp_err_to_name(ret));
        return ret;
    }

    s_tts_voice = esp_tts_voice_set_init(&esp_tts_voice_template, (void *)voice_data);
    if (s_tts_voice == NULL)
    {
        ESP_LOGE(TAG, "Failed to init TTS voice set");
        esp_partition_munmap(s_tts_mmap);
        s_tts_mmap = 0;
        return ESP_FAIL;
    }

    s_tts_handle = esp_tts_create(s_tts_voice);
    if (s_tts_handle == NULL)
    {
        ESP_LOGE(TAG, "Failed to create TTS handle");
        esp_tts_voice_set_free(s_tts_voice);
        s_tts_voice = NULL;
        esp_partition_munmap(s_tts_mmap);
        s_tts_mmap = 0;
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "TTS initialized");
    return ESP_OK;
}

static void voice_dialog_speak_chinese(const char *text)
{
    if (text == NULL || text[0] == '\0')
    {
        voice_dialog_play_tone(440, 80);
        return;
    }

    esp_err_t ret = voice_dialog_tts_init();
    if (ret != ESP_OK)
    {
        ESP_LOGW(TAG, "TTS unavailable, text=%s", text);
        voice_dialog_play_tone(440, 80);
        return;
    }

    ESP_LOGI(TAG, "TTS text: %s", text);
    if (!esp_tts_parse_chinese(s_tts_handle, text))
    {
        ESP_LOGW(TAG, "Failed to parse TTS text: %s", text);
        esp_tts_stream_reset(s_tts_handle);
        voice_dialog_play_tone(440, 80);
        return;
    }

    s_playback_active = true;
    int len = 0;
    do
    {
        short *pcm_data = esp_tts_stream_play(s_tts_handle, &len, 3);
        if (pcm_data != NULL && len > 0)
        {
            esp_err_t play_ret = ESP_OK;
            if (VOICE_DIALOG_CHANNELS == 1)
            {
                play_ret = esp_audio_play(pcm_data, len * sizeof(short), portMAX_DELAY);
            }
            else
            {
                int stereo_bytes = len * VOICE_DIALOG_CHANNELS * sizeof(int16_t);
                int16_t *stereo_pcm = heap_caps_malloc(stereo_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (stereo_pcm == NULL)
                {
                    stereo_pcm = malloc(stereo_bytes);
                }
                if (stereo_pcm == NULL)
                {
                    ESP_LOGW(TAG, "No memory for TTS stereo buffer");
                    break;
                }
                for (int i = 0; i < len; ++i)
                {
                    for (int ch = 0; ch < VOICE_DIALOG_CHANNELS; ++ch)
                    {
                        stereo_pcm[(i * VOICE_DIALOG_CHANNELS) + ch] = pcm_data[i];
                    }
                }
                play_ret = esp_audio_play(stereo_pcm, stereo_bytes, portMAX_DELAY);
                free(stereo_pcm);
            }
            if (play_ret != ESP_OK)
            {
                ESP_LOGW(TAG, "TTS playback failed: %s", esp_err_to_name(play_ret));
                break;
            }
        }
    } while (len > 0);
    s_playback_active = false;

    esp_tts_stream_reset(s_tts_handle);
}

void voice_dialog_speak_text(const char *text)
{
    voice_dialog_speak_chinese(text);
}

void voice_dialog_register_radar_command_callback(voice_dialog_radar_command_cb_t callback)
{
    s_radar_command_callback = callback;
}

void voice_dialog_play_test_tone(void)
{
    ESP_LOGI(TAG, "Playing 1 kHz audio test tone");
    voice_dialog_play_tone(1000, 1000);
}

static void voice_dialog_restart_wakeup(esp_afe_sr_data_t *afe_data)
{
    if (s_afe_handle != NULL && afe_data != NULL) {
        s_afe_handle->enable_wakenet(afe_data);
    }
    s_wakeup_active = false;
}

static void voice_dialog_continue_commands(const esp_mn_iface_t *multinet, model_iface_data_t *model_data)
{
    if (multinet != NULL && model_data != NULL) {
        multinet->clean(model_data);
    }
    s_wakeup_active = true;
    ESP_LOGI(TAG, "Listening for next command");
}

static void voice_dialog_free_upload_task(void *arg)
{
    voice_free_upload_job_t *job = (voice_free_upload_job_t *)arg;
    if (job == NULL || job->pcm == NULL || job->bytes == 0) {
        ESP_LOGW(TAG, "Free speech upload skipped, invalid job");
        s_free_uploading = false;
        s_free_upload_start_tick = 0;
        free(job);
        vTaskDelete(NULL);
        return;
    }

    size_t upload_bytes = job->bytes;
    if (upload_bytes == 0) {
        ESP_LOGW(TAG, "Free speech upload skipped, no recorded audio");
        s_free_uploading = false;
        s_free_upload_start_tick = 0;
        free(job->pcm);
        free(job);
        vTaskDelete(NULL);
        return;
    }

    const size_t response_size = 2048;
    char *response = heap_caps_malloc(response_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (response == NULL) {
        response = malloc(response_size);
    }
    if (response == NULL) {
        ESP_LOGE(TAG, "No memory for upload response buffer");
        s_free_record_upload_bytes = 0;
        s_free_uploading = false;
        s_free_upload_start_tick = 0;
        free(job->pcm);
        free(job);
        vTaskDelete(NULL);
        return;
    }
    response[0] = '\0';

    atgm336h_location_t location = {0};
    bool has_location = ATGM336H_GetLatestLocation(&location);
    if (has_location) {
        ESP_LOGI(TAG,
                 "Uploading with GPS location: lat=%.6f lon=%.6f age=%u ms",
                 (double)location.latitude,
                 (double)location.longitude,
                 (unsigned)(xTaskGetTickCount() * portTICK_PERIOD_MS - location.timestamp_ms));
    } else {
        ESP_LOGW(TAG, "Uploading without GPS location");
    }

    esp_err_t ret = local_server_upload_wav_with_location(job->pcm,
                                                          upload_bytes,
                                                          VOICE_DIALOG_SAMPLE_RATE,
                                                          1,
                                                          VOICE_DIALOG_BITS_PER_SAMPLE,
                                                          has_location,
                                                          location.latitude,
                                                          location.longitude,
                                                          response,
                                                          response_size);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "Free speech wav uploaded: %s", response);
        cJSON *root = cJSON_Parse(response);
        if (root == NULL) {
            ESP_LOGW(TAG, "Failed to parse upload response JSON");
        } else {
            cJSON *reply = cJSON_GetObjectItemCaseSensitive(root, "reply");
            if (cJSON_IsString(reply) && reply->valuestring != NULL && reply->valuestring[0] != '\0') {
                voice_dialog_speak_chinese(reply->valuestring);
            } else {
                ESP_LOGW(TAG, "Upload response missing reply field");
            }
            cJSON_Delete(root);
        }
    } else {
        ESP_LOGW(TAG, "Free speech wav upload failed: %s", esp_err_to_name(ret));
    }

    free(response);
    free(job->pcm);
    free(job);
    s_free_record_upload_bytes = 0;
    s_free_uploading = false;
    s_free_upload_start_tick = 0;
    s_cloud_reply_done = true;
    vTaskDelete(NULL);
}

static void voice_dialog_check_free_upload_timeout(void)
{
    if (!s_free_uploading || s_free_upload_start_tick == 0) {
        return;
    }

    TickType_t now = xTaskGetTickCount();
    if ((now - s_free_upload_start_tick) >= pdMS_TO_TICKS(VOICE_DIALOG_FREE_UPLOAD_TIMEOUT_MS)) {
        ESP_LOGW(TAG, "Free speech upload timeout, clearing busy state");
        s_free_record_upload_bytes = 0;
        s_free_uploading = false;
        s_free_upload_start_tick = 0;
        s_cloud_reply_done = true;
        s_playback_active = false;
    }
}

static void voice_dialog_cancel_free_recording(void)
{
    if (s_free_recording || s_free_record_busy) {
        ESP_LOGI(TAG, "Free speech recording canceled");
    }
    s_free_recording = false;
    s_free_record_busy = false;
    s_free_record_bytes = 0;
    s_free_record_upload_bytes = 0;
    s_free_record_has_voice = false;
    s_free_record_speech_done = false;
    s_free_record_silence_ms = 0;
    s_free_record_speech_done_tick = 0;
    s_free_record_level_log_tick = 0;
}

static void voice_dialog_upload_recorded_speech(void)
{
    if (s_free_uploading) {
        ESP_LOGW(TAG, "Free speech upload skipped, previous upload is still busy");
        return;
    }
    if (!s_free_record_busy || s_free_record_upload_bytes == 0 || !s_free_record_has_voice) {
        ESP_LOGI(TAG, "Free speech upload skipped, no valid speech");
        voice_dialog_cancel_free_recording();
        return;
    }

    s_free_recording = false;
    s_free_record_busy = false;
    s_free_uploading = true;
    s_free_upload_start_tick = xTaskGetTickCount();
    s_cloud_reply_done = false;
    ESP_LOGI(TAG, "Free speech upload queued, bytes=%u", (unsigned)s_free_record_upload_bytes);

    voice_free_upload_job_t *job = malloc(sizeof(*job));
    if (job == NULL) {
        ESP_LOGE(TAG, "No memory for free speech upload job");
        s_free_record_upload_bytes = 0;
        s_free_uploading = false;
        s_free_upload_start_tick = 0;
        return;
    }
    job->bytes = s_free_record_upload_bytes;
    job->pcm = heap_caps_malloc(job->bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (job->pcm == NULL) {
        job->pcm = malloc(job->bytes);
    }
    if (job->pcm == NULL) {
        ESP_LOGE(TAG, "No memory for free speech upload PCM copy");
        free(job);
        s_free_record_upload_bytes = 0;
        s_free_uploading = false;
        s_free_upload_start_tick = 0;
        return;
    }
    memcpy(job->pcm, s_free_record_buffer, job->bytes);

    BaseType_t ok = xTaskCreate(voice_dialog_free_upload_task,
                                "free_upload",
                                6144,
                                job,
                                4,
                                NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create free speech upload task");
        free(job->pcm);
        free(job);
        s_free_record_upload_bytes = 0;
        s_free_uploading = false;
        s_free_upload_start_tick = 0;
    }
}

static void voice_dialog_start_free_recording(void)
{
    if (s_free_uploading || s_free_record_busy || s_free_recording) {
        ESP_LOGW(TAG, "Free speech recording skipped, previous upload is still busy");
        return;
    }

    size_t record_bytes = (VOICE_DIALOG_SAMPLE_RATE * VOICE_DIALOG_FREE_RECORD_MS / 1000) * sizeof(int16_t);
    if (s_free_record_buffer == NULL) {
        s_free_record_buffer = heap_caps_malloc(record_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_free_record_buffer == NULL) {
            s_free_record_buffer = malloc(record_bytes);
        }
    }
    if (s_free_record_buffer == NULL) {
        ESP_LOGE(TAG, "No memory for free speech record buffer");
        return;
    }

    s_free_record_bytes = 0;
    s_free_record_upload_bytes = 0;
    s_free_record_busy = true;
    s_free_recording = true;
    s_free_record_has_voice = false;
    s_free_record_speech_done = false;
    s_free_record_silence_ms = 0;
    s_free_record_speech_done_tick = 0;
    s_free_record_level_log_tick = 0;
    ESP_LOGI(TAG, "Free speech recording started, duration=%d ms", VOICE_DIALOG_FREE_RECORD_MS);
}

static void voice_dialog_capture_free_recording(const int16_t *pcm, int frames, int channels)
{
    if (!s_free_recording || s_free_record_buffer == NULL || pcm == NULL || frames <= 0 || channels <= 0) {
        return;
    }
    if (s_playback_active) {
        return;
    }

    uint32_t level_sum = 0;
    for (int i = 0; i < frames; ++i) {
        int32_t sample = pcm[i * channels];
        level_sum += (uint32_t)(sample < 0 ? -sample : sample);
    }
    uint32_t avg_level = level_sum / (uint32_t)frames;
    TickType_t now = xTaskGetTickCount();
    if (s_free_record_level_log_tick == 0 ||
        (now - s_free_record_level_log_tick) >= pdMS_TO_TICKS(1000)) {
        ESP_LOGI(TAG,
                 "Free speech recording level=%u threshold=%u bytes=%u",
                 (unsigned)avg_level,
                 (unsigned)VOICE_DIALOG_SPEECH_START_LEVEL,
                 (unsigned)s_free_record_bytes);
        s_free_record_level_log_tick = now;
    }

    size_t max_bytes = (VOICE_DIALOG_SAMPLE_RATE * VOICE_DIALOG_FREE_RECORD_MS / 1000) * sizeof(int16_t);
    size_t remaining_bytes = max_bytes - s_free_record_bytes;
    size_t remaining_frames = remaining_bytes / sizeof(int16_t);
    int copy_frames = frames;
    if ((size_t)copy_frames > remaining_frames) {
        copy_frames = (int)remaining_frames;
    }

    int16_t *dst = &s_free_record_buffer[s_free_record_bytes / sizeof(int16_t)];
    for (int i = 0; i < copy_frames; ++i) {
        dst[i] = pcm[i * channels];
    }
    s_free_record_bytes += copy_frames * sizeof(int16_t);

    uint32_t chunk_ms = ((uint32_t)copy_frames * 1000U) / VOICE_DIALOG_SAMPLE_RATE;
    if (!s_free_record_has_voice && avg_level >= VOICE_DIALOG_SPEECH_START_LEVEL) {
        s_free_record_has_voice = true;
        s_free_record_silence_ms = 0;
        ESP_LOGI(TAG, "Free speech detected, level=%u", (unsigned)avg_level);
    } else if (s_free_record_has_voice) {
        if (avg_level <= VOICE_DIALOG_SPEECH_END_LEVEL) {
            s_free_record_silence_ms += chunk_ms;
        } else {
            s_free_record_silence_ms = 0;
        }
    }

    if (s_free_record_has_voice &&
        !s_free_record_speech_done &&
        s_free_record_silence_ms >= VOICE_DIALOG_SPEECH_END_MS) {
        s_free_recording = false;
        s_free_record_upload_bytes = s_free_record_bytes;
        s_free_record_speech_done = true;
        s_free_record_speech_done_tick = now;
        ESP_LOGI(TAG, "Free speech recording finished by silence, bytes=%u", (unsigned)s_free_record_upload_bytes);
        return;
    }

    if (s_free_record_bytes >= max_bytes) {
        s_free_recording = false;
        s_free_record_upload_bytes = s_free_record_bytes;
        s_free_record_speech_done = s_free_record_has_voice;
        s_free_record_speech_done_tick = now;
        ESP_LOGI(TAG, "Free speech recording finished by limit, bytes=%u", (unsigned)s_free_record_upload_bytes);
    }
}

static void voice_dialog_query_weather_and_speak(const char *city)
{
    char response[512] = {0};

    s_playback_active = true;
    esp_err_t ret = local_server_ask_weather_city(city, response, sizeof(response));
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "Local weather response: %s", response);
        cJSON *root = cJSON_Parse(response);
        if (root == NULL) {
            ESP_LOGW(TAG, "Failed to parse weather response JSON");
            voice_dialog_speak_chinese("天气解析失败");
        } else {
            cJSON *reply = cJSON_GetObjectItemCaseSensitive(root, "reply");
            if (cJSON_IsString(reply) && reply->valuestring != NULL && reply->valuestring[0] != '\0') {
                voice_dialog_speak_chinese(reply->valuestring);
            } else {
                ESP_LOGW(TAG, "Weather response missing reply field");
                voice_dialog_speak_chinese("没有获取到天气");
            }
            cJSON_Delete(root);
        }
    } else {
        ESP_LOGW(TAG, "Local weather request failed: %s", esp_err_to_name(ret));
        voice_dialog_speak_chinese("天气请求失败");
    }
    s_playback_active = false;
}

static void voice_dialog_register_commands(const esp_mn_iface_t *multinet, model_iface_data_t *model_data)
{
    esp_mn_commands_alloc(multinet, model_data);
    esp_mn_commands_clear();

    (void)esp_mn_commands_add(VOICE_CMD_REPORT_TEMPERATURE, "cha kan wen du");
    (void)esp_mn_commands_add(VOICE_CMD_REPORT_HUMIDITY, "cha kan shi du");
    (void)esp_mn_commands_add(VOICE_CMD_REPORT_HEART_RATE, "cha kan xin lv");
    (void)esp_mn_commands_add(VOICE_CMD_REPORT_SPO2, "cha kan xue yang");
    (void)esp_mn_commands_add(VOICE_CMD_QUERY_WEATHER, "cha kan tian qi");
    (void)esp_mn_commands_add(VOICE_CMD_QUERY_TAIAN_WEATHER, "cha kan tai an tian qi");
    (void)esp_mn_commands_add(VOICE_CMD_QUERY_JINAN_WEATHER, "cha kan ji nan tian qi");
    (void)esp_mn_commands_add(VOICE_CMD_LIGHT_ON, "da kai deng");
    (void)esp_mn_commands_add(VOICE_CMD_LIGHT_OFF, "guan bi deng");
    (void)esp_mn_commands_add(VOICE_CMD_TURN_LEFT, "zuo zhuan");
    (void)esp_mn_commands_add(VOICE_CMD_TURN_RIGHT, "you zhuan");
    (void)esp_mn_commands_add(VOICE_CMD_MAKE_CALL, "da dian hua");
    (void)esp_mn_commands_add(VOICE_CMD_SEND_SMS, "fa song duan xin");
    (void)esp_mn_commands_add(VOICE_CMD_RADAR_ON, "da kai lei da");
    (void)esp_mn_commands_add(VOICE_CMD_RADAR_OFF, "guan bi lei da");
    (void)esp_mn_commands_add(VOICE_CMD_AUDIO_SPEAKER, "qie huan wai fang");
    (void)esp_mn_commands_add(VOICE_CMD_AUDIO_BLUETOOTH, "qie huan lan ya");

    esp_mn_error_t *errors = esp_mn_commands_update();
    if (errors != NULL && errors->num > 0) {
        ESP_LOGW(TAG, "%d command(s) failed to update", errors->num);
        for (int i = 0; i < errors->num; ++i) {
            if (errors->phrases[i] != NULL) {
                ESP_LOGW(TAG, "Invalid command: %s", errors->phrases[i]->string);
            }
        }
    }
    ESP_LOGI(TAG, "Offline command words updated");
}

static void voice_dialog_handle_command(int command_id)
{
    char reply[160] = {0};

    switch (command_id) {
        case VOICE_CMD_REPORT_TEMPERATURE:
        {
            DHT11_Data data = {0};
            esp_err_t ret = DHT11_GetLatestData(&data);
            if (ret == ESP_OK)
            {
                snprintf(reply, sizeof(reply), "当前温度%.1f度", (double)data.temperature_c);
                ESP_LOGI(TAG, "Command: report temperature, value=%.1f C", (double)data.temperature_c);
            }
            else
            {
                snprintf(reply, sizeof(reply), "暂时没有采集到温度");
                ESP_LOGW(TAG, "Command: report temperature, no valid DHT11 data: %s", esp_err_to_name(ret));
            }
            voice_dialog_speak_chinese(reply);
            break;
        }
        case VOICE_CMD_REPORT_HUMIDITY:
        {
            DHT11_Data data = {0};
            esp_err_t ret = DHT11_GetLatestData(&data);
            if (ret == ESP_OK)
            {
                snprintf(reply, sizeof(reply), "当前湿度百分之%.1f", (double)data.humidity_percent);
                ESP_LOGI(TAG, "Command: report humidity, value=%.1f %%", (double)data.humidity_percent);
            }
            else
            {
                snprintf(reply, sizeof(reply), "暂时没有采集到湿度");
                ESP_LOGW(TAG, "Command: report humidity, no valid DHT11 data: %s", esp_err_to_name(ret));
            }
            voice_dialog_speak_chinese(reply);
            break;
        }
        case VOICE_CMD_REPORT_HEART_RATE:
        {
            MAX30102_Data data = {0};
            esp_err_t ret = MAX30102_GetLatestData(&data);
            if (ret == ESP_OK && data.finger_detected && data.heart_rate_valid)
            {
                snprintf(reply, sizeof(reply), "当前心率%" PRId32, data.heart_rate);
                ESP_LOGI(TAG, "Command: report heart rate, value=%" PRId32 " bpm", data.heart_rate);
            }
            else
            {
                snprintf(reply, sizeof(reply), "佩戴错误");
                ESP_LOGW(TAG,
                         "Command: report heart rate, invalid data ret=%s finger=%d hr_valid=%d",
                         esp_err_to_name(ret),
                         data.finger_detected ? 1 : 0,
                         data.heart_rate_valid ? 1 : 0);
            }
            voice_dialog_speak_chinese(reply);
            break;
        }
        case VOICE_CMD_REPORT_SPO2:
        {
            MAX30102_Data data = {0};
            esp_err_t ret = MAX30102_GetLatestData(&data);
            if (ret == ESP_OK && data.finger_detected && data.spO2_valid)
            {
                snprintf(reply, sizeof(reply), "当前血氧百分之%" PRId32, data.spO2);
                ESP_LOGI(TAG, "Command: report blood oxygen, value=%" PRId32 " %%", data.spO2);
            }
            else
            {
                snprintf(reply, sizeof(reply), "佩戴错误");
                ESP_LOGW(TAG,
                         "Command: report blood oxygen, invalid data ret=%s finger=%d spo2_valid=%d",
                         esp_err_to_name(ret),
                         data.finger_detected ? 1 : 0,
                         data.spO2_valid ? 1 : 0);
            }
            voice_dialog_speak_chinese(reply);
            break;
        }
        case VOICE_CMD_QUERY_WEATHER:
        case VOICE_CMD_QUERY_TAIAN_WEATHER:
        case VOICE_CMD_QUERY_JINAN_WEATHER:
        {
            const char *city = NULL;
            if (command_id == VOICE_CMD_QUERY_TAIAN_WEATHER) {
                city = "taian";
            } else if (command_id == VOICE_CMD_QUERY_JINAN_WEATHER) {
                city = "jinan";
            }

            ESP_LOGI(TAG, "Command: query weather via local server, city=%s", city == NULL ? "default" : city);
            voice_dialog_query_weather_and_speak(city);
            break;
        }
        case VOICE_CMD_LIGHT_ON:
        {
            ws2812b_set_on();
            voice_dialog_speak_chinese("灯光已打开");
            break;
        }
        case VOICE_CMD_LIGHT_OFF:
        {
            ws2812b_set_off();
            voice_dialog_speak_chinese("灯光已关闭");
            break;
        }
        case VOICE_CMD_TURN_LEFT:
        {
            ESP_LOGI(TAG, "Command: turn left, vibrating left wristband");
            wristband_vibrate(WRISTBAND_LEFT);
            voice_dialog_speak_chinese("左转");
            break;
        }
        case VOICE_CMD_TURN_RIGHT:
        {
            ESP_LOGI(TAG, "Command: turn right, vibrating right wristband");
            wristband_vibrate(WRISTBAND_RIGHT);
            voice_dialog_speak_chinese("右转");
            break;
        }
        case VOICE_CMD_MAKE_CALL:
        {
            ESP_LOGI(TAG, "Command: make emergency call to %s", VOICE_DIALOG_EMERGENCY_PHONE);
            esp_err_t ret = V100C_MakeCall(VOICE_DIALOG_EMERGENCY_PHONE);
            if (ret == ESP_OK) {
                voice_dialog_speak_chinese("正在拨打电话");
            } else {
                ESP_LOGW(TAG, "Emergency call failed: %s", esp_err_to_name(ret));
                voice_dialog_speak_chinese("拨打失败");
            }
            break;
        }
        case VOICE_CMD_SEND_SMS:
        {
            ESP_LOGI(TAG, "Command: send emergency SMS to %s", VOICE_DIALOG_EMERGENCY_PHONE);
            esp_err_t ret = V100C_SendSMS(VOICE_DIALOG_EMERGENCY_PHONE, VOICE_DIALOG_MANUAL_SMS_HEX);
            if (ret == ESP_OK) {
                voice_dialog_speak_chinese("正在发送短信");
            } else {
                ESP_LOGW(TAG, "Emergency SMS failed: %s", esp_err_to_name(ret));
                voice_dialog_speak_chinese("短信发送失败");
            }
            break;
        }
        case VOICE_CMD_RADAR_ON:
        {
            ESP_LOGI(TAG, "Command: enable radar locating");
            if (s_radar_command_callback != NULL) {
                s_radar_command_callback(true);
            } else {
                voice_dialog_speak_chinese("雷达定位未就绪");
            }
            break;
        }
        case VOICE_CMD_RADAR_OFF:
        {
            ESP_LOGI(TAG, "Command: disable radar locating");
            if (s_radar_command_callback != NULL) {
                s_radar_command_callback(false);
            } else {
                voice_dialog_speak_chinese("雷达定位未就绪");
            }
            break;
        }
        case VOICE_CMD_AUDIO_SPEAKER:
        {
            ESP_LOGI(TAG, "Command: switch audio output to speaker");
            esp_err_t ret = esp_audio_set_output_mode(ESP_AUDIO_OUTPUT_SPEAKER);
            if (ret == ESP_OK) {
                voice_dialog_speak_chinese("已切换外放");
            } else {
                ESP_LOGW(TAG, "Switch audio output to speaker failed: %s", esp_err_to_name(ret));
                voice_dialog_speak_chinese("切换外放失败");
            }
            break;
        }
        case VOICE_CMD_AUDIO_BLUETOOTH:
        {
            ESP_LOGI(TAG, "Command: switch audio output to bluetooth");
            esp_err_t ret = esp_audio_set_output_mode(ESP_AUDIO_OUTPUT_BLUETOOTH);
            if (ret == ESP_OK) {
                voice_dialog_speak_chinese("已切换蓝牙");
            } else {
                ESP_LOGW(TAG, "Switch audio output to bluetooth failed: %s", esp_err_to_name(ret));
                voice_dialog_speak_chinese("切换蓝牙失败");
            }
            break;
        }
        default:
            ESP_LOGI(TAG, "Command: unknown id=%d", command_id);
            voice_dialog_play_tone(440, 80);
            break;
    }
}

static void voice_feed_task(void *arg)
{
    esp_afe_sr_data_t *afe_data = (esp_afe_sr_data_t *)arg;
    int audio_chunksize = s_afe_handle->get_feed_chunksize(afe_data);
    int afe_channels = s_afe_handle->get_feed_channel_num(afe_data);
    int feed_channels = esp_get_feed_channel();

    if (afe_channels != feed_channels) {
        ESP_LOGE(TAG, "AFE channel mismatch: afe=%d feed=%d", afe_channels, feed_channels);
        vTaskDelete(NULL);
        return;
    }

    int bytes = audio_chunksize * feed_channels * sizeof(int16_t);
    int16_t *i2s_buff = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (i2s_buff == NULL) {
        i2s_buff = malloc(bytes);
    }
    if (i2s_buff == NULL) {
        ESP_LOGE(TAG, "No memory for feed buffer");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Voice feed task started, chunk=%d channels=%d", audio_chunksize, feed_channels);
    while (s_task_running) {
        esp_err_t ret = esp_get_feed_data(true, i2s_buff, bytes);
        if (ret == ESP_OK) {
            voice_dialog_capture_free_recording(i2s_buff, audio_chunksize, feed_channels);
            if (!s_playback_active) {
                s_afe_handle->feed(afe_data, i2s_buff);
            }
        } else {
            ESP_LOGW(TAG, "Read audio failed: %s", esp_err_to_name(ret));
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }

    free(i2s_buff);
    vTaskDelete(NULL);
}

static void voice_fall_alarm_task(void *arg)
{
    (void)arg;
    TickType_t last_alarm_tick = 0;
    TickType_t last_sms_tick = 0;

    while (s_task_running) {
        MPU6050_Data data = {0};
        esp_err_t ret = MPU6050_GetLatestData(&data);
        if (ret == ESP_OK && data.shake_delta_g >= VOICE_DIALOG_FALL_ALARM_DELTA_G) {
            TickType_t now = xTaskGetTickCount();
            if (last_alarm_tick == 0 ||
                (now - last_alarm_tick) >= pdMS_TO_TICKS(VOICE_DIALOG_FALL_ALARM_COOLDOWN_MS)) {
                ESP_LOGW(TAG,
                         "Fall warning triggered by sudden accel change: |a|=%.3f g delta=%.3f g gyro=(%.1f,%.1f,%.1f)",
                         (double)data.accel_magnitude_g,
                         (double)data.shake_delta_g,
                         (double)data.gyro_x_dps,
                         (double)data.gyro_y_dps,
                         (double)data.gyro_z_dps);
                voice_dialog_cancel_free_recording();
                ws2812b_set_warning();
                voice_dialog_speak_chinese("跌倒警告");
                last_alarm_tick = now;

                if (last_sms_tick == 0 ||
                    (now - last_sms_tick) >= pdMS_TO_TICKS(VOICE_DIALOG_FALL_SMS_COOLDOWN_MS)) {
                    last_sms_tick = now;
                    esp_err_t sms_ret = V100C_SendSMS(VOICE_DIALOG_EMERGENCY_PHONE, VOICE_DIALOG_FALL_SMS_HEX);
                    if (sms_ret == ESP_OK) {
                        ESP_LOGI(TAG, "Fall SMS sent to %s", VOICE_DIALOG_EMERGENCY_PHONE);
                    } else {
                        ESP_LOGW(TAG, "Fall SMS failed: %s", esp_err_to_name(sms_ret));
                    }
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(VOICE_DIALOG_FALL_ALARM_POLL_MS));
    }

    vTaskDelete(NULL);
}

static void voice_gas_alarm_task(void *arg)
{
    (void)arg;
    TickType_t last_alarm_tick = 0;

    while (s_task_running) {
        int raw_value = 0;
        esp_err_t ret = MQ2_ReadRaw(&raw_value);
        if (ret == ESP_OK && raw_value > VOICE_DIALOG_GAS_ALARM_THRESHOLD) {
            TickType_t now = xTaskGetTickCount();
            if (last_alarm_tick == 0 ||
                (now - last_alarm_tick) >= pdMS_TO_TICKS(VOICE_DIALOG_GAS_ALARM_COOLDOWN_MS)) {
                ESP_LOGW(TAG, "Gas warning triggered: raw=%d threshold=%d",
                         raw_value,
                         VOICE_DIALOG_GAS_ALARM_THRESHOLD);
                voice_dialog_cancel_free_recording();
                ws2812b_set_warning();
                voice_dialog_speak_chinese("当前有害气体浓度过高");
                last_alarm_tick = now;
            }
        } else if (ret != ESP_OK) {
            ESP_LOGW(TAG, "MQ-2 alarm read failed: %s", esp_err_to_name(ret));
        }

        vTaskDelay(pdMS_TO_TICKS(VOICE_DIALOG_GAS_ALARM_POLL_MS));
    }

    vTaskDelete(NULL);
}

static void voice_detect_task(void *arg)
{
    esp_afe_sr_data_t *afe_data = (esp_afe_sr_data_t *)arg;
    int afe_chunksize = s_afe_handle->get_fetch_chunksize(afe_data);
    char *mn_name = esp_srmodel_filter(s_models, ESP_MN_PREFIX, ESP_MN_CHINESE);
    if (mn_name == NULL) {
        ESP_LOGE(TAG, "No Chinese MultiNet model found");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "MultiNet model: %s", mn_name);
    esp_mn_iface_t *multinet = esp_mn_handle_from_name(mn_name);
    if (multinet == NULL) {
        ESP_LOGE(TAG, "Failed to get MultiNet handle");
        vTaskDelete(NULL);
        return;
    }

    model_iface_data_t *model_data = multinet->create(mn_name, VOICE_DIALOG_MN_TIMEOUT_MS);
    if (model_data == NULL) {
        ESP_LOGE(TAG, "Failed to create MultiNet model");
        vTaskDelete(NULL);
        return;
    }

    voice_dialog_register_commands(multinet, model_data);

    int mn_chunksize = multinet->get_samp_chunksize(model_data);
    if (mn_chunksize != afe_chunksize) {
        ESP_LOGW(TAG, "Chunk size mismatch: mn=%d afe=%d", mn_chunksize, afe_chunksize);
    }

    ESP_LOGI(TAG, "Voice detect task started");
    while (s_task_running) {
        voice_dialog_check_free_upload_timeout();
        if (s_playback_active) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        if (s_cloud_reply_done) {
            s_cloud_reply_done = false;
            if (s_afe_handle->reset_buffer != NULL) {
                s_afe_handle->reset_buffer(afe_data);
            }
            voice_dialog_continue_commands(multinet, model_data);
            voice_dialog_start_free_recording();
        }

        afe_fetch_result_t *res = s_afe_handle->fetch(afe_data);
        if (res == NULL || res->ret_value == ESP_FAIL) {
            ESP_LOGW(TAG, "AFE fetch failed");
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        if (res->wakeup_state == WAKENET_DETECTED) {
            ESP_LOGI(TAG, "Wake word detected");
            multinet->clean(model_data);
            voice_dialog_play_wakeup_reply();
            voice_dialog_start_free_recording();
        }

        if (res->raw_data_channels == 1 && res->wakeup_state == WAKENET_DETECTED) {
            s_wakeup_active = true;
        } else if (res->raw_data_channels > 1 && res->wakeup_state == WAKENET_CHANNEL_VERIFIED) {
            ESP_LOGI(TAG, "Wake channel verified: %d", res->trigger_channel_id);
            s_wakeup_active = true;
        }

        if (!s_wakeup_active) {
            continue;
        }

        esp_mn_state_t mn_state = multinet->detect(model_data, res->data);
        if (mn_state == ESP_MN_STATE_DETECTING) {
            continue;
        }

        if (mn_state == ESP_MN_STATE_DETECTED) {
            esp_mn_results_t *mn_result = multinet->get_results(model_data);
            for (int i = 0; i < mn_result->num; ++i) {
                ESP_LOGI(TAG,
                         "TOP %d command_id=%d phrase_id=%d string=%s prob=%f",
                         i + 1,
                         mn_result->command_id[i],
                         mn_result->phrase_id[i],
                         mn_result->string,
                         mn_result->prob[i]);
            }

            if (mn_result->num > 0) {
                voice_dialog_cancel_free_recording();
                voice_dialog_handle_command(mn_result->command_id[0]);
            }
            if (s_afe_handle->reset_buffer != NULL) {
                s_afe_handle->reset_buffer(afe_data);
            }
            voice_dialog_continue_commands(multinet, model_data);
        } else if (mn_state == ESP_MN_STATE_TIMEOUT) {
            esp_mn_results_t *mn_result = multinet->get_results(model_data);
            ESP_LOGI(TAG, "Command timeout, string=%s", mn_result->string);
            if (s_free_record_has_voice && s_free_record_upload_bytes == 0) {
                s_free_record_upload_bytes = s_free_record_bytes;
            }
            if (s_free_record_has_voice) {
                voice_dialog_upload_recorded_speech();
            } else {
                voice_dialog_cancel_free_recording();
                voice_dialog_restart_wakeup(afe_data);
            }
        }

        if (s_free_record_speech_done && s_wakeup_active && !s_free_uploading) {
            TickType_t now = xTaskGetTickCount();
            TickType_t elapsed = now - s_free_record_speech_done_tick;
            if (elapsed >= pdMS_TO_TICKS(VOICE_DIALOG_LOCAL_MATCH_GRACE_MS)) {
                ESP_LOGI(TAG, "No local command matched recorded speech, uploading");
                voice_dialog_upload_recorded_speech();
            }
        }
    }

    multinet->destroy(model_data);
    esp_mn_commands_free();
    vTaskDelete(NULL);
}

esp_err_t voice_dialog_start(void)
{
    if (s_started) {
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Starting offline voice dialog");

    esp_err_t ret = esp_board_init(VOICE_DIALOG_SAMPLE_RATE,
                                   VOICE_DIALOG_CHANNELS,
                                   VOICE_DIALOG_BITS_PER_SAMPLE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_board_init failed: %s", esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGI(TAG, "Audio board initialized");

    ret = ws2812b_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "WS2812B init failed: %s", esp_err_to_name(ret));
    }

    int current_volume = 0;
    if (esp_audio_get_play_vol(&current_volume) == ESP_OK) {
        ESP_LOGI(TAG, "Current play volume: %d", current_volume);
    }
    ret = esp_audio_set_play_vol(VOICE_DIALOG_PLAY_VOLUME);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "Play volume set to %d", VOICE_DIALOG_PLAY_VOLUME);
    } else {
        ESP_LOGW(TAG, "Failed to set play volume: %s", esp_err_to_name(ret));
    }

    voice_dialog_play_tone(523, 100);

    s_models = esp_srmodel_init("model");
    if (s_models == NULL) {
        ESP_LOGE(TAG, "Failed to load SR models from model partition");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Loaded %d SR model(s)", s_models->num);
    for (int i = 0; i < s_models->num; ++i) {
        ESP_LOGI(TAG, "Model[%d]: %s", i, s_models->model_name[i]);
    }

    afe_config_t *afe_config = afe_config_init(esp_get_input_format(), s_models, AFE_TYPE_SR, AFE_MODE_LOW_COST);
    if (afe_config == NULL) {
        ESP_LOGE(TAG, "Failed to create AFE config");
        return ESP_FAIL;
    }

    s_afe_handle = esp_afe_handle_from_config(afe_config);
    if (s_afe_handle == NULL) {
        ESP_LOGE(TAG, "Failed to get AFE handle");
        afe_config_free(afe_config);
        return ESP_FAIL;
    }

    s_afe_data = s_afe_handle->create_from_config(afe_config);
    afe_config_free(afe_config);
    if (s_afe_data == NULL) {
        ESP_LOGE(TAG, "Failed to create AFE data");
        return ESP_FAIL;
    }

    s_task_running = true;
    BaseType_t detect_ok = xTaskCreatePinnedToCore(voice_detect_task,
                                                   "voice_detect",
                                                   VOICE_DIALOG_DETECT_STACK,
                                                   s_afe_data,
                                                   5,
                                                   NULL,
                                                   1);
    BaseType_t feed_ok = xTaskCreatePinnedToCore(voice_feed_task,
                                                 "voice_feed",
                                                 VOICE_DIALOG_FEED_STACK,
                                                 s_afe_data,
                                                 5,
                                                 NULL,
                                                 0);
    BaseType_t fall_alarm_ok = xTaskCreate(voice_fall_alarm_task,
                                           "fall_alarm",
                                           VOICE_DIALOG_FALL_ALARM_STACK,
                                           NULL,
                                           4,
                                           NULL);
    BaseType_t gas_alarm_ok = xTaskCreate(voice_gas_alarm_task,
                                          "gas_alarm",
                                          VOICE_DIALOG_GAS_ALARM_STACK,
                                          NULL,
                                          4,
                                          NULL);
    if (detect_ok != pdPASS || feed_ok != pdPASS || fall_alarm_ok != pdPASS || gas_alarm_ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create voice tasks");
        s_task_running = false;
        return ESP_ERR_NO_MEM;
    }

    s_started = true;
    ESP_LOGI(TAG, "Offline voice dialog started");
    return ESP_OK;
}
