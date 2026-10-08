#include "mic_array.h"
#include "board_pins.h"
#include "gcc_phat.h"
#include "doa_estimation.h"

#include <string.h>
#include <math.h>
#include <limits.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "driver/i2s_tdm.h"

static const char *TAG = "MIC_ARRAY";

/* D1/D3 芯片损坏，仅使用 D0(mic0/1) + D2(mic2/3) */
#define TOTAL_MICS     4
#define TDM_SLOTS      4

/* DMA 缓冲描述符数量 */
#define DMA_DESC_NUM  8

static i2s_chan_handle_t s_rx = NULL;
static int16_t *s_raw_buf = NULL;      /* 交织的 8 通道原始数据 */
static int16_t *s_channel_buffers[TOTAL_MICS];

/*
 * Diagnostic helper:
 * ESP-IDF i2s_tdm_config_t has only one .din in this configuration.  Therefore
 * this firmware can read only one Maix R6+1 data line at a time.  Change
 * MIC_ARRAY_DIAG_DIN_INDEX to 0/1/2/3 and flash again to verify D0/D1/D2/D3.
 */
#ifndef MIC_ARRAY_DIAG_DIN_INDEX
#define MIC_ARRAY_DIAG_DIN_INDEX 0  /* 默认使用 D0（D1/D3 芯片损坏） */
#endif

static gpio_num_t mic_array_selected_din(void)
{
    switch (MIC_ARRAY_DIAG_DIN_INDEX)
    {
    case 0: return BSP_I2S_MIC_D0;
    case 1: return BSP_I2S_MIC_D1;
    case 2: return BSP_I2S_MIC_D2;
    case 3: return BSP_I2S_MIC_D3;
    default: return BSP_I2S_MIC_D0;
    }
}


esp_err_t mic_array_init(void)
{
    ESP_LOGI(TAG, "Initializing: single I2S TDM, 2 mics (D0+D2), %d Hz",
             MIC_ARRAY_SAMPLE_RATE);
    ESP_LOGW(TAG, "DIAG DIN mode: reading only D%d (GPIO %d). Note: D1/D3 disabled due to hardware issues.",
             MIC_ARRAY_DIAG_DIN_INDEX, mic_array_selected_din());

    /* 分配原始读取缓冲：每帧 frame_size 个采样 × 6 通道 */
    size_t raw_bytes = MIC_ARRAY_FRAME_SIZE * TDM_SLOTS * sizeof(int16_t);
    s_raw_buf = heap_caps_malloc(raw_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_raw_buf == NULL)
    {
        ESP_LOGE(TAG, "Failed to alloc raw buf");
        return ESP_ERR_NO_MEM;
    }

    /* 分配各通道缓冲 */
    for (int ch = 0; ch < TOTAL_MICS; ++ch)
    {
        s_channel_buffers[ch] = heap_caps_malloc(
            MIC_ARRAY_FRAME_SIZE * sizeof(int16_t),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_channel_buffers[ch] == NULL)
        {
            ESP_LOGE(TAG, "Failed to alloc ch buf %d", ch);
            return ESP_ERR_NO_MEM;
        }
    }

    /* D1/D2/D3 作为 GPIO 输入，让 I2S 外设自动采样 */
    gpio_set_direction(BSP_I2S_MIC_D1, GPIO_MODE_INPUT);
    gpio_set_direction(BSP_I2S_MIC_D2, GPIO_MODE_INPUT);
    gpio_set_direction(BSP_I2S_MIC_D3, GPIO_MODE_INPUT);

    /* 单个 I2S 控制器，master 模式 */
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = DMA_DESC_NUM;
    chan_cfg.dma_frame_num = 240;

    esp_err_t ret = i2s_new_channel(&chan_cfg, NULL, &s_rx);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "I2S new channel failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* TDM 配置：4 个 slot，PHILIPS 格式，D0 为主 DIN */
    i2s_tdm_config_t tdm_cfg = {
        .clk_cfg = {
            .sample_rate_hz = MIC_ARRAY_SAMPLE_RATE,
            .clk_src = I2S_CLK_SRC_DEFAULT,
            .mclk_multiple = I2S_MCLK_MULTIPLE_256,
        },
        .slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT,
            I2S_SLOT_MODE_STEREO,
            I2S_TDM_SLOT0 | I2S_TDM_SLOT1 |
            I2S_TDM_SLOT2 | I2S_TDM_SLOT3
        ),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = BSP_I2S_MIC_BCLK,
            .ws   = BSP_I2S_MIC_WS,
            .dout = I2S_GPIO_UNUSED,
            .din  = mic_array_selected_din(),
            .invert_flags = {0},
        },
    };
    tdm_cfg.slot_cfg.total_slot = TDM_SLOTS;

    ret = i2s_channel_init_tdm_mode(s_rx, &tdm_cfg);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "I2S TDM init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = i2s_channel_enable(s_rx);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "I2S enable failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "I2S TDM OK: BCLK=%d WS=%d D0=%d D2=%d (D1/D3 disabled) slots=%d",
             BSP_I2S_MIC_BCLK, BSP_I2S_MIC_WS,
             BSP_I2S_MIC_D0, BSP_I2S_MIC_D2, TDM_SLOTS);
    ESP_LOGI(TAG, "Frame: %d samples, DMA desc: %d", MIC_ARRAY_FRAME_SIZE, DMA_DESC_NUM);
    return ESP_OK;
}

