/**
 * @file ydlidar.c
 * @brief YDLIDAR X2 纯接收驱动
 */

#include "ydlidar.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include <inttypes.h>
#include <string.h>

static const char *TAG = "ydlidar";

#define SYNC1       0xAA
#define SYNC2       0x55
#define HDR_SIZE    8
#define MAX_SAMPLES 255
#define RX_BUF_SZ   4096
#define MIN_SCAN_PTS 100
#define RX_LOG_INTERVAL_MS 1000

typedef enum { ST_SYNC1, ST_SYNC2, ST_HEADER, ST_DATA } parse_state_t;

struct ydlidar_dev_t {
    uart_port_t     uart_port;
    TaskHandle_t    rx_task;
    volatile bool   running;

    ydlidar_point_t scan_buf[YDLIDAR_MAX_POINTS];
    size_t          scan_count;
    bool            in_scan;

    ydlidar_point_t  ready_buf[YDLIDAR_MAX_POINTS];
    size_t           ready_count;
    SemaphoreHandle_t mtx;
    SemaphoreHandle_t sem;

    parse_state_t st;
    uint8_t  hdr[HDR_SIZE];
    int      hdr_pos;
    uint8_t *data;
    int      data_pos;
    uint8_t  ct, lsn;
    uint16_t fsa, lsa, cs;
};

static uint16_t xor_checksum(uint8_t ct, uint8_t lsn,
                             uint16_t fsa, uint16_t lsa,
                             const uint8_t *d, size_t n)
{
    uint16_t c = 0x55AA;
    c ^= (uint16_t)ct | ((uint16_t)lsn << 8);
    c ^= fsa;
    c ^= lsa;
    for (size_t i = 0; i + 1 < n; i += 2)
        c ^= (uint16_t)d[i] | ((uint16_t)d[i+1] << 8);
    if (n & 1) c ^= d[n-1];
    return c;
}

static void publish_scan(struct ydlidar_dev_t *h)
{
    if (h->scan_count == 0) return;
    xSemaphoreTake(h->mtx, portMAX_DELAY);
    memcpy(h->ready_buf, h->scan_buf,
           h->scan_count * sizeof(ydlidar_point_t));
    h->ready_count = h->scan_count;
    xSemaphoreGive(h->mtx);
    xSemaphoreGive(h->sem);
    h->scan_count = 0;
}

static void process_pkt(struct ydlidar_dev_t *h)
{
    size_t nbytes = (size_t)h->lsn * 2;
    if (xor_checksum(h->ct, h->lsn, h->fsa, h->lsa, h->data, nbytes) != h->cs)
        return;

    h->in_scan = true;

    float raw_a0 = (float)h->fsa / 64.0f;
    float raw_a1 = (float)h->lsa / 64.0f;
    bool wraps = (raw_a0 >= 360.0f) || (raw_a1 >= 360.0f);

    float a0 = raw_a0;
    float a1 = raw_a1;
    while (a0 >= 360.0f) a0 -= 360.0f;
    while (a1 >= 360.0f) a1 -= 360.0f;

    float span = a1 - a0;
    if (span < 0) span += 360.0f;
    float step = (h->lsn > 1) ? (span / (float)(h->lsn - 1)) : 0;

    for (int i = 0; i < h->lsn && h->scan_count < YDLIDAR_MAX_POINTS; i++) {
        uint16_t raw = (uint16_t)h->data[i*2] | ((uint16_t)h->data[i*2+1] << 8);
        float ang = a0 + (float)i * step;
        if (ang >= 360) ang -= 360;

        ydlidar_point_t *p = &h->scan_buf[h->scan_count++];
        p->angle     = ang;
        p->distance  = raw & 0x3FFF;
        p->intensity = (raw >> 14) & 0x03;
    }

    if (wraps) {
        if ((int)h->scan_count >= MIN_SCAN_PTS) {
            publish_scan(h);
        } else {
            h->scan_count = 0;
        }
    }
}

