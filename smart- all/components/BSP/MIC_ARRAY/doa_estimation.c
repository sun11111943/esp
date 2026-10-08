#include "doa_estimation.h"
#include "mic_array.h"
#include "board_pins.h"

#include <math.h>
#include <string.h>
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "DOA";

/* ======================== 阵列几何参数 ======================== */

/* 2 麦克风角度（度），从正前方顺时针
 * D0 = 0°（前方），D2 = 180°（后方）
 * D1/D3 芯片损坏，仅使用 D0 和 D2
 */
static const float s_mic_angles_deg[2] = {
    0.0f, 180.0f
};

/* 仅使用 D0 和 D2 两个麦克风 */
#define DOA_RING_MICS  2

/* MIC_SPACING_M 和 SPEED_OF_SOUND 在 mic_array.h 中定义 */

/* DOA 测试方向数（每 1° 一个测试方向） */
#define NUM_DIRECTIONS 360

/* ======================== SK9822 LED 驱动 ======================== */

static void sk9822_send_byte(uint8_t dat)
{
    for (int i = 7; i >= 0; i--)
    {
        /* 先设数据，再产生时钟上升沿（SK9822 在上升沿采样） */
        gpio_set_level(BSP_LED_DAT, (dat >> i) & 1);
        esp_rom_delay_us(1);
        gpio_set_level(BSP_LED_CLK, 1);
        esp_rom_delay_us(2);
        gpio_set_level(BSP_LED_CLK, 0);
        esp_rom_delay_us(2);
    }
}

static void sk9822_show(const uint8_t colors[][4], int count)
{
    /* 起始帧 */
    sk9822_send_byte(0x00);
    sk9822_send_byte(0x00);
    sk9822_send_byte(0x00);
    sk9822_send_byte(0x00);

    /* LED 数据：{亮度, B, G, R} */
    for (int i = 0; i < count; ++i)
    {
        sk9822_send_byte(colors[i][0]);
        sk9822_send_byte(colors[i][1]);
        sk9822_send_byte(colors[i][2]);
        sk9822_send_byte(colors[i][3]);
    }

    /* 结束帧 */
    sk9822_send_byte(0xFF);
    sk9822_send_byte(0xFF);
    sk9822_send_byte(0xFF);
    sk9822_send_byte(0xFF);

    gpio_set_level(BSP_LED_CLK, 0);
    gpio_set_level(BSP_LED_DAT, 0);
}

/* 颜色缓冲区：{亮度, B, G, R} */
static uint8_t s_led_colors[APA102_LED_COUNT][4];

void doa_led_clear(void)
{
    /* SK9822 亮度字节高 3 位必须为 111，所以用 0xE0（亮度=0）+ 颜色全 0 */
    for (int i = 0; i < APA102_LED_COUNT; ++i)
    {
        s_led_colors[i][0] = 0xE0;  /* 亮度=0，高3位=111 */
        s_led_colors[i][1] = 0;     /* B */
        s_led_colors[i][2] = 0;     /* G */
        s_led_colors[i][3] = 0;     /* R */
    }
    sk9822_show(s_led_colors, APA102_LED_COUNT);
    esp_rom_delay_us(100);
    sk9822_show(s_led_colors, APA102_LED_COUNT);
}

esp_err_t doa_led_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << BSP_LED_CLK) | (1ULL << BSP_LED_DAT),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t ret = gpio_config(&io_conf);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "LED GPIO config failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* LED 自检：全亮绿色 500ms，目视确认灯环正常 */
    ESP_LOGI(TAG, "LED self-test: CLK=%d DAT=%d, all green... (2-mic DOA mode)", BSP_LED_CLK, BSP_LED_DAT);
    uint8_t test_colors[APA102_LED_COUNT][4];
    for (int i = 0; i < APA102_LED_COUNT; ++i)
    {
        test_colors[i][0] = 0xFF;  /* 最大亮度 */
        test_colors[i][1] = 0;     /* B */
        test_colors[i][2] = 255;   /* G */
        test_colors[i][3] = 0;     /* R */
    }
    sk9822_show(test_colors, APA102_LED_COUNT);
    vTaskDelay(pdMS_TO_TICKS(500));

    /* LED 循环测试：逐个点亮每个 LED，验证硬件 */
    ESP_LOGI(TAG, "LED cycle test: lighting each LED one by one...");
    for (int i = 0; i < APA102_LED_COUNT; ++i)
    {
        /* 先清除所有 LED（亮度字节高3位必须为111） */
        for (int j = 0; j < APA102_LED_COUNT; ++j)
        {
            test_colors[j][0] = 0xE0;  /* 亮度=0，高3位=111 */
            test_colors[j][1] = 0;     /* B */
            test_colors[j][2] = 0;     /* G */
            test_colors[j][3] = 0;     /* R */
        }
        /* 点亮当前 LED */
        test_colors[i][0] = 0xFF;  /* 最大亮度 */
        test_colors[i][1] = 0;     /* B */
        test_colors[i][2] = 255;   /* G */
        test_colors[i][3] = 0;     /* R */
        sk9822_show(test_colors, APA102_LED_COUNT);
        ESP_LOGI(TAG, "LED test: idx=%d lit", i);
        vTaskDelay(pdMS_TO_TICKS(300));
    }

    doa_led_clear();
    ESP_LOGI(TAG, "LED self-test done, LEDs cleared (2-mic DOA mode)");

    ESP_LOGI(TAG, "SK9822 LED ring: CLK=%d DAT=%d LEDs=%d (2-mic DOA mode)",
             BSP_LED_CLK, BSP_LED_DAT, APA102_LED_COUNT);
    return ESP_OK;
}

