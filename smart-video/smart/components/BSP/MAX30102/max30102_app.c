#include "max30102_app.h"
#include <inttypes.h>
#include <math.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_err.h"
#include "esp_log.h"
#include "max30102.h"
#include "myiic.h"
#include "sensor_bus.h"

#define MAX30102_TASK_DELAY_MS 20
#define MAX30102_PUBLISH_INTERVAL_MS 1000
#define MAX30102_MIN_SAMPLES 100
#define MAX30102_MIN_HEART_RATE 40
#define MAX30102_MAX_HEART_RATE 180
#define MAX30102_FINGER_THRESHOLD 15000U
#define MAX30102_PEAK_THRESHOLD_FACTOR 0.60f
#define MAX30102_PEAK_THRESHOLD_MIN 80.0f

static const char *TAG = "MAX30102";

static MAX30102_Data s_latest_data;
static SemaphoreHandle_t s_latest_data_mutex = NULL;
static uint32_t s_red_ring[MAX30102_WINDOW_SIZE];
static uint32_t s_ir_ring[MAX30102_WINDOW_SIZE];
static uint32_t s_red_window[MAX30102_WINDOW_SIZE];
static uint32_t s_ir_window[MAX30102_WINDOW_SIZE];
static float s_ir_filtered[MAX30102_WINDOW_SIZE];
static size_t s_ring_write_index = 0;
static size_t s_ring_count = 0;

