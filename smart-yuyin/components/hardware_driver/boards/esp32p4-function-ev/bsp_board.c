/**
 *
 * @copyright Copyright 2021 Espressif Systems (Shanghai) Co. Ltd.
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *               http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include <inttypes.h>
#include "string.h"
#include "bsp_board.h"
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
#include "driver/i2s_std.h"
#include "driver/i2s_tdm.h"
#include "soc/soc_caps.h"
#else
#include "driver/i2s.h"
#endif
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "driver/i2c.h"
#include "esp_rom_sys.h"
#include "esp_check.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#if ((SOC_SDMMC_HOST_SUPPORTED) && (FUNC_SDMMC_EN))
#include "driver/sdmmc_host.h"
#endif /* ((SOC_SDMMC_HOST_SUPPORTED) && (FUNC_SDMMC_EN)) */
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sd_pwr_ctrl_interface.h"
#include "esp_ldo_regulator.h"


#define GPIO_MUTE_NUM   GPIO_NUM_1
#define GPIO_MUTE_LEVEL 1
#define ACK_CHECK_EN   0x1     /*!< I2C master will check ack from slave*/
#define ADC_I2S_CHANNEL 2
#define PCM5102A_I2S_NUM        I2S_NUM_0
#define PCM5102A_GPIO_BCLK      GPIO_NUM_20
#define PCM5102A_GPIO_LRCK      GPIO_NUM_21
#define PCM5102A_GPIO_DOUT      GPIO_NUM_32
#define PCM5102A_GPIO_MCLK      GPIO_NUM_46
#define PCM5102A_BT_ATTENUATION_SHIFT  0
#define PCM5102A_WRITE_SAMPLES         256
#define PCM5102A_IDLE_PREROLL_MS       300
#define PCM5102A_PREROLL_MS            250
#define PCM5102A_WRITE_RETRY_COUNT     3
static sdmmc_card_t *card;
static const char *TAG = "board";
static int s_play_sample_rate = 16000;
static int s_play_channel_format = 2;
static int s_bits_per_chan = 16;
static bsp_audio_output_mode_t s_output_mode = BSP_AUDIO_OUTPUT_SPEAKER;

static sd_pwr_ctrl_handle_t             pwr_ctrl_handle = NULL;
static esp_ldo_channel_handle_t         ldo_audio_board = NULL;
static bool esp_ldo_enabled = false;

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
static i2s_chan_handle_t                tx_handle = NULL;        // I2S tx channel handler
static i2s_chan_handle_t                rx_handle = NULL;        // I2S rx channel handler
static i2s_chan_handle_t                pcm5102a_tx_handle = NULL;
#endif

static audio_codec_data_if_t *codec_data_if = NULL;
static audio_codec_ctrl_if_t *codec_ctrl_if = NULL;
static audio_codec_gpio_if_t *codec_gpio_if = NULL;
static audio_codec_if_t *codec_if = NULL;
static esp_codec_dev_handle_t codec_dev = NULL;

static SemaphoreHandle_t s_audio_lock = NULL;
static TickType_t s_pcm5102a_last_write_tick = 0;


esp_err_t bsp_i2c_init(i2c_port_t i2c_num, uint32_t clk_speed)
{
    i2c_config_t i2c_cfg = {
        .mode = I2C_MODE_MASTER,
        .scl_io_num = GPIO_I2C_SCL,
        .sda_io_num = GPIO_I2C_SDA,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = clk_speed,
    };
    esp_err_t ret = i2c_param_config(i2c_num, &i2c_cfg);
    if (ret != ESP_OK) {
        return ESP_FAIL;
    }
    return i2c_driver_install(i2c_num, i2c_cfg.mode, 0, 0, 0);
}

esp_err_t bsp_audio_set_play_vol(int volume)
{
    if (!codec_dev) {
        ESP_LOGE(TAG, "DAC codec init fail");
        return ESP_FAIL;
    }
    esp_codec_dev_set_out_vol(codec_dev, volume);
    return ESP_OK;
}

esp_err_t bsp_audio_get_play_vol(int *volume)
{
    if (!codec_dev) {
        ESP_LOGE(TAG, "DAC codec init fail");
        return ESP_FAIL;
    }
    esp_codec_dev_get_out_vol(codec_dev, volume);
    return ESP_OK;
}

