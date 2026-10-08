#include "atgm336h.h"

#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "board_pins.h"
#include "sensor_bus.h"

#define ATGM336H_RX_BUFFER_SIZE 256

static const char *TAG = "ATGM336H";
static bool s_uart_initialized = false;
static portMUX_TYPE s_location_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_location_timestamp_ms = 0;

char rxdatabufer = '\0';
uint16_t point1 = 0;
_SaveData Save_Data = {0};
LatitudeAndLongitude_s g_LatAndLongData = {0};
bool gps_data_valid = false;

static void atgm336h_copy_field(char *dest, size_t dest_size, const char *src)
{
    if (dest == NULL || dest_size == 0)
    {
        return;
    }

    if (src == NULL)
    {
        dest[0] = '\0';
        return;
    }

    size_t len = strnlen(src, dest_size - 1);
    memcpy(dest, src, len);
    dest[len] = '\0';
}

static bool atgm336h_parse_coordinate(const char *field, int degree_digits, float *value_out)
{
    if (field == NULL || value_out == NULL || field[0] == '\0')
    {
        return false;
    }

    char *end_ptr = NULL;
    float raw_value = strtof(field, &end_ptr);
    if (end_ptr == field)
    {
        return false;
    }

    int degrees = (int)(raw_value / 100.0f);
    if (degree_digits == 2)
    {
        degrees = (int)(raw_value / 100.0f);
    }
    else if (degree_digits == 3)
    {
        degrees = (int)(raw_value / 100.0f);
    }

    float minutes = raw_value - (float)(degrees * 100);
    *value_out = (float)degrees + minutes / 60.0f;
    return true;
}

static void atgm336h_publish_latest(void)
{
    atgm336h_location_t location = {0};
    if (!Save_Data.isParseData || !ATGM336H_GetLatestLocation(&location))
    {
        return;
    }

    sensor_message_t message = {
        .type = SENSOR_MESSAGE_ATGM336H,
        .timestamp_ms = location.timestamp_ms,
        .data.atgm336h = {
            .latitude = location.latitude,
            .longitude = location.longitude,
            .north_south = location.north_south,
            .east_west = location.east_west,
            .valid = true,
        },
    };
    memcpy(message.data.atgm336h.utc_time, Save_Data.UTCTime, sizeof(message.data.atgm336h.utc_time));

    esp_err_t ret = SensorBus_Publish(&message);
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE)
    {
        ESP_LOGE(TAG, "Failed to publish GPS data: %s", esp_err_to_name(ret));
    }
}

static bool atgm336h_process_sentence(const char *sentence)
{
    if (sentence == NULL)
    {
        return false;
    }

    if (strncmp(sentence, "$GPRMC", 6) != 0 && strncmp(sentence, "$GNRMC", 6) != 0)
    {
        return false;
    }

    memset(Save_Data.GPS_Buffer, 0, sizeof(Save_Data.GPS_Buffer));
    atgm336h_copy_field(Save_Data.GPS_Buffer, sizeof(Save_Data.GPS_Buffer), sentence);
    Save_Data.isGetData = true;
    point1 = (uint16_t)strnlen(sentence, GPS_Buffer_Length - 1);
    return true;
}

esp_err_t ATGM336H_Init(void)
{
    if (s_uart_initialized)
    {
        return ESP_OK;
    }

    uart_config_t uart_config = {
        .baud_rate = BSP_ATGM336H_UART_BAUD_RATE,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk = UART_SCLK_DEFAULT,
    };

    esp_err_t ret = uart_param_config(BSP_ATGM336H_UART_PORT, &uart_config);
    if (ret != ESP_OK)
    {
        return ret;
    }

    ret = uart_set_pin(BSP_ATGM336H_UART_PORT,
                       BSP_ATGM336H_UART_TX_GPIO,
                       BSP_ATGM336H_UART_RX_GPIO,
                       UART_PIN_NO_CHANGE,
                       UART_PIN_NO_CHANGE);
    if (ret != ESP_OK)
    {
        return ret;
    }

    ret = uart_driver_install(BSP_ATGM336H_UART_PORT, ATGM336H_RX_BUFFER_SIZE, 0, 0, NULL, 0);
    if (ret == ESP_ERR_INVALID_STATE)
    {
        ret = ESP_OK;
    }
    if (ret != ESP_OK)
    {
        return ret;
    }

    s_uart_initialized = true;
    return ESP_OK;
}

void atgm336h_init(void)
{
    esp_err_t ret = ATGM336H_Init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to init GPS UART: %s", esp_err_to_name(ret));
    }
}

void clrStruct(void)
{
    portENTER_CRITICAL(&s_location_lock);
    memset(&Save_Data, 0, sizeof(Save_Data));
    memset(&g_LatAndLongData, 0, sizeof(g_LatAndLongData));
    gps_data_valid = false;
    s_location_timestamp_ms = 0;
    portEXIT_CRITICAL(&s_location_lock);
    point1 = 0;
}

