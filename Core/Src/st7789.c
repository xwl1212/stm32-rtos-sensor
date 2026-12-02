#include "st7789.h"

/* CubeMX 生成的 SPI2 句柄 */
extern SPI_HandleTypeDef hspi2;

/* ---------------- 引脚定义 ----------------
 * CS    -> PB12
 * DC    -> PB11
 * RESET -> PB10
 * SCK   -> PB13 (SPI2_SCK)
 * MOSI  -> PB15 (SPI2_MOSI)
 */
#define LCD_CS_PORT     GPIOB
#define LCD_CS_PIN      GPIO_PIN_12
#define LCD_DC_PORT     GPIOB
#define LCD_DC_PIN      GPIO_PIN_11
#define LCD_RST_PORT    GPIOB
#define LCD_RST_PIN     GPIO_PIN_10

#define LCD_CS_LOW()    HAL_GPIO_WritePin(LCD_CS_PORT,  LCD_CS_PIN,  GPIO_PIN_RESET)
#define LCD_CS_HIGH()   HAL_GPIO_WritePin(LCD_CS_PORT,  LCD_CS_PIN,  GPIO_PIN_SET)
#define LCD_DC_CMD()    HAL_GPIO_WritePin(LCD_DC_PORT,  LCD_DC_PIN,  GPIO_PIN_RESET)
#define LCD_DC_DATA()   HAL_GPIO_WritePin(LCD_DC_PORT,  LCD_DC_PIN,  GPIO_PIN_SET)
#define LCD_RST_LOW()   HAL_GPIO_WritePin(LCD_RST_PORT, LCD_RST_PIN, GPIO_PIN_RESET)
#define LCD_RST_HIGH()  HAL_GPIO_WritePin(LCD_RST_PORT, LCD_RST_PIN, GPIO_PIN_SET)

/* 一行 240 个像素，每个像素 2 字节。放静态区，不占任务栈 */
static uint8_t s_line_buf[ST7789_WIDTH * 2];

/* 发命令：DC = 0 */
static void LCD_WriteCmd(uint8_t cmd)
{
  LCD_DC_CMD();
  LCD_CS_LOW();
  HAL_SPI_Transmit(&hspi2, &cmd, 1, 100);
  LCD_CS_HIGH();
}

/* 发数据：DC = 1 */
static void LCD_WriteData(const uint8_t *data, uint16_t len)
{
  LCD_DC_DATA();
  LCD_CS_LOW();
  HAL_SPI_Transmit(&hspi2, (uint8_t *)data, len, 1000);
  LCD_CS_HIGH();
}

static void LCD_WriteData8(uint8_t data)
{
  LCD_WriteData(&data, 1);
}

/* 设置绘制窗口，之后写入的像素会填进这个矩形 */
static void LCD_SetWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
  uint8_t d[4];

  LCD_WriteCmd(0x2A);                 /* CASET */
  d[0] = (uint8_t)(x0 >> 8);
  d[1] = (uint8_t)(x0 & 0xFF);
  d[2] = (uint8_t)(x1 >> 8);
  d[3] = (uint8_t)(x1 & 0xFF);
  LCD_WriteData(d, 4);

  LCD_WriteCmd(0x2B);                 /* RASET */
  d[0] = (uint8_t)(y0 >> 8);
  d[1] = (uint8_t)(y0 & 0xFF);
  d[2] = (uint8_t)(y1 >> 8);
  d[3] = (uint8_t)(y1 & 0xFF);
  LCD_WriteData(d, 4);

  LCD_WriteCmd(0x2C);                 /* RAMWR */
}

