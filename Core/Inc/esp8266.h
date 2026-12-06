#ifndef __ESP8266_H
#define __ESP8266_H

#include "main.h"

/*
 * ESP-12F（ESP8266）AT 指令驱动，挂在 USART2：
 *   PA2 (USART2_TX) -> ESP 的 RXD
 *   PA3 (USART2_RX) <- ESP 的 TXD
 *   3.3V -> VDD，GND -> GND（必须和 STM32 共地）
 *
 * 接收用中断 + 环形缓冲，不用阻塞轮询：
 * 彩屏整屏重画一次要 0.4 秒，阻塞读的话这段时间里 ESP 回的字节全丢。
 */

void Esp_Init(void);        /* 挂上第一次中断接收，上电调用一次 */
void Esp_OnRxComplete(void);/* 中断回调里调用，把字节搬进环形缓冲 */

void Esp_Flush(void);       /* 丢掉已收到的内容 */
void Esp_Send(const char *text);   /* 原样发出，不自动加换行 */

/* 等回应里出现某个关键字。等到返回 1，超时或收到 ERROR/FAIL 返回 0 */
int  Esp_Wait(const char *kw, uint32_t timeout_ms);

/* 发一行 AT 指令（自动补 \r\n）并等关键字 */
int  Esp_Cmd(const char *cmd, const char *kw, uint32_t timeout_ms);

/*
 * 走当前 TCP 连接发一段任意字节（可能是二进制，比如 MQTT 报文）。
 * 内部流程：AT+CIPSEND=<len> → 等 '>' → 发数据 → 等 SEND OK。
 * 成功返回 1。
 */
int  Esp_TcpSend(const uint8_t *data, uint16_t len);

/*
 * 取一包 ESP 上报的 TCP 数据。
 * ESP 收到服务器数据时会输出 "+IPD,<len>:<二进制内容>"，
 * 这个函数负责把那 <len> 个字节原样抠出来，丢掉外面的文本壳。
 * 取到一包返回 1，没有返回 0（不阻塞）。
 */
int  Esp_PollData(uint8_t *out, uint16_t max_len, uint16_t *out_len);

#endif /* __ESP8266_H */
