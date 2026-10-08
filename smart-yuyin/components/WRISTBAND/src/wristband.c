#include "wristband.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include <string.h>
#include <stdint.h>

static const char *TAG = "WRISTBAND";

/* ------------------------------------------------------------------ */
/* Configuration                                                       */
/* ------------------------------------------------------------------ */
#define WRISTBAND_LEFT_PORT      1234
#define WRISTBAND_RIGHT_PORT     1235
#define WRISTBAND_P4_PORT        1236

#define WRISTBAND_RECV_BUF_SIZE  128
#define WRISTBAND_TASK_STACK     (4 * 1024)
#define WRISTBAND_HEARTBEAT_MS   10000
#define WRISTBAND_TIMEOUT_MS     30000

/* Broadcast address for initial contact */
#define WRISTBAND_BROADCAST_ADDR "255.255.255.255"

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */
static bool s_initialized = false;
static int  s_sock = -1;

/* Per-wristband state */
typedef struct {
    char     ip[16];          /* Learned IP address (empty = unknown) */
    uint16_t port;            /* UDP port to send to */
    bool     online;          /* Online = received message recently */
    TickType_t last_seen;     /* Tick of last received message */
} wristband_state_t;

static wristband_state_t s_wristband[2] = {
    { .ip = {0}, .port = WRISTBAND_LEFT_PORT,  .online = false, .last_seen = 0 },
    { .ip = {0}, .port = WRISTBAND_RIGHT_PORT, .online = false, .last_seen = 0 },
};

/* Button callback */
static wristband_button_cb_t s_button_cb = NULL;

/* ------------------------------------------------------------------ */
/* Internal helpers                                                    */
/* ------------------------------------------------------------------ */

static esp_err_t send_udp(const char *ip, uint16_t port, const char *data, size_t len)
{
    if (s_sock < 0) {
        ESP_LOGW(TAG, "Socket not ready");
        return ESP_ERR_INVALID_STATE;
    }

    struct sockaddr_in dest_addr = {
        .sin_family = AF_INET,
        .sin_port   = htons(port),
    };
    if (inet_pton(AF_INET, ip, &dest_addr.sin_addr) != 1) {
        ESP_LOGE(TAG, "Invalid IP: %s", ip);
        return ESP_ERR_INVALID_ARG;
    }

    ssize_t sent = sendto(s_sock, data, len, 0,
                          (struct sockaddr *)&dest_addr, sizeof(dest_addr));
    if (sent < 0) {
        ESP_LOGE(TAG, "sendto %s:%u failed: errno=%d", ip, port, errno);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Sent %d bytes to %s:%u: %.*s", (int)sent, ip, port, (int)len, data);
    return ESP_OK;
}

/* Send to a wristband. If IP is known, use unicast; otherwise broadcast. */
static esp_err_t send_to_wristband(wristband_side_t side, const char *data, size_t len)
{
    wristband_state_t *wb = &s_wristband[side];

    if (wb->ip[0] != '\0') {
        return send_udp(wb->ip, wb->port, data, len);
    }

    /* IP not yet learned — broadcast */
    ESP_LOGI(TAG, "Wristband %s IP unknown, broadcasting", side == WRISTBAND_LEFT ? "L" : "R");
    return send_udp(WRISTBAND_BROADCAST_ADDR, wb->port, data, len);
}

static void update_last_seen(wristband_side_t side, const char *src_ip)
{
    wristband_state_t *wb = &s_wristband[side];
    wb->last_seen = xTaskGetTickCount();
    wb->online = true;

    /* Learn or update IP from incoming message */
    if (src_ip[0] != '\0') {
        if (wb->ip[0] == '\0') {
            strncpy(wb->ip, src_ip, sizeof(wb->ip) - 1);
            ESP_LOGI(TAG, "Learned IP for wristband %s: %s",
                     side == WRISTBAND_LEFT ? "L" : "R", wb->ip);
        } else if (strcmp(wb->ip, src_ip) != 0) {
            ESP_LOGI(TAG, "IP changed for wristband %s: %s -> %s",
                     side == WRISTBAND_LEFT ? "L" : "R", wb->ip, src_ip);
            strncpy(wb->ip, src_ip, sizeof(wb->ip) - 1);
        }
    }
}

static void check_timeout(void)
{
    TickType_t now = xTaskGetTickCount();
    for (int i = 0; i < 2; i++) {
        if (s_wristband[i].online &&
            (now - s_wristband[i].last_seen) > pdMS_TO_TICKS(WRISTBAND_TIMEOUT_MS)) {
            s_wristband[i].online = false;
            s_wristband[i].ip[0] = '\0';  /* Clear IP so heartbeat falls back to broadcast */
            ESP_LOGW(TAG, "Wristband %s went offline (timeout), cleared IP",
                     i == WRISTBAND_LEFT ? "L" : "R");
        }
    }
}

/* ------------------------------------------------------------------ */
/* UDP receive task                                                    */
/* ------------------------------------------------------------------ */

static void wristband_recv_task(void *arg)
{
    (void)arg;

    uint8_t rx_buf[WRISTBAND_RECV_BUF_SIZE];
    struct sockaddr_in source_addr;
    socklen_t addr_len = sizeof(source_addr);

    ESP_LOGI(TAG, "Receive task started, listening on port %d", WRISTBAND_P4_PORT);

    while (1) {
        ssize_t len = recvfrom(s_sock, rx_buf, sizeof(rx_buf) - 1, 0,
                               (struct sockaddr *)&source_addr, &addr_len);
        if (len < 0) {
            ESP_LOGE(TAG, "recvfrom failed: errno=%d", errno);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        rx_buf[len] = '\0';
        char src_ip[16] = {0};
        inet_ntop(AF_INET, &source_addr.sin_addr, src_ip, sizeof(src_ip));

        ESP_LOGI(TAG, "Received from %s: %s", src_ip, (char *)rx_buf);

        /* Parse message */
        if (strncmp((char *)rx_buf, "BTN:L", 5) == 0) {
            update_last_seen(WRISTBAND_LEFT, src_ip);
            if (s_button_cb) {
                s_button_cb(WRISTBAND_LEFT);
            }
        } else if (strncmp((char *)rx_buf, "BTN:R", 5) == 0) {
            update_last_seen(WRISTBAND_RIGHT, src_ip);
            if (s_button_cb) {
                s_button_cb(WRISTBAND_RIGHT);
            }
        } else if (strncmp((char *)rx_buf, "PONG:L", 6) == 0) {
            update_last_seen(WRISTBAND_LEFT, src_ip);
        } else if (strncmp((char *)rx_buf, "PONG:R", 6) == 0) {
            update_last_seen(WRISTBAND_RIGHT, src_ip);
        } else {
            ESP_LOGW(TAG, "Unknown message: %s", (char *)rx_buf);
        }

        check_timeout();
    }

    vTaskDelete(NULL);
}

/* ------------------------------------------------------------------ */
/* Heartbeat task                                                      */
/* ------------------------------------------------------------------ */

static void wristband_heartbeat_task(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "Heartbeat task started, interval=%d ms", WRISTBAND_HEARTBEAT_MS);

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(WRISTBAND_HEARTBEAT_MS));

        /* Send PING to both wristbands */
        send_to_wristband(WRISTBAND_LEFT,  "PING\n", 5);
        send_to_wristband(WRISTBAND_RIGHT, "PING\n", 5);

        /* Check for timeouts */
        check_timeout();
    }

    vTaskDelete(NULL);
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