// static esp_err_t bsp_i2s_init(i2s_port_t i2s_num, uint32_t sample_rate, i2s_channel_fmt_t channel_format, i2s_bits_per_chan_t bits_per_chan)
static esp_err_t bsp_i2s_init(i2s_port_t i2s_num, uint32_t sample_rate, int channel_format, int bits_per_chan)
{
    esp_err_t ret_val = ESP_OK;

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
    i2s_slot_mode_t channel_fmt = I2S_SLOT_MODE_STEREO;
    if (channel_format != 2) {
        ESP_LOGW(TAG, "Unable to configure channel_format %d, reset to 2", channel_format);
        channel_format = 2;
        channel_fmt = I2S_SLOT_MODE_STEREO;
    }

    if (bits_per_chan != 16) {
        ESP_LOGW(TAG, "Unable to configure bits_per_chan %d, reset to 16 ", bits_per_chan);
        bits_per_chan = 16;
    }

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(i2s_num, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    ret_val |= i2s_new_channel(&chan_cfg, &tx_handle, &rx_handle);
    i2s_std_config_t std_cfg = I2S_CONFIG_DEFAULT(sample_rate, channel_fmt, bits_per_chan);
    ret_val |= i2s_channel_init_std_mode(tx_handle, &std_cfg);
    ret_val |= i2s_channel_init_std_mode(rx_handle, &std_cfg);
    ret_val |= i2s_channel_enable(tx_handle);
    ret_val |= i2s_channel_enable(rx_handle);
#else
    ESP_LOGE(TAG, "P4 don't support IDF version < V5.3");
#endif

    return ret_val;
}

static esp_err_t bsp_pcm5102a_i2s_init(uint32_t sample_rate, int channel_format, int bits_per_chan)
{
    esp_err_t ret_val = ESP_OK;

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
    i2s_slot_mode_t channel_fmt = I2S_SLOT_MODE_STEREO;
    if (channel_format != 2) {
        ESP_LOGW(TAG, "PCM5102A channel_format %d not supported, reset to stereo", channel_format);
        channel_fmt = I2S_SLOT_MODE_STEREO;
    }
    if (bits_per_chan != 16) {
        ESP_LOGW(TAG, "PCM5102A bits_per_chan %d not supported, reset to 16", bits_per_chan);
        bits_per_chan = 16;
    }

    gpio_config_t sck_cfg = {
        .pin_bit_mask = (1ULL << PCM5102A_GPIO_MCLK),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&sck_cfg);
    gpio_set_level(PCM5102A_GPIO_MCLK, 0);

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(PCM5102A_I2S_NUM, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    ret_val = i2s_new_channel(&chan_cfg, &pcm5102a_tx_handle, NULL);
    if (ret_val != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create PCM5102A I2S TX channel: %s", esp_err_to_name(ret_val));
        return ret_val;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, channel_fmt),
        .gpio_cfg = {
            .mclk = GPIO_NUM_NC,
            .bclk = PCM5102A_GPIO_BCLK,
            .ws   = PCM5102A_GPIO_LRCK,
            .dout = PCM5102A_GPIO_DOUT,
            .din  = GPIO_NUM_NC,
        },
    };
    std_cfg.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_16BIT;
    ret_val = i2s_channel_init_std_mode(pcm5102a_tx_handle, &std_cfg);
    if (ret_val != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init PCM5102A I2S TX mode: %s", esp_err_to_name(ret_val));
        i2s_del_channel(pcm5102a_tx_handle);
        pcm5102a_tx_handle = NULL;
        return ret_val;
    }

    ret_val = i2s_channel_enable(pcm5102a_tx_handle);
    if (ret_val != ESP_OK) {
        ESP_LOGE(TAG, "Failed to enable PCM5102A I2S TX: %s", esp_err_to_name(ret_val));
        i2s_del_channel(pcm5102a_tx_handle);
        pcm5102a_tx_handle = NULL;
        return ret_val;
    }

    ESP_LOGI(TAG,
             "PCM5102A I2S TX ready: BCLK=%d LRCK=%d DOUT=%d SCK_LOW_GPIO=%d rate=%" PRIu32 " mode=Philips data_bits=16 slot_bits=16 atten=1/%d",
             PCM5102A_GPIO_BCLK,
             PCM5102A_GPIO_LRCK,
             PCM5102A_GPIO_DOUT,
             PCM5102A_GPIO_MCLK,
             sample_rate,
             1 << PCM5102A_BT_ATTENUATION_SHIFT);
#else
    ESP_LOGE(TAG, "P4 don't support IDF version < V5.3");
    ret_val = ESP_ERR_NOT_SUPPORTED;
#endif

    return ret_val;
}

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
static esp_err_t bsp_pcm5102a_write_samples(const int16_t *data,
                                            int sample_count,
                                            uint32_t timeout_ms,
                                            bool apply_attenuation)
{
    if (!pcm5102a_tx_handle) {
        return ESP_ERR_INVALID_STATE;
    }
    if (sample_count <= 0) {
        return ESP_OK;
    }

    esp_err_t ret = ESP_OK;
    int sample_offset = 0;
    int16_t write_buf[PCM5102A_WRITE_SAMPLES];

    while (sample_offset < sample_count) {
        int chunk_samples = sample_count - sample_offset;
        if (chunk_samples > PCM5102A_WRITE_SAMPLES) {
            chunk_samples = PCM5102A_WRITE_SAMPLES;
        }

        for (int i = 0; i < chunk_samples; i++) {
            if (data == NULL) {
                write_buf[i] = 0;
            } else if (apply_attenuation) {
                write_buf[i] = (int16_t)((int32_t)data[sample_offset + i] >> PCM5102A_BT_ATTENUATION_SHIFT);
            } else {
                write_buf[i] = data[sample_offset + i];
            }
        }

        size_t chunk_bytes = chunk_samples * sizeof(int16_t);
        size_t bytes_written = 0;
        int retry = 0;

        do {
            bytes_written = 0;
            ret = i2s_channel_write(pcm5102a_tx_handle,
                                    write_buf,
                                    chunk_bytes,
                                    &bytes_written,
                                    timeout_ms);
            if (ret == ESP_OK && bytes_written == chunk_bytes) {
                break;
            }
            ESP_LOGW(TAG,
                     "PCM5102A write retry %d/%d: ret=%s bytes=%u/%u",
                     retry + 1,
                     PCM5102A_WRITE_RETRY_COUNT,
                     esp_err_to_name(ret),
                     (unsigned)bytes_written,
                     (unsigned)chunk_bytes);
            vTaskDelay(pdMS_TO_TICKS(10));
            retry++;
        } while (retry < PCM5102A_WRITE_RETRY_COUNT);

        if (ret != ESP_OK) {
            return ret;
        }
        if (bytes_written != chunk_bytes) {
            return ESP_ERR_TIMEOUT;
        }

        sample_offset += chunk_samples;
        s_pcm5102a_last_write_tick = xTaskGetTickCount();
    }

    return ESP_OK;
}

static esp_err_t bsp_pcm5102a_write_silence_ms(int duration_ms, uint32_t timeout_ms)
{
    int sample_count = (s_play_sample_rate * s_play_channel_format * duration_ms) / 1000;
    return bsp_pcm5102a_write_samples(NULL, sample_count, timeout_ms, false);
}

static int16_t bsp_pcm5102a_get_peak_sample(const int16_t *data, int sample_count)
{
    int32_t peak = 0;
    for (int i = 0; i < sample_count; ++i) {
        int32_t sample = data[i];
        if (sample < 0) {
            sample = -sample;
        }
        if (sample > peak) {
            peak = sample;
        }
    }
    if (peak > INT16_MAX) {
        peak = INT16_MAX;
    }
    return (int16_t)peak;
}
#endif

static esp_err_t bsp_i2s_deinit(i2s_port_t i2s_num)
{
    esp_err_t ret_val = ESP_OK;

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
    if (pcm5102a_tx_handle) {
        ret_val |= i2s_channel_disable(pcm5102a_tx_handle);
        ret_val |= i2s_del_channel(pcm5102a_tx_handle);
        pcm5102a_tx_handle = NULL;
    }
    if (rx_handle) {
        ret_val |= i2s_channel_disable(rx_handle);
        ret_val |= i2s_del_channel(rx_handle);
        rx_handle = NULL;
    }
    if (tx_handle) {
        ret_val |= i2s_channel_disable(tx_handle);
        ret_val |= i2s_del_channel(tx_handle);
        tx_handle = NULL;
    }
#else
    ESP_LOGE(TAG, "P4 don't support IDF version < V5.3");
#endif

    return ret_val;
}

static esp_err_t bsp_codec_init(int adc_sample_rate, int dac_sample_rate, int dac_channel_format, int dac_bits_per_chan)
{
    esp_err_t ret_val = ESP_OK;

    // ret_val |= bsp_codec_adc_init(adc_sample_rate);
    // ret_val |= bsp_codec_dac_init(dac_sample_rate, dac_channel_format, dac_bits_per_chan);

    // Do initialize of related interface: data_if, ctrl_if and gpio_if
    audio_codec_i2s_cfg_t i2s_cfg = {
        .port = I2S_NUM_1,
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
        .rx_handle = rx_handle,
        .tx_handle = tx_handle,
#endif
    };
    codec_data_if = audio_codec_new_i2s_data(&i2s_cfg);

    audio_codec_i2c_cfg_t i2c_cfg = {.addr = ES8311_CODEC_DEFAULT_ADDR};
    codec_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    codec_gpio_if = audio_codec_new_gpio();
    // New output codec interface
    es8311_codec_cfg_t es8311_cfg = {
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
        .ctrl_if = codec_ctrl_if,
        .gpio_if = codec_gpio_if,
        .pa_pin = GPIO_PWR_CTRL,
        .use_mclk = true,
    };
    codec_if = es8311_codec_new(&es8311_cfg);
    // New output codec device
    esp_codec_dev_cfg_t dev_cfg = {
        .codec_if = codec_if,
        .data_if = codec_data_if,
        .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT,
    };
    codec_dev = esp_codec_dev_new(&dev_cfg);

    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = dac_bits_per_chan,
        .sample_rate = dac_sample_rate,
        .channel = dac_channel_format,
    };
    esp_codec_dev_set_in_gain(codec_dev, RECORD_VOLUME);
    esp_codec_dev_set_out_vol(codec_dev, PLAYER_VOLUME);
    esp_codec_dev_open(codec_dev, &fs);

    return ret_val;
}