void parseGpsBuffer(void)
{
    if (!Save_Data.isGetData)
    {
        return;
    }

    Save_Data.isGetData = false;
    Save_Data.isParseData = false;
    Save_Data.isUsefull = false;
    gps_data_valid = false;

    char sentence[GPS_Buffer_Length] = {0};
    atgm336h_copy_field(sentence, sizeof(sentence), Save_Data.GPS_Buffer);

    char *context = NULL;
    char *token = strtok_r(sentence, ",", &context);
    int field_index = 0;
    char status = '\0';

    while (token != NULL)
    {
        switch (field_index)
        {
            case 1:
                atgm336h_copy_field(Save_Data.UTCTime, sizeof(Save_Data.UTCTime), token);
                break;
            case 2:
                status = token[0];
                Save_Data.isUsefull = (status == 'A');
                break;
            case 3:
                atgm336h_copy_field(Save_Data.latitude, sizeof(Save_Data.latitude), token);
                break;
            case 4:
                atgm336h_copy_field(Save_Data.N_S, sizeof(Save_Data.N_S), token);
                break;
            case 5:
                atgm336h_copy_field(Save_Data.longitude, sizeof(Save_Data.longitude), token);
                break;
            case 6:
                atgm336h_copy_field(Save_Data.E_W, sizeof(Save_Data.E_W), token);
                break;
            default:
                break;
        }

        token = strtok_r(NULL, ",", &context);
        ++field_index;
    }

    Save_Data.isParseData = true;
    if (!Save_Data.isUsefull)
    {
        return;
    }

    float latitude = 0.0f;
    float longitude = 0.0f;
    bool latitude_ok = atgm336h_parse_coordinate(Save_Data.latitude, 2, &latitude);
    bool longitude_ok = atgm336h_parse_coordinate(Save_Data.longitude, 3, &longitude);
    if (!latitude_ok || !longitude_ok)
    {
        return;
    }

    if (Save_Data.N_S[0] == 'S')
    {
        latitude = -latitude;
    }
    if (Save_Data.E_W[0] == 'W')
    {
        longitude = -longitude;
    }

    uint32_t timestamp_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;

    portENTER_CRITICAL(&s_location_lock);
    g_LatAndLongData.latitude = latitude;
    g_LatAndLongData.longitude = longitude;
    g_LatAndLongData.N_S = Save_Data.N_S[0];
    g_LatAndLongData.E_W = Save_Data.E_W[0];
    gps_data_valid = true;
    s_location_timestamp_ms = timestamp_ms;
    portEXIT_CRITICAL(&s_location_lock);
}

bool ATGM336H_GetLatestLocation(atgm336h_location_t *location)
{
    if (location == NULL)
    {
        return false;
    }

    portENTER_CRITICAL(&s_location_lock);
    bool valid = gps_data_valid;
    if (valid)
    {
        location->latitude = g_LatAndLongData.latitude;
        location->longitude = g_LatAndLongData.longitude;
        location->north_south = g_LatAndLongData.N_S;
        location->east_west = g_LatAndLongData.E_W;
        location->timestamp_ms = s_location_timestamp_ms;
    }
    portEXIT_CRITICAL(&s_location_lock);

    return valid;
}

void ATGM336H_Task_Run(void *arg)
{
    (void)arg;

    esp_err_t ret = ATGM336H_Init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to init ATGM336H: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    clrStruct();

    uint8_t rx_buffer[32] = {0};
    char sentence_buffer[GPS_Buffer_Length] = {0};
    size_t sentence_length = 0;

    while (1)
    {
        int bytes_read = uart_read_bytes(BSP_ATGM336H_UART_PORT,
                                         rx_buffer,
                                         sizeof(rx_buffer),
                                         pdMS_TO_TICKS(200));
        if (bytes_read <= 0)
        {
            continue;
        }

        for (int i = 0; i < bytes_read; ++i)
        {
            char ch = (char)rx_buffer[i];
            rxdatabufer = ch;

            if (ch == '$')
            {
                sentence_buffer[0] = ch;
                sentence_length = 1;
                continue;
            }

            if (sentence_length == 0)
            {
                continue;
            }

            if (sentence_length < (sizeof(sentence_buffer) - 1))
            {
                sentence_buffer[sentence_length++] = ch;
            }

            if (ch == '\n')
            {
                sentence_buffer[sentence_length] = '\0';
                if (atgm336h_process_sentence(sentence_buffer))
                {
                    parseGpsBuffer();
                    atgm336h_publish_latest();
                }
                sentence_length = 0;
            }
            else if (sentence_length >= (sizeof(sentence_buffer) - 1))
            {
                sentence_length = 0;
            }
        }
    }
}
