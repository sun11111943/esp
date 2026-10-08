#include "ai_voice.h"
#include "ai_voice_config.h"
#include "voice_sr.h"
#include "iflytek_spark.h"
#include "iflytek_tts.h"
#include "iflytek_asr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_netif_sntp.h"
#include "esp_netif.h"
#include "lwip/dns.h"
#include "lwip/netdb.h"
#include <time.h>
#include <sys/time.h>

static const char *TAG = "AI_VOICE";

static bool s_initialized = false;

/* ---- SNTP 时间同步 ---- */
static esp_err_t sync_time(void)
{
    ESP_LOGI(TAG, "Syncing time via SNTP...");

    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
    esp_err_t ret = esp_netif_sntp_init(&cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SNTP init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 等待时间同步，最多 10 秒。
     * 通过检查系统时间是否已超过 2024 年来判断同步是否完成 */
    int retry = 0;
    time_t now = 0;
    while (retry < 20) {
        time(&now);
        struct tm *tm_info = localtime(&now);
        if (tm_info && tm_info->tm_year > (2024 - 1900)) {
            ESP_LOGI(TAG, "Time synced: %s", ctime(&now));
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
        retry++;
    }

    ESP_LOGW(TAG, "SNTP sync timeout, time may be incorrect");
    return ESP_ERR_TIMEOUT;
}

esp_err_t ai_voice_init(void)
{
    if (s_initialized) {
        ESP_LOGW(TAG, "Already initialized");
        return ESP_OK;
    }

    esp_err_t ret;

       /* 0. 强制配置国内稳定DNS，解决域名解析失败 */
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (netif) {
        esp_netif_dns_info_t dns_info;
        dns_info.ip.type = ESP_IPADDR_TYPE_V4;
        dns_info.ip.u_addr.ip4.addr = ipaddr_addr("114.114.114.114");
        esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns_info);
        dns_info.ip.u_addr.ip4.addr = ipaddr_addr("223.5.5.5");
        esp_netif_set_dns_info(netif, ESP_NETIF_DNS_BACKUP, &dns_info);
        ESP_LOGI(TAG, "DNS set: 114.114.114.114 , 223.5.5.5");
    }

    /* 1. 同步时间（TTS 签名需要正确的系统时间） */
    sync_time();

    /* 1. 初始化讯飞 ASR */
    ESP_LOGI(TAG, "=== Step 1/4: iFlytek ASR ===");
    iflytek_asr_config_t asr_cfg = {
        .app_id     = IFLYTEK_APP_ID,
        .api_key    = IFLYTEK_API_KEY,
        .api_secret = IFLYTEK_API_SECRET,
    };
    ret = iflytek_asr_init(&asr_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "iFlytek ASR init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 2. 初始化讯飞星火 LLM */
    ESP_LOGI(TAG, "=== Step 2/4: iFlytek Spark LLM ===");
    iflytek_spark_config_t spark_cfg = {
        .app_id     = IFLYTEK_APP_ID,
        .api_key    = IFLYTEK_API_KEY,
        .api_secret = IFLYTEK_API_SECRET,
        .host       = IFLYTEK_SPARK_HOST,
        .path       = IFLYTEK_SPARK_PATH,
        .domain     = IFLYTEK_SPARK_DOMAIN,
        .max_tokens = MAX_RESPONSE_TOKENS,
    };
    ret = iflytek_spark_init(&spark_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "iFlytek Spark init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 3. 初始化讯飞 TTS */
    ESP_LOGI(TAG, "=== Step 3/4: iFlytek TTS ===");
    iflytek_tts_config_t tts_cfg = {
        .app_id     = IFLYTEK_APP_ID,
        .api_key    = IFLYTEK_API_KEY,
        .api_secret = IFLYTEK_API_SECRET,
        .ws_url     = IFLYTEK_TTS_WS_URL,
    };
    ret = iflytek_tts_init(&tts_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "iFlytek TTS init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 4. 初始化语音识别引擎 (ESP-SR + 音频codec) */
    ESP_LOGI(TAG, "=== Step 4/4: Voice SR Engine ===");
    ret = voice_sr_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Voice SR init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    s_initialized = true;
    ESP_LOGI(TAG, "=========================================");
    ESP_LOGI(TAG, "  AI Voice System Ready!");
    ESP_LOGI(TAG, "  LLM: Spark Lite V1.1");
    ESP_LOGI(TAG, "  TTS: iFlytek Online TTS");
    ESP_LOGI(TAG, "=========================================");
    return ESP_OK;
}

esp_err_t ai_voice_start(void)
{
    if (!s_initialized) return ESP_ERR_INVALID_STATE;

    esp_err_t ret = voice_sr_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Voice SR start failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "AI Voice started, waiting for wake word...");
    return ESP_OK;
}

esp_err_t ai_voice_stop(void)
{
    voice_sr_stop();
    ESP_LOGI(TAG, "AI Voice stopped");
    return ESP_OK;
}