static void rx_task(void *arg)
{
    struct ydlidar_dev_t *h = arg;
    uint8_t b;
    uint32_t rx_bytes = 0;
    TickType_t last_rx_log = xTaskGetTickCount();

    ESP_LOGI(TAG, "rx task started");

    while (h->running) {
        if (uart_read_bytes(h->uart_port, &b, 1, pdMS_TO_TICKS(100)) != 1) {
            TickType_t now = xTaskGetTickCount();
            if ((now - last_rx_log) >= pdMS_TO_TICKS(RX_LOG_INTERVAL_MS)) {
                ESP_LOGW(TAG, "no lidar UART bytes in the last %d ms", RX_LOG_INTERVAL_MS);
                last_rx_log = now;
                rx_bytes = 0;
            }
            continue;
        }

        rx_bytes++;
        TickType_t now = xTaskGetTickCount();
        if ((now - last_rx_log) >= pdMS_TO_TICKS(RX_LOG_INTERVAL_MS)) {
            ESP_LOGI(TAG, "lidar UART rx bytes in last %d ms: %" PRIu32,
                     RX_LOG_INTERVAL_MS,
                     rx_bytes);
            last_rx_log = now;
            rx_bytes = 0;
        }

        switch (h->st) {
        case ST_SYNC1:
            if (b == SYNC1) h->st = ST_SYNC2;
            break;
        case ST_SYNC2:
            if (b == SYNC2)      { h->st = ST_HEADER; h->hdr_pos = 0; }
            else if (b != SYNC1) { h->st = ST_SYNC1; }
            break;
        case ST_HEADER:
            h->hdr[h->hdr_pos++] = b;
            if (h->hdr_pos >= HDR_SIZE) {
                h->ct  = h->hdr[0];
                h->lsn = h->hdr[1];
                h->fsa = (uint16_t)h->hdr[2] | ((uint16_t)h->hdr[3] << 8);
                h->lsa = (uint16_t)h->hdr[4] | ((uint16_t)h->hdr[5] << 8);
                h->cs  = (uint16_t)h->hdr[6] | ((uint16_t)h->hdr[7] << 8);
                if (h->lsn == 0) { process_pkt(h); h->st = ST_SYNC1; }
                else             { h->data_pos = 0; h->st = ST_DATA; }
            }
            break;
        case ST_DATA:
            h->data[h->data_pos++] = b;
            if (h->data_pos >= (int)h->lsn * 2) {
                process_pkt(h);
                h->st = ST_SYNC1;
            }
            break;
        }
    }

    ESP_LOGI(TAG, "rx task exiting");
    vTaskDelete(NULL);
}

esp_err_t ydlidar_init(const ydlidar_config_t *cfg, ydlidar_handle_t *out)
{
    if (!cfg || !out) return ESP_ERR_INVALID_ARG;

    struct ydlidar_dev_t *d = calloc(1, sizeof(*d));
    if (!d) return ESP_ERR_NO_MEM;

    d->uart_port = cfg->uart_port;
    d->st        = ST_SYNC1;
    d->data      = malloc(MAX_SAMPLES * 2);
    d->mtx       = xSemaphoreCreateMutex();
    d->sem       = xSemaphoreCreateCounting(4, 0);

    if (!d->data || !d->mtx || !d->sem) {
        free(d->data);
        if (d->mtx) vSemaphoreDelete(d->mtx);
        if (d->sem) vSemaphoreDelete(d->sem);
        free(d);
        return ESP_ERR_NO_MEM;
    }

    esp_err_t r = ESP_OK;
    if (cfg->install_uart_driver) {
        uart_config_t uc = {
            .baud_rate  = cfg->baud_rate,
            .data_bits  = UART_DATA_8_BITS,
            .parity     = UART_PARITY_DISABLE,
            .stop_bits  = UART_STOP_BITS_1,
            .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
            .source_clk = UART_SCLK_DEFAULT,
        };

        r = uart_param_config(d->uart_port, &uc);
        if (r != ESP_OK) goto err;

        r = uart_set_pin(d->uart_port, UART_PIN_NO_CHANGE, cfg->rx_pin,
                         UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
        if (r != ESP_OK) goto err;

        r = uart_driver_install(d->uart_port, RX_BUF_SZ, 0, 0, NULL, 0);
        if (r != ESP_OK) goto err;
    }

    d->running = true;
    if (xTaskCreate(rx_task, "ydlidar_rx", 4096, d, 5, &d->rx_task) != pdPASS) {
        r = ESP_ERR_NO_MEM;
        goto err;
    }

    *out = d;
    ESP_LOGI(TAG, "init OK  UART%d  RX=%d  baud=%d",
             d->uart_port, cfg->rx_pin, cfg->baud_rate);
    return ESP_OK;

err:
    free(d->data);
    if (d->mtx) vSemaphoreDelete(d->mtx);
    if (d->sem) vSemaphoreDelete(d->sem);
    free(d);
    return r;
}

esp_err_t ydlidar_get_scan(ydlidar_handle_t h, ydlidar_point_t *pts,
                           size_t max, size_t *count, uint32_t ms)
{
    if (!h || !pts || !count) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(h->sem, pdMS_TO_TICKS(ms)) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    xSemaphoreTake(h->mtx, portMAX_DELAY);
    size_t n = h->ready_count;
    if (n > max) n = max;
    memcpy(pts, h->ready_buf, n * sizeof(ydlidar_point_t));
    xSemaphoreGive(h->mtx);
    *count = n;
    return ESP_OK;
}

esp_err_t ydlidar_deinit(ydlidar_handle_t h)
{
    if (!h) return ESP_ERR_INVALID_ARG;
    h->running = false;
    for (int i = 0; i < 20 && eTaskGetState(h->rx_task) != eDeleted; i++)
        vTaskDelay(pdMS_TO_TICKS(100));
    uart_driver_delete(h->uart_port);
    if (h->mtx) vSemaphoreDelete(h->mtx);
    if (h->sem) vSemaphoreDelete(h->sem);
    free(h->data);
    free(h);
    ESP_LOGI(TAG, "deinit OK");
    return ESP_OK;
}
