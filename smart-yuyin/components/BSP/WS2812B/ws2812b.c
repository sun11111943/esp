#include "ws2812b.h"

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"
#include "board_pins.h"

#define WS2812B_LED_COUNT       30
#define WS2812B_RMT_RES_HZ      (10 * 1000 * 1000)  /* 10 MHz */
#define WS2812B_FLASH_INTERVAL_MS 500

static const char *TAG = "WS2812B";

static led_strip_handle_t s_strip = NULL;
static TaskHandle_t s_flash_task = NULL;

static void ws2812b_flash_task(void *arg)
{
    (void)arg;
    int half = WS2812B_LED_COUNT / 2;
    bool on = true;

    while (1) {
        if (ulTaskNotifyTake(pdTRUE, 0) > 0) {
            break;
        }

        if (on) {
            for (int i = 0; i < WS2812B_LED_COUNT; ++i) {
                if (i < half) {
                    led_strip_set_pixel(s_strip, i, 255, 0, 0);
                } else {
                    led_strip_set_pixel(s_strip, i, 0, 0, 255);
                }
            }
        } else {
            led_strip_clear(s_strip);
        }
        led_strip_refresh(s_strip);
        on = !on;

        vTaskDelay(pdMS_TO_TICKS(WS2812B_FLASH_INTERVAL_MS));
    }

    led_strip_clear(s_strip);
    s_flash_task = NULL;
    vTaskDelete(NULL);
}

static void ws2812b_stop_flash(void)
{
    if (s_flash_task != NULL) {
        xTaskNotifyGive(s_flash_task);
        while (s_flash_task != NULL) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

esp_err_t ws2812b_init(void)
{
    if (s_strip != NULL) {
        return ESP_OK;
    }

    led_strip_config_t strip_config = {
        .strip_gpio_num = BSP_LED_GPIO,
        .max_leds = WS2812B_LED_COUNT,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .led_model = LED_MODEL_WS2812,
        .flags.invert_out = false,
    };

    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = WS2812B_RMT_RES_HZ,
        .flags.with_dma = false,
    };

    esp_err_t ret = led_strip_new_rmt_device(&strip_config, &rmt_config, &s_strip);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create LED strip: %s", esp_err_to_name(ret));
        return ret;
    }

    led_strip_clear(s_strip);
    ESP_LOGI(TAG, "WS2812B initialized, %d LEDs on GPIO %d", WS2812B_LED_COUNT, BSP_LED_GPIO);
    return ESP_OK;
}

esp_err_t ws2812b_set_on(void)
{
    if (s_strip == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    ws2812b_stop_flash();

    ESP_LOGI(TAG, "LED strip ON (red/blue flash)");
    BaseType_t ok = xTaskCreate(ws2812b_flash_task,
                                "ws_flash",
                                3072,
                                NULL,
                                4,
                                &s_flash_task);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create flash task");
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t ws2812b_set_off(void)
{
    if (s_strip == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    ws2812b_stop_flash();

    led_strip_clear(s_strip);
    ESP_LOGI(TAG, "LED strip OFF");
    return ESP_OK;
}

esp_err_t ws2812b_set_warning(void)
{
    if (s_strip == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGW(TAG, "Warning red-blue flash");
    for (int i = 0; i < WS2812B_LED_COUNT; ++i) {
        if (i < WS2812B_LED_COUNT / 2) {
            led_strip_set_pixel(s_strip, i, 255, 0, 0);
        } else {
            led_strip_set_pixel(s_strip, i, 0, 0, 255);
        }
    }
    led_strip_refresh(s_strip);
    return ESP_OK;
}
