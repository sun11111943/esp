#ifndef __AI_VOICE_CONFIG_H__
#define __AI_VOICE_CONFIG_H__

/* ============================================================
 * AI Voice Configuration
 * ESP32-P4 Function EV Board + 讯飞星火AI
 * ============================================================ */

/* ---- 讯飞星火 LLM (Spark Lite V1.1 正确配置) ---- */
#define IFLYTEK_APP_ID          "a564d144"
#define IFLYTEK_API_KEY         "4bb86c85a729cd18d05fab88e737c2df"
#define IFLYTEK_API_SECRET      "NjNjYjIyMDY4MGMxMWQ0ZGMzZTYxMTA0"

#define IFLYTEK_SPARK_HOST      "spark-api.xf-yun.com"
#define IFLYTEK_SPARK_PATH      "/v1.1/chat"
#define IFLYTEK_SPARK_DOMAIN    "lite"
#define IFLYTEK_SPARK_WS_URL    "wss://spark-api.xf-yun.com/v1.1/chat"

/* ---- 讯飞 ASR 强制使用IP（跳过DNS，彻底解决错误）---- */
#define IFLYTEK_ASR_HOST        "1.15.61.45"       // iat-api.xf-yun.com
#define IFLYTEK_ASR_PATH        "/v2/iat"
#define IFLYTEK_ASR_WS_URL      "wss://1.15.61.45/v2/iat"

/* ---- 讯飞 TTS 强制使用IP（跳过DNS，彻底解决错误）---- */
#define IFLYTEK_TTS_HOST        "1.15.61.45"       // tts-api.xf-yun.com
#define IFLYTEK_TTS_PATH        "/v2/tts"
#define IFLYTEK_TTS_WS_URL      "wss://1.15.61.45/v2/tts"

/* ---- 对话参数 ---- */
#define MAX_RESPONSE_TOKENS     2048    /* LLM 最大回复 token */
#define MAX_HISTORY_TURNS       10      /* 多轮对话历史轮数 */

/* ---- 网络 ---- */
#define HTTP_TIMEOUT_MS         30000   /* HTTP 请求超时 */
#define HTTP_MAX_RETRY          3       /* HTTP 重试次数 */

/* ---- TTS 播放 ---- */
#define TTS_PLAYBACK_TASK_STACK 6144
#define TTS_PLAYBACK_TASK_PRIO  4

#endif /* __AI_VOICE_CONFIG_H__ */
