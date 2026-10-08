#ifndef __WS2812B_H__
#define __WS2812B_H__

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t ws2812b_init(void);
esp_err_t ws2812b_set_on(void);
esp_err_t ws2812b_set_off(void);
esp_err_t ws2812b_set_warning(void);

#ifdef __cplusplus
}
#endif

#endif
