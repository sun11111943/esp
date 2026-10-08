#include "audio_codec_init.h"
#include "driver/i2s_std.h"
#include "driver/i2c_master.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "myi2c.h"

static const char *TAG = "AUDIO_CODEC";

#define I2S_PORT        0
#define I2S_SCLK_PIN    GPIO_NUM_12
#define I2S_MCLK_PIN    GPIO_NUM_13
#define I2S_LCLK_PIN    GPIO_NUM_10
#define I2S_DOUT_PIN    GPIO_NUM_9
#define I2S_DIN_PIN     GPIO_NUM_11
#define PA_ENABLE_PIN   GPIO_NUM_53

#define AUDIO_SAMPLE_RATE   16000
#define AUDIO_BITS          16
#define AUDIO_CHANNELS      1

static i2s_chan_handle_t s_rx_handle = NULL;
static i2s_chan_handle_t s_tx_handle = NULL;
static esp_codec_dev_handle_t s_codec_dev = NULL;

esp_err_t audio_codec_init(void)
{
    ESP_LOGI(TAG, "Initializing I2S channel...");

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_PORT, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;

    esp_err_t ret = i2s_new_channel(&chan_cfg, &s_tx_handle, &s_rx_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "i2s_new_channel failed: %s", esp_err_to_name(ret));
        return ret;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_MCLK_PIN,
            .bclk = I2S_SCLK_PIN,
            .ws   = I2S_LCLK_PIN,
            .dout = I2S_DOUT_PIN,
            .din  = I2S_DIN_PIN,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    ret = i2s_channel_init_std_mode(s_tx_handle, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "i2s_channel_init_std_mode TX failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = i2s_channel_init_std_mode(s_rx_handle, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "i2s_channel_init_std_mode RX failed: %s", esp_err_to_name(ret));
        return ret;
    }

    i2s_channel_enable(s_tx_handle);
    i2s_channel_enable(s_rx_handle);
    ESP_LOGI(TAG, "I2S channel initialized");

    ESP_LOGI(TAG, "Initializing ES8311 codec...");

    i2c_master_bus_handle_t i2c_bus = i2c0_get_bus_handle();
    if (!i2c_bus) {
        ESP_LOGE(TAG, "I2C bus 0 not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_i2c_cfg_t codec_i2c = {
        .port = 0,
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c_bus,
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&codec_i2c);
    if (!ctrl_if) {
        ESP_LOGE(TAG, "Failed to create I2C control interface");
        return ESP_FAIL;
    }

    audio_codec_i2s_cfg_t codec_i2s = {
        .port = I2S_PORT,
        .rx_handle = s_rx_handle,
        .tx_handle = s_tx_handle,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&codec_i2s);
    if (!data_if) {
        ESP_LOGE(TAG, "Failed to create I2S data interface");
        return ESP_FAIL;
    }

    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();

    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
        .pa_pin = PA_ENABLE_PIN,
        .pa_reverted = false,
        .master_mode = false,
        .use_mclk = true,
        .hw_gain = {
            .pa_voltage = 5.0,
            .codec_dac_voltage = 3.3,
        },
    };
    const audio_codec_if_t *es8311_dev = es8311_codec_new(&es8311_cfg);
    if (!es8311_dev) {
        ESP_LOGE(TAG, "Failed to create ES8311 codec");
        return ESP_FAIL;
    }

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT,
        .codec_if = es8311_dev,
        .data_if = data_if,
    };
    s_codec_dev = esp_codec_dev_new(&dev_cfg);
    if (!s_codec_dev) {
        ESP_LOGE(TAG, "Failed to create codec device");
        return ESP_FAIL;
    }

    esp_codec_dev_sample_info_t fs = {
        .sample_rate = AUDIO_SAMPLE_RATE,
        .channel = AUDIO_CHANNELS,
        .bits_per_sample = AUDIO_BITS,
    };
    ret = esp_codec_dev_open(s_codec_dev, &fs);
    if (ret != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "Failed to open codec device: %d", ret);
        return ESP_FAIL;
    }

    esp_codec_dev_set_in_gain(s_codec_dev, 24.0f);
    esp_codec_dev_set_out_vol(s_codec_dev, 90);

    ESP_LOGI(TAG, "ES8311 codec initialized");
    return ESP_OK;
}

esp_err_t audio_codec_read(int16_t *buf, size_t samples)
{
    if (!s_codec_dev) return ESP_ERR_INVALID_STATE;
    int ret = esp_codec_dev_read(s_codec_dev, buf, samples * sizeof(int16_t));
    return (ret == ESP_CODEC_DEV_OK) ? ESP_OK : ESP_FAIL;
}

esp_err_t audio_codec_write(const int16_t *buf, size_t samples)
{
    if (!s_codec_dev) return ESP_ERR_INVALID_STATE;
    int ret = esp_codec_dev_write(s_codec_dev, (void *)buf, samples * sizeof(int16_t));
    return (ret == ESP_CODEC_DEV_OK) ? ESP_OK : ESP_FAIL;
}

esp_err_t audio_codec_deinit(void)
{
    if (s_codec_dev) {
        esp_codec_dev_close(s_codec_dev);
        esp_codec_dev_delete(s_codec_dev);
        s_codec_dev = NULL;
    }
    if (s_rx_handle) {
        i2s_channel_disable(s_rx_handle);
        i2s_del_channel(s_rx_handle);
        s_rx_handle = NULL;
    }
    if (s_tx_handle) {
        i2s_channel_disable(s_tx_handle);
        i2s_del_channel(s_tx_handle);
        s_tx_handle = NULL;
    }
    ESP_LOGI(TAG, "Audio codec deinitialized");
    return ESP_OK;
}