esp_err_t mic_array_read_frame(size_t frame_size, uint32_t timeout_ms)
{
    /* 一次读取 6 通道交织数据 */
    size_t bytes_to_read = frame_size * TDM_SLOTS * sizeof(int16_t);
    size_t bytes_read = 0;

    esp_err_t ret = i2s_channel_read(s_rx, s_raw_buf,
                                     bytes_to_read, &bytes_read,
                                     pdMS_TO_TICKS(timeout_ms));
    if (ret != ESP_OK)
    {
        ESP_LOGW(TAG, "I2S read failed: %s", esp_err_to_name(ret));
        return ret;
    }
    if (bytes_read < bytes_to_read)
    {
        ESP_LOGW(TAG, "I2S read incomplete: %d/%d bytes",
                 (int)bytes_read, (int)bytes_to_read);
        return ESP_FAIL;
    }

    /* 解交织：slot0→ch0, slot1→ch1, ..., slot7→ch7 */
    for (int s = 0; s < (int)frame_size; ++s)
    {
        for (int ch = 0; ch < TOTAL_MICS; ++ch)
        {
            s_channel_buffers[ch][s] = s_raw_buf[s * TDM_SLOTS + ch];
        }
    }

    return ESP_OK;
}

/* ======================== 噪声基线与 VAD ======================== */

static float channel_energy_avg(const int16_t *buf, int n)
{
    int64_t energy = 0;
    for (int i = 0; i < n; ++i)
    {
        energy += (int64_t)abs(buf[i]);
    }
    return (float)energy / (float)n;
}


static void channel_stats(const int16_t *buf, int n,
                          float *avg_abs, float *rms,
                          int16_t *min_v, int16_t *max_v)
{
    int64_t sum_abs = 0;
    int64_t sum_sq = 0;
    int16_t mn = INT16_MAX;
    int16_t mx = INT16_MIN;

    for (int i = 0; i < n; ++i)
    {
        int16_t v = buf[i];
        sum_abs += abs(v);
        sum_sq += (int32_t)v * (int32_t)v;
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }

    *avg_abs = (float)sum_abs / (float)n;
    *rms = sqrtf((float)sum_sq / (float)n);
    *min_v = mn;
    *max_v = mx;
}

static void print_channel_stats(const char *prefix)
{
    if (prefix) printf("%s", prefix);
    /* 仅显示 D0 和 D2（D1/D3 芯片损坏） */
    for (int ch_idx = 0; ch_idx < 2; ++ch_idx)
    {
        int ch = (ch_idx == 0) ? 0 : 2;  /* D0 或 D2 */
        float avg = 0.0f, rms = 0.0f;
        int16_t mn = 0, mx = 0;
        channel_stats(s_channel_buffers[ch], MIC_ARRAY_FRAME_SIZE, &avg, &rms, &mn, &mx);
        printf("D%d avg=%6.0f rms=%6.0f min=%6d max=%6d  ",
               ch, avg, rms, mn, mx);
    }
    printf("\n");
}

static float s_noise_floor = 50.0f;