esp_err_t wristband_init(void)
{
    if (s_initialized) {
        ESP_LOGW(TAG, "Already initialized");
        return ESP_OK;
    }

    /* Create UDP socket */
    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock < 0) {
        ESP_LOGE(TAG, "Failed to create socket: errno=%d", errno);
        return ESP_FAIL;
    }

    /* Enable broadcast */
    int broadcast_enable = 1;
    setsockopt(s_sock, SOL_SOCKET, SO_BROADCAST, &broadcast_enable, sizeof(broadcast_enable));

    /* Bind to P4 port */
    struct sockaddr_in bind_addr = {
        .sin_family = AF_INET,
        .sin_port   = htons(WRISTBAND_P4_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(s_sock, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) < 0) {
        ESP_LOGE(TAG, "Bind to port %d failed: errno=%d", WRISTBAND_P4_PORT, errno);
        close(s_sock);
        s_sock = -1;
        return ESP_FAIL;
    }

    /* Set receive timeout so recvfrom doesn't block forever */
    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
    setsockopt(s_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    s_initialized = true;
    ESP_LOGI(TAG, "Initialized, listening on UDP port %d", WRISTBAND_P4_PORT);

    /* Start tasks */
    BaseType_t ret;
    ret = xTaskCreate(wristband_recv_task, "wb_recv",
                      WRISTBAND_TASK_STACK, NULL, 5, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create recv task");
        return ESP_FAIL;
    }

    ret = xTaskCreate(wristband_heartbeat_task, "wb_heartbeat",
                      WRISTBAND_TASK_STACK, NULL, 3, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create heartbeat task");
        return ESP_FAIL;
    }

    return ESP_OK;
}

esp_err_t wristband_vibrate(wristband_side_t side)
{
    if (!s_initialized) {
        ESP_LOGW(TAG, "Not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (side != WRISTBAND_LEFT && side != WRISTBAND_RIGHT) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Vibrate wristband %s", side == WRISTBAND_LEFT ? "LEFT" : "RIGHT");
    return send_to_wristband(side, "VIB\n", 4);
}

void wristband_register_button_callback(wristband_button_cb_t cb)
{
    s_button_cb = cb;
    ESP_LOGI(TAG, "Button callback registered: %s", cb != NULL ? "yes" : "no");
}

bool wristband_is_online(wristband_side_t side)
{
    if (side != WRISTBAND_LEFT && side != WRISTBAND_RIGHT) {
        return false;
    }
    return s_wristband[side].online;
}
