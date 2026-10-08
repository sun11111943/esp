#include "mpu6050.h"

#include <inttypes.h>
#include <math.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "board_pins.h"
#include "sensor_bus.h"
#include "i2cdev.h"
#include "../../../managed_components/esp-idf-lib__mpu6050/mpu6050.h"

static const char *TAG = "MPU6050";

static mpu6050_dev_t s_mpu6050_dev;
static SemaphoreHandle_t s_latest_data_mutex = NULL;
static MPU6050_Data s_latest_data;
static bool s_i2cdev_initialized = false;
static bool s_sensor_initialized = false;
static bool s_latest_data_valid = false;
static bool s_previous_sample_valid = false;
static mpu6050_acceleration_t s_previous_accel = {0};
static float s_previous_magnitude_g = 0.0f;
static uint8_t s_shake_hold_counter = 0;
static TickType_t s_last_glitch_log_tick = 0;

static esp_err_t mpu6050_snapshot_init(void)
{
    if (s_latest_data_mutex != NULL)
    {
        return ESP_OK;
    }

    s_latest_data_mutex = xSemaphoreCreateMutex();
    return (s_latest_data_mutex != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

static void mpu6050_set_latest_data(const MPU6050_Data *data)
{
    if (data == NULL || s_latest_data_mutex == NULL)
    {
        return;
    }

    if (xSemaphoreTake(s_latest_data_mutex, portMAX_DELAY) == pdTRUE)
    {
        s_latest_data = *data;
        s_latest_data_valid = true;
        xSemaphoreGive(s_latest_data_mutex);
    }
}

static float mpu6050_compute_magnitude_g(const mpu6050_acceleration_t *accel)
{
    if (accel == NULL)
    {
        return 0.0f;
    }

    return sqrtf((accel->x * accel->x) + (accel->y * accel->y) + (accel->z * accel->z));
}

static bool mpu6050_is_glitch_sample(const mpu6050_rotation_t *gyro,
                                     float magnitude_g)
{
    if (gyro == NULL || !s_previous_sample_valid)
    {
        return false;
    }

    float gyro_activity_dps = fabsf(gyro->x) + fabsf(gyro->y) + fabsf(gyro->z);
    float magnitude_delta_g = fabsf(magnitude_g - s_previous_magnitude_g);
    bool magnitude_out_of_range = (magnitude_g < BSP_MPU6050_MIN_VALID_MAGNITUDE_G) ||
                                  (magnitude_g > BSP_MPU6050_MAX_VALID_MAGNITUDE_G);
    bool sudden_jump_without_rotation = (magnitude_delta_g >= BSP_MPU6050_GLITCH_MAGNITUDE_JUMP_G) &&
                                        (gyro_activity_dps <= BSP_MPU6050_GLITCH_GYRO_ACTIVITY_DPS);

    if (!(magnitude_out_of_range || sudden_jump_without_rotation))
    {
        return false;
    }

    TickType_t now = xTaskGetTickCount();
    if ((now - s_last_glitch_log_tick) >= pdMS_TO_TICKS(5000))
    {
        ESP_LOGW(TAG,
                 "Filtered suspicious sample: |a|=%.3f g, prev=%.3f g, gyro_sum=%.3f dps",
                 magnitude_g,
                 s_previous_magnitude_g,
                 gyro_activity_dps);
        s_last_glitch_log_tick = now;
    }

    return true;
}

static bool mpu6050_compute_shake_flag(const mpu6050_acceleration_t *accel,
                                       const mpu6050_rotation_t *gyro,
                                       float *magnitude_g,
                                       float *delta_g)
{
    if (accel == NULL || gyro == NULL || magnitude_g == NULL || delta_g == NULL)
    {
        return false;
    }

    *magnitude_g = mpu6050_compute_magnitude_g(accel);

    if (!s_previous_sample_valid)
    {
        s_previous_accel = *accel;
        s_previous_magnitude_g = *magnitude_g;
        s_previous_sample_valid = true;
        *delta_g = 0.0f;
        s_shake_hold_counter = 0;
        return false;
    }

    if (mpu6050_is_glitch_sample(gyro, *magnitude_g))
    {
        *delta_g = 0.0f;
        return s_shake_hold_counter > 0;
    }

    float delta_x = fabsf(accel->x - s_previous_accel.x);
    float delta_y = fabsf(accel->y - s_previous_accel.y);
    float delta_z = fabsf(accel->z - s_previous_accel.z);
    float vector_delta_g = delta_x + delta_y + delta_z;
    float magnitude_delta_g = fabsf(*magnitude_g - s_previous_magnitude_g);
    bool instant_shake = (vector_delta_g >= BSP_MPU6050_SHAKE_DELTA_THRESHOLD_G) ||
                         (magnitude_delta_g >= BSP_MPU6050_SHAKE_MAGNITUDE_DELTA_G);

    *delta_g = vector_delta_g;

    s_previous_accel = *accel;
    s_previous_magnitude_g = *magnitude_g;

    if (instant_shake)
    {
        s_shake_hold_counter = BSP_MPU6050_SHAKE_HOLD_SAMPLES;
    }
    else if (s_shake_hold_counter > 0)
    {
        --s_shake_hold_counter;
    }

    return s_shake_hold_counter > 0;
}

static void mpu6050_reset_runtime_state(void)
{
    memset(&s_latest_data, 0, sizeof(s_latest_data));
    s_latest_data_valid = false;
    s_previous_sample_valid = false;
    memset(&s_previous_accel, 0, sizeof(s_previous_accel));
    s_previous_magnitude_g = 0.0f;
    s_shake_hold_counter = 0;
    s_last_glitch_log_tick = 0;
}

static void mpu6050_cleanup_device(void)
{
    (void)mpu6050_free_desc(&s_mpu6050_dev);
    memset(&s_mpu6050_dev, 0, sizeof(s_mpu6050_dev));
    s_sensor_initialized = false;
}

esp_err_t MPU6050_Init(void)
{
    if (s_sensor_initialized)
    {
        return ESP_OK;
    }

    esp_err_t ret = mpu6050_snapshot_init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    if (!s_i2cdev_initialized)
    {
        ret = i2cdev_init();
        if (ret != ESP_OK)
        {
            return ret;
        }
        s_i2cdev_initialized = true;
    }

    memset(&s_mpu6050_dev, 0, sizeof(s_mpu6050_dev));

    ret = mpu6050_init_desc(&s_mpu6050_dev,
                            BSP_MPU6050_I2C_ADDRESS,
                            BSP_MPU6050_I2C_PORT,
                            BSP_MPU6050_I2C_SDA_GPIO,
                            BSP_MPU6050_I2C_SCL_GPIO);
    if (ret != ESP_OK)
    {
        return ret;
    }

    s_mpu6050_dev.i2c_dev.cfg.master.clk_speed = 100000;
    s_mpu6050_dev.i2c_dev.cfg.sda_pullup_en = true;
    s_mpu6050_dev.i2c_dev.cfg.scl_pullup_en = true;

    ESP_LOGI(TAG, "Probing MPU6050 at 0x%02X on I2C%d (SDA=%d, SCL=%d)...",
             BSP_MPU6050_I2C_ADDRESS, BSP_MPU6050_I2C_PORT,
             BSP_MPU6050_I2C_SDA_GPIO, BSP_MPU6050_I2C_SCL_GPIO);

    int probe_retries = 5;
    for (int i = 0; i < probe_retries; i++)
    {
        ret = i2c_dev_probe(&s_mpu6050_dev.i2c_dev, I2C_DEV_WRITE);
        if (ret == ESP_OK)
        {
            break;
        }
        ESP_LOGW(TAG, "MPU6050 probe attempt %d/%d failed: %s",
                 i + 1, probe_retries, esp_err_to_name(ret));
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "MPU6050 not found on I2C%d addr=0x%02X SDA=%d SCL=%d. Check wiring!",
                 BSP_MPU6050_I2C_PORT, BSP_MPU6050_I2C_ADDRESS,
                 BSP_MPU6050_I2C_SDA_GPIO, BSP_MPU6050_I2C_SCL_GPIO);
        mpu6050_cleanup_device();
        return ret;
    }

    ret = mpu6050_init(&s_mpu6050_dev);
    if (ret != ESP_OK)
    {
        mpu6050_cleanup_device();
        return ret;
    }

    ret = mpu6050_set_full_scale_accel_range(&s_mpu6050_dev, MPU6050_ACCEL_RANGE_2);
    if (ret != ESP_OK)
    {
        mpu6050_cleanup_device();
        return ret;
    }

    ret = mpu6050_set_full_scale_gyro_range(&s_mpu6050_dev, MPU6050_GYRO_RANGE_250);
    if (ret != ESP_OK)
    {
        mpu6050_cleanup_device();
        return ret;
    }

    ret = mpu6050_set_dlpf_mode(&s_mpu6050_dev, MPU6050_DLPF_2);
    if (ret != ESP_OK)
    {
        mpu6050_cleanup_device();
        return ret;
    }

    (void)mpu6050_set_motion_detection_threshold(&s_mpu6050_dev, 12);
    (void)mpu6050_set_motion_detection_duration(&s_mpu6050_dev, 2);

    uint8_t device_id = 0;
    (void)mpu6050_get_device_id(&s_mpu6050_dev, &device_id);

    mpu6050_reset_runtime_state();
    s_sensor_initialized = true;

    ESP_LOGI(TAG,
             "MPU6050 ready on I2C%d SDA=%d SCL=%d ADDR=0x%02X FREQ=%" PRIu32 " WHOAMI=0x%02X",
             BSP_MPU6050_I2C_PORT,
             BSP_MPU6050_I2C_SDA_GPIO,
             BSP_MPU6050_I2C_SCL_GPIO,
             BSP_MPU6050_I2C_ADDRESS,
             (uint32_t)BSP_MPU6050_I2C_FREQ_HZ,
             device_id);
    return ESP_OK;
}

esp_err_t MPU6050_ReadData(MPU6050_Data *data)
{
    if (data == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_sensor_initialized)
    {
        return ESP_ERR_INVALID_STATE;
    }

    float temperature_c = 0.0f;
    mpu6050_acceleration_t accel = {0};
    mpu6050_rotation_t gyro = {0};
    uint8_t motion_status = 0;

    esp_err_t ret = mpu6050_get_temperature(&s_mpu6050_dev, &temperature_c);
    if (ret != ESP_OK)
    {
        return ret;
    }

    ret = mpu6050_get_motion(&s_mpu6050_dev, &accel, &gyro);
    if (ret != ESP_OK)
    {
        return ret;
    }

    (void)mpu6050_get_motion_status(&s_mpu6050_dev, &motion_status);

    float magnitude_g = 0.0f;
    float delta_g = 0.0f;
    bool shake_detected = mpu6050_compute_shake_flag(&accel, &gyro, &magnitude_g, &delta_g);

    memset(data, 0, sizeof(*data));
    data->accel_x_g = accel.x;
    data->accel_y_g = accel.y;
    data->accel_z_g = accel.z;
    data->gyro_x_dps = gyro.x;
    data->gyro_y_dps = gyro.y;
    data->gyro_z_dps = gyro.z;
    data->temperature_c = temperature_c;
    data->accel_magnitude_g = magnitude_g;
    data->shake_delta_g = delta_g;
    data->shake_detected = shake_detected;
    data->motion_status = motion_status;

    mpu6050_set_latest_data(data);
    return ESP_OK;
}

esp_err_t MPU6050_GetLatestData(MPU6050_Data *data)
{
    if (data == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_latest_data_mutex == NULL || !s_latest_data_valid)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(s_latest_data_mutex, portMAX_DELAY) != pdTRUE)
    {
        return ESP_ERR_TIMEOUT;
    }

    *data = s_latest_data;
    xSemaphoreGive(s_latest_data_mutex);
    return ESP_OK;
}