static esp_err_t max30102_snapshot_init(void)
{
    if (s_latest_data_mutex != NULL)
    {
        return ESP_OK;
    }

    s_latest_data_mutex = xSemaphoreCreateMutex();
    return (s_latest_data_mutex != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

static void max30102_set_latest_data(const MAX30102_Data *data)
{
    if (data == NULL || s_latest_data_mutex == NULL)
    {
        return;
    }

    if (xSemaphoreTake(s_latest_data_mutex, portMAX_DELAY) == pdTRUE)
    {
        s_latest_data = *data;
        xSemaphoreGive(s_latest_data_mutex);
    }
}

static void max30102_get_latest_data_unlocked(MAX30102_Data *data)
{
    if (data == NULL || s_latest_data_mutex == NULL)
    {
        return;
    }

    if (xSemaphoreTake(s_latest_data_mutex, portMAX_DELAY) == pdTRUE)
    {
        *data = s_latest_data;
        xSemaphoreGive(s_latest_data_mutex);
    }
}

static void max30102_store_sample(const max30102_sample_t *sample)
{
    s_red_ring[s_ring_write_index] = sample->red;
    s_ir_ring[s_ring_write_index] = sample->ir;
    s_ring_write_index = (s_ring_write_index + 1) % MAX30102_WINDOW_SIZE;
    if (s_ring_count < MAX30102_WINDOW_SIZE)
    {
        ++s_ring_count;
    }
}

static size_t max30102_copy_window(void)
{
    size_t count = s_ring_count;
    if (count > MAX30102_WINDOW_SIZE)
    {
        count = MAX30102_WINDOW_SIZE;
    }

    size_t start_index = (s_ring_count == MAX30102_WINDOW_SIZE) ? s_ring_write_index : 0;
    for (size_t i = 0; i < count; ++i)
    {
        size_t src_index = (start_index + i) % MAX30102_WINDOW_SIZE;
        s_red_window[i] = s_red_ring[src_index];
        s_ir_window[i] = s_ir_ring[src_index];
    }
    return count;
}

static float max30102_compute_mean_u32(const uint32_t *buffer, size_t count)
{
    double sum = 0.0;
    for (size_t i = 0; i < count; ++i)
    {
        sum += buffer[i];
    }
    return (count == 0) ? 0.0f : (float)(sum / (double)count);
}

static float max30102_compute_rms_ac(const uint32_t *buffer, size_t count, float dc)
{
    double square_sum = 0.0;
    for (size_t i = 0; i < count; ++i)
    {
        double centered = (double)buffer[i] - (double)dc;
        square_sum += centered * centered;
    }
    if (count == 0)
    {
        return 0.0f;
    }
    return (float)sqrt(square_sum / (double)count);
}

static size_t max30102_detect_peaks(const float *buffer, size_t count, float threshold, size_t *peak_indices, size_t max_peaks)
{
    size_t peak_count = 0;
    size_t min_peak_distance = (MAX30102_SAMPLE_RATE_HZ * 60U) / MAX30102_MAX_HEART_RATE;
    if (min_peak_distance == 0)
    {
        min_peak_distance = 1;
    }

    for (size_t i = 1; i + 1 < count; ++i)
    {
        bool is_peak = buffer[i] > buffer[i - 1] &&
                       buffer[i] >= buffer[i + 1] &&
                       buffer[i] > threshold;
        if (!is_peak)
        {
            continue;
        }

        if (peak_count > 0)
        {
            size_t last_peak_index = peak_indices[peak_count - 1];
            if ((i - last_peak_index) < min_peak_distance)
            {
                if (buffer[i] > buffer[last_peak_index])
                {
                    peak_indices[peak_count - 1] = i;
                }
                continue;
            }
        }

        if (peak_count < max_peaks)
        {
            peak_indices[peak_count++] = i;
        }
    }

    return peak_count;
}

static void max30102_estimate_vitals(MAX30102_Data *data, size_t count)
{
    memset(data, 0, sizeof(*data));
    if (count < MAX30102_MIN_SAMPLES)
    {
        return;
    }

    float red_dc = max30102_compute_mean_u32(s_red_window, count);
    float ir_dc = max30102_compute_mean_u32(s_ir_window, count);

    data->red_dc = (uint32_t)red_dc;
    data->ir_dc = (uint32_t)ir_dc;
    data->finger_detected = ir_dc > MAX30102_FINGER_THRESHOLD;
    if (!data->finger_detected)
    {
        return;
    }

    for (size_t i = 0; i < count; ++i)
    {
        float centered = (float)s_ir_window[i] - ir_dc;
        if (i >= 3)
        {
            centered = ((float)s_ir_window[i] +
                        (float)s_ir_window[i - 1] +
                        (float)s_ir_window[i - 2] +
                        (float)s_ir_window[i - 3]) * 0.25f - ir_dc;
        }
        s_ir_filtered[i] = centered;
    }

    float red_ac = max30102_compute_rms_ac(s_red_window, count, red_dc);
    float ir_ac = max30102_compute_rms_ac(s_ir_window, count, ir_dc);

    float peak_threshold = ir_ac * MAX30102_PEAK_THRESHOLD_FACTOR;
    if (peak_threshold < MAX30102_PEAK_THRESHOLD_MIN)
    {
        peak_threshold = MAX30102_PEAK_THRESHOLD_MIN;
    }

    size_t peak_indices[16] = {0};
    size_t peak_count = max30102_detect_peaks(s_ir_filtered, count, peak_threshold, peak_indices, 16);
    if (peak_count >= 2)
    {
        float interval_sum = 0.0f;
        for (size_t i = 1; i < peak_count; ++i)
        {
            interval_sum += (float)(peak_indices[i] - peak_indices[i - 1]);
        }
        float average_interval = interval_sum / (float)(peak_count - 1);
        float heart_rate = 60.0f * (float)MAX30102_SAMPLE_RATE_HZ / average_interval;
        if (heart_rate >= MAX30102_MIN_HEART_RATE && heart_rate <= MAX30102_MAX_HEART_RATE)
        {
            data->heart_rate = (int32_t)lroundf(heart_rate);
            data->heart_rate_valid = true;
        }
    }

    if (red_dc > 0.0f && ir_dc > 0.0f && red_ac > 0.0f && ir_ac > 0.0f)
    {
        float ratio = (red_ac / red_dc) / (ir_ac / ir_dc);
        float spo2 = 110.0f - 25.0f * ratio;
        if (spo2 > 100.0f)
        {
            spo2 = 100.0f;
        }
        if (spo2 < 0.0f)
        {
            spo2 = 0.0f;
        }
        data->spO2 = (int32_t)lroundf(spo2);
        data->spO2_valid = data->spO2 >= 70 && data->spO2 <= 100;
    }
}

esp_err_t MAX30102_GetLatestData(MAX30102_Data *data)
{
    if (data == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_latest_data_mutex == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    max30102_get_latest_data_unlocked(data);
    return ESP_OK;
}

void MAX30102_Task_Run(void *arg)
{
    (void)arg;
    TickType_t last_publish_tick = 0;
    esp_err_t ret = ESP_OK;

    ret = max30102_snapshot_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to create MAX30102 snapshot lock: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    ret = MAX30102_Init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to init MAX30102: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "MAX30102 ready on I2C SDA=%d SCL=%d", MAX30102_I2C_SDA_GPIO, MAX30102_I2C_SCL_GPIO);

    while (1)
    {
        max30102_sample_t samples[8] = {0};
        size_t samples_read = 0;
        ret = MAX30102_ReadAvailableSamples(samples, 8, &samples_read);
        if (ret == ESP_OK)
        {
            for (size_t i = 0; i < samples_read; ++i)
            {
                max30102_store_sample(&samples[i]);
            }

            size_t window_count = max30102_copy_window();
            MAX30102_Data current_data;
            max30102_estimate_vitals(&current_data, window_count);
            max30102_set_latest_data(&current_data);

            if (window_count >= MAX30102_MIN_SAMPLES &&
                (xTaskGetTickCount() - last_publish_tick) >= pdMS_TO_TICKS(MAX30102_PUBLISH_INTERVAL_MS))
            {
                MAX30102_Data publish_data = {0};
                max30102_get_latest_data_unlocked(&publish_data);
                sensor_message_t message = {
                    .type = SENSOR_MESSAGE_MAX30102,
                    .timestamp_ms = xTaskGetTickCount() * portTICK_PERIOD_MS,
                    .data.max30102 = {
                        .red_dc = publish_data.red_dc,
                        .ir_dc = publish_data.ir_dc,
                        .heart_rate = publish_data.heart_rate,
                        .spO2 = publish_data.spO2,
                        .heart_rate_valid = publish_data.heart_rate_valid,
                        .spO2_valid = publish_data.spO2_valid,
                        .finger_detected = publish_data.finger_detected,
                    },
                };
                esp_err_t publish_ret = SensorBus_Publish(&message);
                if (publish_ret != ESP_OK)
                {
                    ESP_LOGE(TAG, "Failed to publish MAX30102 data: %s", esp_err_to_name(publish_ret));
                }
                last_publish_tick = xTaskGetTickCount();
            }
        }
        else if (ret != ESP_ERR_NOT_FOUND)
        {
            ESP_LOGE(TAG, "Failed to read MAX30102: %s", esp_err_to_name(ret));
        }

        vTaskDelay(pdMS_TO_TICKS(MAX30102_TASK_DELAY_MS));
    }
}