void ST7789_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
  uint16_t i;
  uint8_t hi = (uint8_t)(color >> 8);
  uint8_t lo = (uint8_t)(color & 0xFF);

  if (x >= ST7789_WIDTH || y >= ST7789_HEIGHT) return;
  if (x + w > ST7789_WIDTH)  w = ST7789_WIDTH - x;
  if (y + h > ST7789_HEIGHT) h = ST7789_HEIGHT - y;

  /* 先把一整行像素拼好，避免每个像素都调用一次 SPI */
  for (i = 0; i < w; i++)
  {
    s_line_buf[i * 2]     = hi;
    s_line_buf[i * 2 + 1] = lo;
  }

  LCD_SetWindow(x, y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));

  /* 整个矩形期间保持 CS 拉低，一次传一行 */
  LCD_DC_DATA();
  LCD_CS_LOW();
  for (i = 0; i < h; i++)
  {
    HAL_SPI_Transmit(&hspi2, s_line_buf, (uint16_t)(w * 2), 1000);
  }
  LCD_CS_HIGH();
}

void ST7789_Fill(uint16_t color)
{
  ST7789_FillRect(0, 0, ST7789_WIDTH, ST7789_HEIGHT, color);
}

void ST7789_Init(void)
{
  uint8_t d[5];

  /* 硬复位 */
  LCD_CS_HIGH();
  LCD_RST_HIGH();
  HAL_Delay(10);
  LCD_RST_LOW();
  HAL_Delay(20);
  LCD_RST_HIGH();
  HAL_Delay(120);

  LCD_WriteCmd(0x01);                 /* SWRESET 软复位 */
  HAL_Delay(150);

  LCD_WriteCmd(0x11);                 /* SLPOUT 退出睡眠 */
  HAL_Delay(120);

  LCD_WriteCmd(0x3A);                 /* COLMOD 像素格式 */
  LCD_WriteData8(0x55);               /* 16bit/pixel, RGB565 */

  LCD_WriteCmd(0x36);                 /* MADCTL 扫描方向 */
  LCD_WriteData8(0x00);               /* 竖屏，正常方向 */

  LCD_WriteCmd(0xB2);                 /* PORCTRL 前后肩 */
  d[0] = 0x0C; d[1] = 0x0C; d[2] = 0x00; d[3] = 0x33; d[4] = 0x33;
  LCD_WriteData(d, 5);

  LCD_WriteCmd(0xB7); LCD_WriteData8(0x35);   /* GCTRL 栅极电压 */
  LCD_WriteCmd(0xBB); LCD_WriteData8(0x19);   /* VCOMS 公共电压 */
  LCD_WriteCmd(0xC0); LCD_WriteData8(0x2C);   /* LCMCTRL */
  LCD_WriteCmd(0xC2); LCD_WriteData8(0x01);   /* VDVVRHEN */
  LCD_WriteCmd(0xC3); LCD_WriteData8(0x12);   /* VRHS */
  LCD_WriteCmd(0xC4); LCD_WriteData8(0x20);   /* VDVS */
  LCD_WriteCmd(0xC6); LCD_WriteData8(0x0F);   /* FRCTRL2 帧率 */
  LCD_WriteCmd(0xD0);                         /* PWCTRL1 电源控制 */
  d[0] = 0xA4; d[1] = 0xA1;
  LCD_WriteData(d, 2);

  LCD_WriteCmd(0xE0);                         /* PVGAMCTRL 正极性伽马 */
  {
    static const uint8_t pvg[14] = {
      0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F,
      0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x23
    };
    LCD_WriteData(pvg, sizeof(pvg));
  }
 
  LCD_WriteCmd(0xE1);                         /* NVGAMCTRL 负极性伽马 */
  {
    static const uint8_t nvg[14] = {
      0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F,
      0x44, 0x51, 0x2F, 0x1F, 0x1F, 0x20, 0x23
    };
    LCD_WriteData(nvg, sizeof(nvg));
  }

  LCD_WriteCmd(0x20);                 /* INVOFF 关闭反显（本屏不需要反显） */
  LCD_WriteCmd(0x13);                 /* NORON 普通显示模式 */
  HAL_Delay(10);
  LCD_WriteCmd(0x29);                 /* DISPON 开显示 */
  HAL_Delay(100);

  ST7789_Fill(ST7789_BLACK);
}