static void vad_calibrate(void)
{
    /*
     * 自适应噪声基线：启动时采集 CALIBRATE_FRAMES 帧环境噪声，
     * 取各通道最大平均能量的均值作为噪声地板。
     */
#define CALIBRATE_FRAMES  30
    float noise_sum = 0.0f;
    int valid_frames = 0;

    ESP_LOGI(TAG, "Calibrating noise floor over %d frames (D0+D2 only)...", CALIBRATE_FRAMES);

    for (int f = 0; f < CALIBRATE_FRAMES; ++f)
    {
        esp_err_t ret = mic_array_read_frame(MIC_ARRAY_FRAME_SIZE, 500);
        if (ret != ESP_OK) continue;

        /* 仅使用 D0 和 D2 计算噪底 */
        float avg_d0 = channel_energy_avg(s_channel_buffers[0], MIC_ARRAY_FRAME_SIZE);
        float avg_d2 = channel_energy_avg(s_channel_buffers[2], MIC_ARRAY_FRAME_SIZE);
        float frame_max = (avg_d0 > avg_d2) ? avg_d0 : avg_d2;
        noise_sum += frame_max;
        valid_frames++;
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    if (valid_frames > 0)
    {
        s_noise_floor = noise_sum / (float)valid_frames;
    }
    else
    {
        s_noise_floor = 500.0f;
    }

    ESP_LOGI(TAG, "Noise floor (adaptive, D0+D2): %.1f  (%d frames)", s_noise_floor, valid_frames);
#undef CALIBRATE_FRAMES
}

static bool vad_check_all_channels(int16_t *channel_buffers[], int num_channels, int num_samples)
{
    /* 取各通道最大能量，避免低能量通道拉低均值 */
    float max_avg = 0;
    for (int ch = 0; ch < num_channels; ++ch)
    {
        float avg = channel_energy_avg(channel_buffers[ch], num_samples);
        if (avg > max_avg) max_avg = avg;
    }
    float threshold = s_noise_floor * 3.0f;
    if (threshold < 50.0f) threshold = 50.0f;
    return max_avg > threshold;
}

/* ======================== 主任务 ======================== */

void mic_array_task(void *arg)
{
    (void)arg;

    esp_err_t ret = mic_array_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Mic array init failed: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    ret = gcc_phat_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "GCC-PHAT init failed: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    ret = doa_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "DOA init failed: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    ret = doa_led_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "LED init failed: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    /* 等待麦克风电源稳定，丢弃前几帧瞬态数据 */
    ESP_LOGI(TAG, "Waiting for D0/D2 mics to stabilize...");
    vTaskDelay(pdMS_TO_TICKS(500));
    for (int i = 0; i < 10; ++i)
    {
        mic_array_read_frame(MIC_ARRAY_FRAME_SIZE, 500);
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    vad_calibrate();

    /* 通道能量诊断（仅 D0 和 D2） */
    ESP_LOGI(TAG, "=== Channel energy diagnostic (speak now) ===");
    bool data_changing = false;
    int16_t prev_samples[2] = {0, 0};  /* D0 和 D2 */
    for (int diag = 0; diag < 10; ++diag)
    {
        ret = mic_array_read_frame(MIC_ARRAY_FRAME_SIZE, 500);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Diagnostic read failed: %s", esp_err_to_name(ret));
            continue;
        }

        /* 检查 D0 和 D2 的数据变化 */
        int16_t sample_d0 = s_channel_buffers[0][0];
        int16_t sample_d2 = s_channel_buffers[2][0];
        if (diag > 0)
        {
            if (sample_d0 != prev_samples[0] || sample_d2 != prev_samples[1])
            {
                data_changing = true;
            }
        }
        prev_samples[0] = sample_d0;
        prev_samples[1] = sample_d2;

        print_channel_stats("DIAG  ");
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    if (!data_changing)
    {
        ESP_LOGW(TAG, "WARNING: D0/D2 data is static - I2S may not be receiving new samples!");
        ESP_LOGW(TAG, "Possible causes:");
        ESP_LOGW(TAG, "1. D0 (GPIO %d) or D2 (GPIO %d) not connected properly", BSP_I2S_MIC_D0, BSP_I2S_MIC_D2);
        ESP_LOGW(TAG, "2. Wrong I2S configuration (check pin mapping)");
        ESP_LOGW(TAG, "3. Microphone array not powered");
    }
    else
    {
        ESP_LOGI(TAG, "D0/D2 data is changing - I2S appears to be working");
    }

    ESP_LOGI(TAG, "=== Diagnostic done ===");
    ESP_LOGI(TAG, "Mic array task started: 2 mics (D0+D2), noise=%.1f", s_noise_floor);
    ESP_LOGI(TAG, "Note: D1/D3 disabled due to hardware issues");

    gcc_phat_result_t gcc_results[GCC_PHAT_MAX_PAIRS];
    int num_pairs = 0;
    doa_result_t doa_result;

    int fail_count = 0;
    int loop_count = 0;
    while (1)
    {
        ret = mic_array_read_frame(MIC_ARRAY_FRAME_SIZE, 500);
        if (ret != ESP_OK)
        {
            fail_count++;
            if (fail_count <= 5 || fail_count % 100 == 0)
            {
                ESP_LOGW(TAG, "Failed to read frame (count: %d, error: %s)",
                         fail_count, esp_err_to_name(ret));
            }
            if (fail_count > 1000)
            {
                ESP_LOGE(TAG, "Too many consecutive failures, restarting I2S (D0+D2)...");
                i2s_channel_disable(s_rx);
                i2s_channel_enable(s_rx);
                fail_count = 0;
            }
            continue;
        }
        fail_count = 0;

        /* 每 1000 帧打印一次通道能量 */
        if (++loop_count % 1000 == 0)
        {
            ESP_LOGI(TAG, "Frame %d - D0/D2 stats:", loop_count);
            print_channel_stats("RUN   ");
        }

        /* VAD：仅使用 D0 和 D2 的能量（D1/D3 芯片损坏） */
        int16_t *vad_channels[2] = { s_channel_buffers[0], s_channel_buffers[2] };
        bool vad_pass = vad_check_all_channels(vad_channels, 2, MIC_ARRAY_FRAME_SIZE);
        if (!vad_pass)
        {
            doa_led_clear();
            if (loop_count <= 5 || loop_count % 500 == 0)
            {
                /* 仅检查 D0 和 D2 的能量 */
                float avg_d0 = channel_energy_avg(s_channel_buffers[0], MIC_ARRAY_FRAME_SIZE);
                float avg_d2 = channel_energy_avg(s_channel_buffers[2], MIC_ARRAY_FRAME_SIZE);
                float dbg_max = (avg_d0 > avg_d2) ? avg_d0 : avg_d2;
                ESP_LOGI(TAG, "VAD REJECT: D0=%.0f D2=%.0f max=%.0f threshold=%.0f",
                         avg_d0, avg_d2, dbg_max, s_noise_floor * 3.0f);
            }
            continue;
        }

        ESP_LOGI(TAG, "VAD PASS! processing DOA (2-mic)...");

        /* GCC-PHAT：仅使用 D0 和 D2（D1/D3 芯片损坏）
         * D0 = 通道 0，D2 = 通道 2
         * 只计算 1 对：C(2,2) = 1
         * GCC-PHAT 返回索引 0 和 1，对应 DOA 的 mic[0]=D0(0°) 和 mic[1]=D2(180°)
         */
        const int16_t *dual_channel_ptrs[2] = {
            s_channel_buffers[0],  /* D0 → DOA index 0 */
            s_channel_buffers[2]   /* D2 → DOA index 1 */
        };

        ret = gcc_phat_compute(dual_channel_ptrs, 2,
                               gcc_results, &num_pairs);
        if (ret != ESP_OK) continue;
        /* 不需要映射索引：GCC-PHAT 返回 0/1，DOA 期望 0/1 */

        /* 打印延迟，方便调试 DOA */
        {
            static int delay_log = 0;
            if (++delay_log % 10 == 0)
            {
                printf("DELAYS: ");
                for (int p = 0; p < num_pairs; ++p)
                {
                    /* 索引 0=D0, 1=D2 */
                    const char *name_i = (gcc_results[p].mic_i == 0) ? "D0" : "D2";
                    const char *name_j = (gcc_results[p].mic_j == 0) ? "D0" : "D2";
                    printf("%s-%s:%.2f(conf=%.2f) ",
                           name_i, name_j,
                           gcc_results[p].delay_samples,
                           gcc_results[p].confidence);
                }
                printf("\n");
            }
        }

        ret = doa_estimate(gcc_results, num_pairs, &doa_result);
        if (ret != ESP_OK)
        {
            ESP_LOGW(TAG, "DOA estimation failed (2-mic mode)");
            continue;
        }

        doa_led_update(&doa_result);

        static int log_cnt = 0;
        if (++log_cnt >= 10)
        {
            ESP_LOGI(TAG, "DOA: %.1f deg | LED=%d | conf=%.2f | 2-mic mode",
                     doa_result.angle_deg,
                     doa_result.direction_index,
                     doa_result.confidence);
            log_cnt = 0;
        }
    }
}