static esp_err_t bsp_codec_deinit()
{
    esp_err_t ret_val = ESP_OK;

    if (codec_dev) {
        esp_codec_dev_close(codec_dev);
        esp_codec_dev_delete(codec_dev);
        codec_dev = NULL;
    }

    // Delete codec interface
    if (codec_if) {
        audio_codec_delete_codec_if(codec_if);
        codec_if = NULL;
    }
    
    // Delete codec control interface
    if (codec_ctrl_if) {
        audio_codec_delete_ctrl_if(codec_ctrl_if);
        codec_ctrl_if = NULL;
    }
    
    if (codec_gpio_if) {
        audio_codec_delete_gpio_if(codec_gpio_if);
        codec_gpio_if = NULL;
    }
    
    // Delete codec data interface
    if (codec_data_if) {
        audio_codec_delete_data_if(codec_data_if);
        codec_data_if = NULL;
    }

    return ret_val;
}

esp_err_t bsp_audio_play(const int16_t* data, int length, TickType_t ticks_to_wait)
{
    esp_err_t ret = ESP_OK;
    if (data == NULL || length <= 0) {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_audio_lock) {
        xSemaphoreTake(s_audio_lock, portMAX_DELAY);
    }

    if (s_output_mode == BSP_AUDIO_OUTPUT_BLUETOOTH) {
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
        if (!pcm5102a_tx_handle) {
            ret = ESP_FAIL;
        } else {
            uint32_t timeout_ms = (ticks_to_wait == portMAX_DELAY)
                                      ? portMAX_DELAY
                                      : (uint32_t)ticks_to_wait * portTICK_PERIOD_MS;

            int sample_count = length / (int)sizeof(int16_t);
            TickType_t now = xTaskGetTickCount();
            if (s_pcm5102a_last_write_tick == 0 ||
                (now - s_pcm5102a_last_write_tick) >= pdMS_TO_TICKS(PCM5102A_IDLE_PREROLL_MS)) {
                ESP_LOGI(TAG, "PCM5102A preroll %d ms before bluetooth playback", PCM5102A_PREROLL_MS);
                ret = bsp_pcm5102a_write_silence_ms(PCM5102A_PREROLL_MS, timeout_ms);
            }
            if (ret == ESP_OK) {
                ESP_LOGI(TAG,
                         "PCM5102A bluetooth play: bytes=%d samples=%d peak=%d atten=1/%d",
                         length,
                         sample_count,
                         bsp_pcm5102a_get_peak_sample(data, sample_count),
                         1 << PCM5102A_BT_ATTENUATION_SHIFT);
                ret = bsp_pcm5102a_write_samples(data, sample_count, timeout_ms, true);
            }
        }
#else
        ret = ESP_ERR_NOT_SUPPORTED;
#endif
    } else {
        if (!codec_dev) {
            ret = ESP_FAIL;
        } else {
            ret = esp_codec_dev_write(codec_dev, (void *)data, length);
        }
    }

    if (s_audio_lock) {
        xSemaphoreGive(s_audio_lock);
    }

    return ret;
}

