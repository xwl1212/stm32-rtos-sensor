#ifndef __ST7789_H
#define __ST7789_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* 屏幕分辨率：2.4 寸 240x320 */
#define ST7789_WIDTH    240
#define ST7789_HEIGHT   320

/* RGB565 常用颜色 */
#define ST7789_BLACK    0x0000
#define ST7789_WHITE    0xFFFF
#define ST7789_RED      0xF800
#define ST7789_GREEN    0x07E0
#define ST7789_BLUE     0x001F
#define ST7789_YELLOW   0xFFE0
#define ST7789_CYAN     0x07FF
#define ST7789_MAGENTA  0xF81F

void ST7789_Init(void);
void ST7789_Fill(uint16_t color);
void ST7789_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);

/*
 * 文字绘制。字模是 8x16，scale 为整数放大倍数：
 *   scale=1 → 8x16 像素，scale=4 → 32x64 像素（大号数字用）
 * fg 是字的颜色，bg 是字的底色（传 ST7789_BLACK 就是不透明黑底）。
 */
void ST7789_ShowChar(uint16_t x, uint16_t y, char ch,
                     uint16_t fg, uint16_t bg, uint8_t scale);
void ST7789_ShowString(uint16_t x, uint16_t y, const char *str,
                       uint16_t fg, uint16_t bg, uint8_t scale);
void ST7789_ShowNum(uint16_t x, uint16_t y, uint32_t num, uint8_t len,
                    uint16_t fg, uint16_t bg, uint8_t scale);

#ifdef __cplusplus
}
#endif

#endif