/* ======================== DOA 方位角估计 ======================== */

esp_err_t doa_init(void)
{
    ESP_LOGI(TAG, "DOA initialized: 2 mics (D0+D2), %d LEDs, spacing=%.4f m",
             APA102_LED_COUNT, MIC_SPACING_M);
    ESP_LOGW(TAG, "2-mic mode: front-back ambiguity (0°/180°) - only azimuth estimated");
    return ESP_OK;
}

static float normalize_angle(float angle)
{
    while (angle < 0.0f) angle += 360.0f;
    while (angle >= 360.0f) angle -= 360.0f;
    return angle;
}

/**
 * @brief 圆形均值滤波（用 sin/cos 分量平均，正确处理角度环绕）
 */
static float circular_mean_filter(float angle_deg)
{
    static float s_angle_buf[DOA_SMOOTH_WINDOW] = {0};
    static int s_idx = 0, s_cnt = 0;

    s_angle_buf[s_idx] = angle_deg;
    s_idx = (s_idx + 1) % DOA_SMOOTH_WINDOW;
    if (s_cnt < DOA_SMOOTH_WINDOW) s_cnt++;

    float sum_s = 0, sum_c = 0;
    for (int i = 0; i < s_cnt; ++i)
    {
        float rad = s_angle_buf[i] * (float)M_PI / 180.0f;
        sum_s += sinf(rad);
        sum_c += cosf(rad);
    }
    return normalize_angle(atan2f(sum_s, sum_c) * 180.0f / (float)M_PI);
}

esp_err_t doa_estimate(const gcc_phat_result_t *gcc_results, int num_pairs,
                       doa_result_t *result)
{
    if (gcc_results == NULL || result == NULL) return ESP_ERR_INVALID_ARG;
    memset(result, 0, sizeof(*result));

    /* 预计算每个测试方向的 sin/cos */
    static float s_dir_sin[NUM_DIRECTIONS] = {0};
    static float s_dir_cos[NUM_DIRECTIONS] = {0};
    static bool s_dir_init = false;
    if (!s_dir_init)
    {
        for (int d = 0; d < NUM_DIRECTIONS; ++d)
        {
            float rad = (float)d * (float)M_PI / 180.0f;
            s_dir_sin[d] = sinf(rad);
            s_dir_cos[d] = cosf(rad);
        }
        s_dir_init = true;
    }

    /* 对每个测试方向计算匹配得分（static 避免 1440 字节栈分配） */
    static float scores[NUM_DIRECTIONS];
    memset(scores, 0, sizeof(float) * NUM_DIRECTIONS);

    for (int p = 0; p < num_pairs; ++p)
    {
        int i = gcc_results[p].mic_i;
        int j = gcc_results[p].mic_j;
        float delay = gcc_results[p].delay_samples;
        float conf = gcc_results[p].confidence;

        if (conf < 0.01f || i >= DOA_RING_MICS || j >= DOA_RING_MICS)
            continue;

        /* 计算声程差系数：δ = (pos_i - pos_j) · u(θ) / c * fs
         * GCC-PHAT delay = sample_i - sample_j，所以期望值取 (pos_i - pos_j)
         */
        float phi_i = s_mic_angles_deg[i] * (float)M_PI / 180.0f;
        float phi_j = s_mic_angles_deg[j] * (float)M_PI / 180.0f;
        float dx = cosf(phi_i) - cosf(phi_j);
        float dy = sinf(phi_i) - sinf(phi_j);

        for (int d = 0; d < NUM_DIRECTIONS; ++d)
        {
            float expected = (MIC_SPACING_M * (dx * s_dir_cos[d] + dy * s_dir_sin[d])
                              / SPEED_OF_SOUND) * (float)MIC_ARRAY_SAMPLE_RATE;
            float diff = delay - expected;

            /* 高斯匹配：越接近 expected 得分越高 */
            float sigma = 0.8f;  /* 收窄匹配窗口，提高方向分辨力 */
            scores[d] += conf * expf(-0.5f * (diff * diff) / (sigma * sigma));
        }
    }

    /* 找最高得分的方向 */
    float best_score = 0;
    int best_dir = 0;
    for (int d = 0; d < NUM_DIRECTIONS; ++d)
    {
        if (scores[d] > best_score)
        {
            best_score = scores[d];
            best_dir = d;
        }
    }

    if (best_score < 1e-6f) return ESP_FAIL;

    /* 亚角度精度：用相邻方向做抛物线插值 */
    int prev_d = (best_dir + NUM_DIRECTIONS - 1) % NUM_DIRECTIONS;
    int next_d = (best_dir + 1) % NUM_DIRECTIONS;
    float s_prev = scores[prev_d];
    float s_curr = scores[best_dir];
    float s_next = scores[next_d];
    float denom = s_prev - 2.0f * s_curr + s_next;
    float sub_offset = 0.0f;
    if (fabsf(denom) > 1e-10f)
    {
        sub_offset = 0.5f * (s_prev - s_next) / denom;
    }
    float raw_angle = normalize_angle((float)best_dir + sub_offset);

    /* 直接使用原始角度（不使用滤波器） */
    result->angle_deg = raw_angle;

    /* 置信度：归一化到 [0, 1]
     * 2 麦克风模式只有 1 对，用固定参考值归一化
     */
    float max_possible = (float)num_pairs;
    if (max_possible < 1.0f) max_possible = 1.0f;
    result->confidence = (max_possible > 0.0f) ? (best_score / max_possible) : 0.0f;
    if (result->confidence > 1.0f) result->confidence = 1.0f;

    /* 映射到最近的 LED */
    float led_step = 360.0f / (float)APA102_LED_COUNT;
    result->direction_index = (int)(raw_angle / led_step + 0.5f) % APA102_LED_COUNT;

    return ESP_OK;
}