esp_err_t bsp_audio_set_output_mode(bsp_audio_output_mode_t mode)
{
    if (mode != BSP_AUDIO_OUTPUT_SPEAKER && mode != BSP_AUDIO_OUTPUT_BLUETOOTH) {
        return ESP_ERR_INVALID_ARG;
    }

    if (mode == BSP_AUDIO_OUTPUT_BLUETOOTH) {
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
        if (!pcm5102a_tx_handle) {
            ESP_LOGE(TAG, "PCM5102A I2S is not ready");
            return ESP_ERR_INVALID_STATE;
        }
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif
    }

    if (s_audio_lock) {
        xSemaphoreTake(s_audio_lock, portMAX_DELAY);
    }

    s_output_mode = mode;
    if (codec_dev) {
        esp_codec_dev_set_out_mute(codec_dev, mode == BSP_AUDIO_OUTPUT_BLUETOOTH);
    }

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
    if (mode == BSP_AUDIO_OUTPUT_BLUETOOTH) {
        esp_err_t warm_ret = bsp_pcm5102a_write_silence_ms(PCM5102A_PREROLL_MS, 1000);
        if (warm_ret != ESP_OK) {
            ESP_LOGW(TAG, "PCM5102A bluetooth warmup failed: %s", esp_err_to_name(warm_ret));
        }
    }
#endif

    if (s_audio_lock) {
        xSemaphoreGive(s_audio_lock);
    }

    ESP_LOGI(TAG, "Audio output switched to %s", bsp_audio_output_mode_name(mode));
    return ESP_OK;
}

