#ifndef __OLED_SSD1306_H__
#define __OLED_SSD1306_H__

#include <stdint.h>
#include "esp_err.h"
#include "sensor_bus.h"

#define OLED_SSD1306_WIDTH 128
#define OLED_SSD1306_HEIGHT 64

esp_err_t OLED_SSD1306_Init(void);
esp_err_t OLED_SSD1306_DisplayStateInit(void);
void OLED_SSD1306_HandleSensorMessage(const sensor_message_t *message);
void OLED_SSD1306_Task_Run(void *arg);
void OLED_SSD1306_Clear(void);
void OLED_SSD1306_DrawString(uint8_t x, uint8_t page, const char *text);
esp_err_t OLED_SSD1306_Update(void);

#endif