void MPU6050_Task_Run(void *arg)
{
    (void)arg;
    TickType_t last_publish_tick = 0;

    while (1)
    {
        esp_err_t ret = MPU6050_Init();
        if (ret == ESP_OK)
        {
            break;
        }

        ESP_LOGE(TAG, "Failed to init MPU6050: %s", esp_err_to_name(ret));
        vTaskDelay(pdMS_TO_TICKS(BSP_MPU6050_RETRY_DELAY_MS));
    }

    while (1)
    {
        MPU6050_Data data = {0};
        esp_err_t ret = MPU6050_ReadData(&data);
        if (ret == ESP_OK)
        {
            TickType_t now = xTaskGetTickCount();
            if ((now - last_publish_tick) >= pdMS_TO_TICKS(BSP_MPU6050_PUBLISH_INTERVAL_MS))
            {
                sensor_message_t message = {
                    .type = SENSOR_MESSAGE_MPU6050,
                    .timestamp_ms = now * portTICK_PERIOD_MS,
                    .data.mpu6050 = {
                        .accel_x_g = data.accel_x_g,
                        .accel_y_g = data.accel_y_g,
                        .accel_z_g = data.accel_z_g,
                        .gyro_x_dps = data.gyro_x_dps,
                        .gyro_y_dps = data.gyro_y_dps,
                        .gyro_z_dps = data.gyro_z_dps,
                        .shake_detected = data.shake_detected,
                        .motion_status = data.motion_status,
                    },
                };
                esp_err_t publish_ret = SensorBus_Publish(&message);
                if (publish_ret != ESP_OK)
                {
                    ESP_LOGE(TAG, "Failed to publish MPU6050 data: %s", esp_err_to_name(publish_ret));
                }
                last_publish_tick = now;
            }
        }
        else
        {
            ESP_LOGE(TAG, "Failed to read MPU6050: %s", esp_err_to_name(ret));
        }

        vTaskDelay(pdMS_TO_TICKS(BSP_MPU6050_TASK_DELAY_MS));
    }
}