bsp_audio_output_mode_t bsp_audio_get_output_mode(void)
{
    return s_output_mode;
}

esp_err_t bsp_audio_toggle_output_mode(bsp_audio_output_mode_t *new_mode)
{
    bsp_audio_output_mode_t mode = (s_output_mode == BSP_AUDIO_OUTPUT_SPEAKER)
                                       ? BSP_AUDIO_OUTPUT_BLUETOOTH
                                       : BSP_AUDIO_OUTPUT_SPEAKER;
    esp_err_t ret = bsp_audio_set_output_mode(mode);
    if (new_mode) {
        *new_mode = s_output_mode;
    }
    return ret;
}

const char *bsp_audio_output_mode_name(bsp_audio_output_mode_t mode)
{
    switch (mode) {
        case BSP_AUDIO_OUTPUT_SPEAKER:
            return "speaker";
        case BSP_AUDIO_OUTPUT_BLUETOOTH:
            return "bluetooth";
        default:
            return "unknown";
    }
}

esp_err_t bsp_get_feed_data(bool is_get_raw_channel, int16_t *buffer, int buffer_len)
{
    esp_err_t ret = ESP_OK;
    if (!codec_dev) {
        return ESP_FAIL;
    }

    ret = esp_codec_dev_read(codec_dev, (void *)buffer, buffer_len);

    return ret;
}

int bsp_get_feed_channel(void)
{
    return ADC_I2S_CHANNEL;
}

