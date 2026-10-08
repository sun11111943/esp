#ifndef __IFLYTEK_SPARK_H__
#define __IFLYTEK_SPARK_H__

#include "esp_err.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *app_id;
    const char *api_key;
    const char *api_secret;
    const char *host;
    const char *path;
    const char *domain;
    int max_tokens;
} iflytek_spark_config_t;

esp_err_t iflytek_spark_init(const iflytek_spark_config_t *config);
esp_err_t iflytek_spark_chat(const char *user_msg, char *reply_buf, size_t reply_buf_size);
esp_err_t iflytek_spark_chat_stream(const char *user_msg, char *reply_buf, size_t reply_buf_size);
void iflytek_spark_clear_history(void);
void iflytek_spark_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* __IFLYTEK_SPARK_H__ */
