#include "oled_ssd1306.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "myiic.h"

#define OLED_CONTROL_BYTE_COMMAND 0x00
#define OLED_CONTROL_BYTE_DATA 0x40
#define OLED_PAGE_COUNT (OLED_SSD1306_HEIGHT / 8)
#define OLED_CHAR_WIDTH 6

typedef struct
{
    bool dht11_valid;
    float temperature_c;
    float humidity_percent;

    bool mq2_valid;
    int mq2_raw;
    bool shake_valid;
    bool shake_detected;
    bool presence_valid;
    bool presence_detected;

    bool finger_detected;
    bool heart_rate_valid;
    bool spO2_valid;
    int32_t heart_rate;
    int32_t spO2;

    bool gps_valid;
    float latitude;
    float longitude;
    char north_south;
    char east_west;
} sensor_display_state_t;

static uint8_t s_oled_buffer[OLED_SSD1306_WIDTH * OLED_PAGE_COUNT];
static bool s_oled_initialized = false;
static sensor_display_state_t s_display_state;
static SemaphoreHandle_t s_display_state_mutex = NULL;

static bool oled_ssd1306_display_state_snapshot(sensor_display_state_t *snapshot)
{
    if (snapshot == NULL || s_display_state_mutex == NULL)
    {
        return false;
    }

    if (xSemaphoreTake(s_display_state_mutex, portMAX_DELAY) != pdTRUE)
    {
        return false;
    }

    *snapshot = s_display_state;
    xSemaphoreGive(s_display_state_mutex);
    return true;
}

static const uint8_t *oled_ssd1306_get_glyph(char character)
{
    static const uint8_t blank[5] = {0x00, 0x00, 0x00, 0x00, 0x00};

    switch (character)
    {
        case ' ':
            return blank;
        case '%':
        {
            static const uint8_t glyph[5] = {0x62, 0x64, 0x08, 0x13, 0x23};
            return glyph;
        }
        case '.':
        {
            static const uint8_t glyph[5] = {0x00, 0x60, 0x60, 0x00, 0x00};
            return glyph;
        }
        case ':':
        {
            static const uint8_t glyph[5] = {0x00, 0x36, 0x36, 0x00, 0x00};
            return glyph;
        }
        case '-':
        {
            static const uint8_t glyph[5] = {0x08, 0x08, 0x08, 0x08, 0x08};
            return glyph;
        }
        case '0':
        {
            static const uint8_t glyph[5] = {0x3E, 0x51, 0x49, 0x45, 0x3E};
            return glyph;
        }
        case '1':
        {
            static const uint8_t glyph[5] = {0x00, 0x42, 0x7F, 0x40, 0x00};
            return glyph;
        }
        case '2':
        {
            static const uint8_t glyph[5] = {0x42, 0x61, 0x51, 0x49, 0x46};
            return glyph;
        }
        case '3':
        {
            static const uint8_t glyph[5] = {0x21, 0x41, 0x45, 0x4B, 0x31};
            return glyph;
        }
        case '4':
        {
            static const uint8_t glyph[5] = {0x18, 0x14, 0x12, 0x7F, 0x10};
            return glyph;
        }
        case '5':
        {
            static const uint8_t glyph[5] = {0x27, 0x45, 0x45, 0x45, 0x39};
            return glyph;
        }
        case '6':
        {
            static const uint8_t glyph[5] = {0x3C, 0x4A, 0x49, 0x49, 0x30};
            return glyph;
        }
        case '7':
        {
            static const uint8_t glyph[5] = {0x01, 0x71, 0x09, 0x05, 0x03};
            return glyph;
        }
        case '8':
        {
            static const uint8_t glyph[5] = {0x36, 0x49, 0x49, 0x49, 0x36};
            return glyph;
        }
        case '9':
        {
            static const uint8_t glyph[5] = {0x06, 0x49, 0x49, 0x29, 0x1E};
            return glyph;
        }
        case 'B':
        {
            static const uint8_t glyph[5] = {0x7F, 0x49, 0x49, 0x49, 0x36};
            return glyph;
        }
        case 'C':
        {
            static const uint8_t glyph[5] = {0x3E, 0x41, 0x41, 0x41, 0x22};
            return glyph;
        }
        case 'E':
        {
            static const uint8_t glyph[5] = {0x7F, 0x49, 0x49, 0x49, 0x41};
            return glyph;
        }
        case 'H':
        {
            static const uint8_t glyph[5] = {0x7F, 0x08, 0x08, 0x08, 0x7F};
            return glyph;
        }
        case 'M':
        {
            static const uint8_t glyph[5] = {0x7F, 0x02, 0x0C, 0x02, 0x7F};
            return glyph;
        }
        case 'N':
        {
            static const uint8_t glyph[5] = {0x7F, 0x04, 0x08, 0x10, 0x7F};
            return glyph;
        }
        case 'O':
        {
            static const uint8_t glyph[5] = {0x3E, 0x41, 0x41, 0x41, 0x3E};
            return glyph;
        }
        case 'P':
        {
            static const uint8_t glyph[5] = {0x7F, 0x09, 0x09, 0x09, 0x06};
            return glyph;
        }
        case 'Q':
        {
            static const uint8_t glyph[5] = {0x3E, 0x41, 0x51, 0x21, 0x5E};
            return glyph;
        }
        case 'R':
        {
            static const uint8_t glyph[5] = {0x7F, 0x09, 0x19, 0x29, 0x46};
            return glyph;
        }
        case 'S':
        {
            static const uint8_t glyph[5] = {0x46, 0x49, 0x49, 0x49, 0x31};
            return glyph;
        }
        case 'T':
        {
            static const uint8_t glyph[5] = {0x01, 0x01, 0x7F, 0x01, 0x01};
            return glyph;
        }
        default:
            return blank;
    }
}