char* bsp_get_input_format(void)
{
    return "MR";
}

static void bsp_enable_audio_board_power(void)
{
    // Turn on the power for audio board, so it can go from "No Power" state to "Shutdown" state
    if (!esp_ldo_enabled) {
        esp_ldo_channel_config_t ldo_audio_board_config = {
            .chan_id = LDO_CHANNEL_ID,
            .voltage_mv = LDO_CFG_VOL_MV,
        };
        ESP_ERROR_CHECK(esp_ldo_acquire_channel(&ldo_audio_board_config, &ldo_audio_board));
        esp_ldo_enabled = true;
    }
    ESP_LOGI(TAG, "Audio board powered on");
}

static void bsp_disable_audio_board_power(void)
{
    if (ldo_audio_board) {
        esp_ldo_release_channel(ldo_audio_board);
        ldo_audio_board = NULL;
        esp_ldo_enabled = false;
    }
}

esp_err_t bsp_board_init(uint32_t sample_rate, int channel_format, int bits_per_chan)
{
    // Turn on the power for audio board
    // bsp_enable_audio_board_power();

    if (!s_audio_lock) {
        s_audio_lock = xSemaphoreCreateMutex();
        if (!s_audio_lock) {
            ESP_LOGE(TAG, "Failed to create audio lock");
            return ESP_ERR_NO_MEM;
        }
    }

    /*!< Initialize I2C bus, used for audio codec*/
    bsp_i2c_init(I2C_NUM, I2C_CLK);
    
    if (sample_rate != 16000) {
       ESP_LOGE(TAG, "Unable to configure sample_rate. It's only support 16000."); 
       sample_rate = 16000;
    }
    s_play_sample_rate = sample_rate;

    if (channel_format != 2) {
        ESP_LOGE(TAG, "Unable to configure channel_format. It's only support 2.");
        channel_format = 2;
    }
    s_play_channel_format = channel_format;

    if (bits_per_chan != 16) {
        ESP_LOGE(TAG, "Unable to configure bits_per_chan. It's only support 16.");
        bits_per_chan = 16;
    }
    s_bits_per_chan = bits_per_chan;

    bsp_i2s_init(I2S_NUM_1, 16000, 2, 16);
    esp_err_t pcm_ret = bsp_pcm5102a_i2s_init(16000, 2, 16);
    if (pcm_ret != ESP_OK) {
        ESP_LOGW(TAG, "PCM5102A output disabled: %s", esp_err_to_name(pcm_ret));
    }
    // Because record and play use the same i2s.
    bsp_codec_init(16000, 16000, 2, 16);
    bsp_audio_set_output_mode(BSP_AUDIO_OUTPUT_SPEAKER);
    return ESP_OK;
}

esp_err_t bsp_sdcard_init(char *mount_point, size_t max_files)
{
    if (NULL != card) {
        return ESP_ERR_INVALID_STATE;
    }

    /* Check if SD crad is supported */
    if (!FUNC_SDMMC_EN && !FUNC_SDSPI_EN) {
        ESP_LOGE(TAG, "SDMMC and SDSPI not supported on this board!");
        return ESP_ERR_NOT_SUPPORTED;
    }

    esp_err_t ret_val = ESP_OK;

    /**
     * @brief Options for mounting the filesystem.
     *   If format_if_mount_failed is set to true, SD card will be partitioned and
     *   formatted in case when mounting fails.
     *
     */
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = max_files,
        .allocation_unit_size = 16 * 1024
    };

    /**
     * @brief Use settings defined above to initialize SD card and mount FAT filesystem.
     *   Note: esp_vfs_fat_sdmmc/sdspi_mount is all-in-one convenience functions.
     *   Please check its source code and implement error recovery when developing
     *   production applications.
     *
     */
    sdmmc_host_t host =
#if FUNC_SDMMC_EN
        SDMMC_HOST_DEFAULT();
#else
        SDSPI_HOST_DEFAULT();
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = GPIO_SDSPI_MOSI,
        .miso_io_num = GPIO_SDSPI_MISO,
        .sclk_io_num = GPIO_SDSPI_SCLK,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = 4000,
    };
    ret_val = spi_bus_initialize(host.slot, &bus_cfg, SPI_DMA_CH_AUTO);
    if (ret_val != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize bus.");
        return ret_val;
    }