/* ======================== LED 显示 ======================== */

/* LED 索引历史缓冲区大小（用于中值滤波） */
#define LED_HISTORY_SIZE  5

void doa_led_update(const doa_result_t *result)
{
    if (result == NULL) return;

    static int s_led_history[LED_HISTORY_SIZE] = {0};
    static int s_hist_idx = 0, s_hist_cnt = 0;
    static int s_last_led = -1;
    static int s_update_cnt = 0;

    s_update_cnt++;

    /* 置信度足够高时才更新（降低阈值更容易触发） */
    if (result->confidence > 0.15f)
    {
        float angle = result->angle_deg;
        int led = result->direction_index;

        /* 将 LED 索引加入历史缓冲区 */
        s_led_history[s_hist_idx] = led;
        s_hist_idx = (s_hist_idx + 1) % LED_HISTORY_SIZE;
        if (s_hist_cnt < LED_HISTORY_SIZE) s_hist_cnt++;

        /* 使用中值滤波：找出现次数最多的 LED 索引 */
        int best_led = led;
        int best_count = 0;
        for (int i = 0; i < s_hist_cnt; ++i)
        {
            int count = 0;
            for (int j = 0; j < s_hist_cnt; ++j)
            {
                if (s_led_history[j] == s_led_history[i]) count++;
            }
            if (count > best_count)
            {
                best_count = count;
                best_led = s_led_history[i];
            }
        }

        /* 只要有 2 帧一致就更新（降低阈值，更容易触发） */
        if (best_count >= 2 || s_hist_cnt < 3)
        {
            led = best_led;
        }
        else
        {
            /* 保持旧状态 */
            led = s_last_led;
        }

        s_last_led = led;

        /* 构建 LED 颜色：先清除所有 LED（亮度字节高3位必须为111） */
        for (int j = 0; j < APA102_LED_COUNT; ++j)
        {
            s_led_colors[j][0] = 0xE0;  /* 亮度=0，高3位=111 */
            s_led_colors[j][1] = 0;     /* B */
            s_led_colors[j][2] = 0;     /* G */
            s_led_colors[j][3] = 0;     /* R */
        }

        uint8_t bri = (uint8_t)(result->confidence * 31.0f);
        if (bri > 31) bri = 31;
        if (bri < 15) bri = 15;  /* 提高最低亮度 */

        /* 中心 LED：绿色 */
        s_led_colors[led][0] = 0xE0 | bri;
        s_led_colors[led][1] = 0;
        s_led_colors[led][2] = 255;
        s_led_colors[led][3] = 0;

        /* 相邻 LED：暗绿 */
        uint8_t dim = bri / 3;
        if (dim < 1) dim = 1;
        int l = (led + APA102_LED_COUNT - 1) % APA102_LED_COUNT;
        int r = (led + 1) % APA102_LED_COUNT;

        s_led_colors[l][0] = 0xE0 | dim;
        s_led_colors[l][1] = 0;
        s_led_colors[l][2] = 128;
        s_led_colors[l][3] = 0;

        s_led_colors[r][0] = 0xE0 | dim;
        s_led_colors[r][1] = 0;
        s_led_colors[r][2] = 128;
        s_led_colors[r][3] = 0;

        sk9822_show(s_led_colors, APA102_LED_COUNT);

        /* 每 5 次更新打印一次调试信息 */
        if (s_update_cnt % 5 == 0)
        {
            ESP_LOGI(TAG, "LED: idx=%d bri=%d angle=%.1f conf=%.2f (2-mic)",
                     led, bri, angle, result->confidence);
        }
    }
}