static esp_err_t oled_ssd1306_write_command(uint8_t command)
{
    uint8_t buffer[2] = {OLED_CONTROL_BYTE_COMMAND, command};
    return OLED_IIC_Write(buffer, sizeof(buffer));
}

static esp_err_t oled_ssd1306_write_data(const uint8_t *data, size_t length)
{
    if (data == NULL || length == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t buffer[17] = {0};
    buffer[0] = OLED_CONTROL_BYTE_DATA;

    size_t offset = 0;
    while (offset < length)
    {
        size_t chunk_size = length - offset;
        if (chunk_size > 16)
        {
            chunk_size = 16;
        }

        memcpy(&buffer[1], &data[offset], chunk_size);
        esp_err_t ret = OLED_IIC_Write(buffer, chunk_size + 1);
        if (ret != ESP_OK)
        {
            return ret;
        }

        offset += chunk_size;
    }

    return ESP_OK;
}

esp_err_t OLED_SSD1306_Init(void)
{
    if (s_oled_initialized)
    {
        return ESP_OK;
    }

    esp_err_t ret = OLED_IIC_Init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    const uint8_t init_sequence[] = {
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40,
        0x8D, 0x14, 0x20, 0x00, 0xA1, 0xC8, 0xDA, 0x12,
        0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6,
        0x2E, 0xAF
    };

    for (size_t i = 0; i < sizeof(init_sequence); ++i)
    {
        ret = oled_ssd1306_write_command(init_sequence[i]);
        if (ret != ESP_OK)
        {
            return ret;
        }
    }

    OLED_SSD1306_Clear();
    ret = OLED_SSD1306_Update();
    if (ret != ESP_OK)
    {
        return ret;
    }

    s_oled_initialized = true;
    return ESP_OK;
}

esp_err_t OLED_SSD1306_DisplayStateInit(void)
{
    if (s_display_state_mutex != NULL)
    {
        return ESP_OK;
    }

    s_display_state_mutex = xSemaphoreCreateMutex();
    return (s_display_state_mutex != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

void OLED_SSD1306_HandleSensorMessage(const sensor_message_t *message)
{
    if (message == NULL || s_display_state_mutex == NULL)
    {
        return;
    }

    if (xSemaphoreTake(s_display_state_mutex, portMAX_DELAY) != pdTRUE)
    {
        return;
    }

    switch (message->type)
    {
        case SENSOR_MESSAGE_DHT11:
            s_display_state.dht11_valid = true;
            s_display_state.temperature_c = message->data.dht11.temperature_c;
            s_display_state.humidity_percent = message->data.dht11.humidity_percent;
            break;

        case SENSOR_MESSAGE_MQ2:
            s_display_state.mq2_valid = true;
            s_display_state.mq2_raw = message->data.mq2.raw_smoke;
            break;

        case SENSOR_MESSAGE_MPU6050:
            s_display_state.shake_valid = true;
            s_display_state.shake_detected = message->data.mpu6050.shake_detected;
            break;

        case SENSOR_MESSAGE_LD2410B:
            s_display_state.presence_valid = true;
            s_display_state.presence_detected = message->data.ld2410b.presence_detected;
            break;

        case SENSOR_MESSAGE_MAX30102:
            s_display_state.finger_detected = message->data.max30102.finger_detected;
            s_display_state.heart_rate_valid = message->data.max30102.heart_rate_valid;
            s_display_state.spO2_valid = message->data.max30102.spO2_valid;
            s_display_state.heart_rate = message->data.max30102.heart_rate;
            s_display_state.spO2 = message->data.max30102.spO2;
            break;

        case SENSOR_MESSAGE_ATGM336H:
            s_display_state.gps_valid = message->data.atgm336h.valid;
            s_display_state.latitude = message->data.atgm336h.latitude;
            s_display_state.longitude = message->data.atgm336h.longitude;
            s_display_state.north_south = message->data.atgm336h.north_south;
            s_display_state.east_west = message->data.atgm336h.east_west;
            break;

        default:
            break;
    }

    xSemaphoreGive(s_display_state_mutex);
}

void OLED_SSD1306_Task_Run(void *arg)
{
    (void)arg;

    esp_err_t ret = OLED_SSD1306_DisplayStateInit();
    if (ret != ESP_OK)
    {
        ESP_LOGE("OLED", "Failed to init display state: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    ret = OLED_SSD1306_Init();
    if (ret != ESP_OK)
    {
        ESP_LOGE("OLED", "Failed to init SSD1306: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    while (1)
    {
        sensor_display_state_t snapshot = {0};
        char line1[22] = {0};
        char line2[22] = {0};
        char line3[22] = {0};
        char line4[22] = {0};

        if (oled_ssd1306_display_state_snapshot(&snapshot))
        {
            if (snapshot.dht11_valid)
            {
                snprintf(line1, sizeof(line1), "T:%.1fC H:%.0f%%",
                         snapshot.temperature_c,
                         snapshot.humidity_percent);
            }
            else
            {
                snprintf(line1, sizeof(line1), "T:--.-C H:--%%");
            }

            if (snapshot.mq2_valid)
            {
                snprintf(line2, sizeof(line2), "MQ2:%d SH:%d P:%d",
                         snapshot.mq2_raw,
                         snapshot.shake_valid ? (snapshot.shake_detected ? 1 : 0) : 0,
                         snapshot.presence_valid ? (snapshot.presence_detected ? 1 : 0) : 0);
            }
            else
            {
                snprintf(line2, sizeof(line2), "MQ2:---- SH:%d P:%d",
                         snapshot.shake_valid ? (snapshot.shake_detected ? 1 : 0) : 0,
                         snapshot.presence_valid ? (snapshot.presence_detected ? 1 : 0) : 0);
            }

            if (snapshot.finger_detected && snapshot.heart_rate_valid)
            {
                if (snapshot.spO2_valid)
                {
                    snprintf(line3, sizeof(line3), "HR:%" PRId32 " BPM SPO2:%" PRId32 "%%",
                             snapshot.heart_rate,
                             snapshot.spO2);
                }
                else
                {
                    snprintf(line3, sizeof(line3), "HR:%" PRId32 " BPM SPO2:--%%", snapshot.heart_rate);
                }
            }
            else
            {
                snprintf(line3, sizeof(line3), "HR:-- BPM SPO2:--%%");
            }

            if (snapshot.gps_valid)
            {
                snprintf(line4, sizeof(line4), "%c%.4f %c%.4f",
                         snapshot.north_south,
                         snapshot.latitude,
                         snapshot.east_west,
                         snapshot.longitude);
            }
            else
            {
                snprintf(line4, sizeof(line4), "N--.---- E---.----");
            }

            OLED_SSD1306_Clear();
            OLED_SSD1306_DrawString(0, 0, line1);
            OLED_SSD1306_DrawString(0, 2, line2);
            OLED_SSD1306_DrawString(0, 4, line3);
            OLED_SSD1306_DrawString(0, 6, line4);
            ret = OLED_SSD1306_Update();
            if (ret != ESP_OK)
            {
                ESP_LOGE("OLED", "Failed to update SSD1306: %s", esp_err_to_name(ret));
            }
        }

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

void OLED_SSD1306_Clear(void)
{
    memset(s_oled_buffer, 0, sizeof(s_oled_buffer));
}

void OLED_SSD1306_DrawString(uint8_t x, uint8_t page, const char *text)
{
    if (text == NULL || page >= OLED_PAGE_COUNT || x >= OLED_SSD1306_WIDTH)
    {
        return;
    }

    size_t cursor = x;
    while (*text != '\0' && (cursor + OLED_CHAR_WIDTH) <= OLED_SSD1306_WIDTH)
    {
        const uint8_t *glyph = oled_ssd1306_get_glyph(*text);
        for (size_t i = 0; i < 5; ++i)
        {
            s_oled_buffer[(page * OLED_SSD1306_WIDTH) + cursor + i] = glyph[i];
        }
        s_oled_buffer[(page * OLED_SSD1306_WIDTH) + cursor + 5] = 0x00;
        cursor += OLED_CHAR_WIDTH;
        ++text;
    }
}

esp_err_t OLED_SSD1306_Update(void)
{
    for (uint8_t page = 0; page < OLED_PAGE_COUNT; ++page)
    {
        esp_err_t ret = oled_ssd1306_write_command((uint8_t)(0xB0 + page));
        if (ret != ESP_OK)
        {
            return ret;
        }
        ret = oled_ssd1306_write_command(0x00);
        if (ret != ESP_OK)
        {
            return ret;
        }
        ret = oled_ssd1306_write_command(0x10);
        if (ret != ESP_OK)
        {
            return ret;
        }

        ret = oled_ssd1306_write_data(&s_oled_buffer[page * OLED_SSD1306_WIDTH], OLED_SSD1306_WIDTH);
        if (ret != ESP_OK)
        {
            return ret;
        }
    }

    return ESP_OK;
}