#endif

    /**
     * On these chips, the SDMMC IO power is supplied externally
     */
    if (!esp_ldo_enabled) {
        sd_pwr_ctrl_ldo_config_t ldo_config = {
            .ldo_chan_id = LDO_CHANNEL_ID, // `LDO_VO4` is used as the SDMMC IO power
        };
        ret_val = sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr_ctrl_handle);
        if (ret_val != ESP_OK) {
            ESP_LOGE(TAG, "Failed to new an on-chip ldo power control driver");
            return ret_val;
        }
        // pwr_ctrl_handle->set_io_voltage(pwr_ctrl_handle->ctx, LDO_CFG_VOL_MV);
        host.pwr_ctrl_handle = pwr_ctrl_handle;
        esp_ldo_enabled = true;
    }

    /**
     * @brief This initializes the slot without card detect (CD) and write protect (WP) signals.
     *   Modify slot_config.gpio_cd and slot_config.gpio_wp if your board has these signals.
     *
     */
#if FUNC_SDMMC_EN
    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
#else
    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
#endif

#if FUNC_SDMMC_EN
    /* Config SD data width. 0, 4 or 8. Currently for SD card, 8 bit is not supported. */
    slot_config.width = SDMMC_BUS_WIDTH;

    /**
     * @brief On chips where the GPIOs used for SD card can be configured, set them in
     *   the slot_config structure.
     *
     */
#if SOC_SDMMC_USE_GPIO_MATRIX
    slot_config.clk = GPIO_SDMMC_CLK;
    slot_config.cmd = GPIO_SDMMC_CMD;
    slot_config.d0 = GPIO_SDMMC_D0;
    slot_config.d1 = GPIO_SDMMC_D1;
    slot_config.d2 = GPIO_SDMMC_D2;
    slot_config.d3 = GPIO_SDMMC_D3;
#endif
    slot_config.cd = GPIO_SDMMC_DET;
    slot_config.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
#else
    slot_config.gpio_cs = GPIO_SDSPI_CS;
    slot_config.host_id = host.slot;
#endif
    /**
     * @brief Enable internal pullups on enabled pins. The internal pullups
     *   are insufficient however, please make sure 10k external pullups are
     *   connected on the bus. This is for debug / example purpose only.
     */

    /* get FAT filesystem on SD card registered in VFS. */
    ret_val =
#if FUNC_SDMMC_EN
        esp_vfs_fat_sdmmc_mount(mount_point, &host, &slot_config, &mount_config, &card);
#else
        esp_vfs_fat_sdspi_mount(mount_point, &host, &slot_config, &mount_config, &card);
#endif

    /* Check for SDMMC mount result. */
    if (ret_val != ESP_OK) {
        if (ret_val == ESP_FAIL) {
            ESP_LOGE(TAG, "Failed to mount filesystem. "
                     "If you want the card to be formatted, set the EXAMPLE_FORMAT_IF_MOUNT_FAILED menuconfig option.");
        } else {
            ESP_LOGE(TAG, "Failed to initialize the card (%s). "
                     "Make sure SD card lines have pull-up resistors in place.", esp_err_to_name(ret_val));
        }
        return ret_val;
    }

    /* Card has been initialized, print its properties. */
    sdmmc_card_print_info(stdout, card);

    return ret_val;
}

esp_err_t bsp_sdcard_deinit(char *mount_point)
{
    if (NULL == mount_point) {
        return ESP_ERR_INVALID_STATE;
    }

    /* Unmount an SD card from the FAT filesystem and release resources acquired */
    esp_err_t ret_val = esp_vfs_fat_sdcard_unmount(mount_point, card);

    /* Make SD/MMC card information structure pointer NULL */
    card = NULL;

    if (!pwr_ctrl_handle) {
        ret_val = sd_pwr_ctrl_del_on_chip_ldo(pwr_ctrl_handle);
        if (ret_val != ESP_OK) {
            ESP_LOGE(TAG, "Failed to delete on-chip ldo power control driver");
        }
        pwr_ctrl_handle = NULL;
        esp_ldo_enabled = false;
    }

    return ret_val;
}
