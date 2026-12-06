#include "esp8266.h"
#include "usart.h"
#include <string.h>
#include <stdio.h>
#include "cmsis_os.h"

#define ESP_RX_SIZE     512     /* 环形缓冲深度，AT 回应最长也就一两百字节 */

static uint8_t  s_buf[ESP_RX_SIZE];
static volatile uint16_t s_head;    /* 中断里往前推 */
static volatile uint16_t s_tail;    /* 任务里往前推 */
static uint8_t  s_byte;             /* HAL 每次收一个字节，收完再重新挂起 */

/* +IPD 解析状态：0 等 '+'，1 匹配 "IPD,"，2 读长度，3 收数据 */
static uint8_t  s_ipd_st;
static uint8_t  s_ipd_mi;
static uint16_t s_ipd_need;
static uint16_t s_ipd_got;

void Esp_Init(void)
{
  s_head = 0;
  s_tail = 0;
  s_ipd_st = 0;
  s_ipd_mi = 0;
  s_ipd_need = 0;
  s_ipd_got = 0;
  HAL_UART_Receive_IT(&huart2, &s_byte, 1);
}

/* 由 bsp_uart.c 的 HAL_UART_RxCpltCallback 转进来（USART2 分支） */
void Esp_OnRxComplete(void)
{
  uint16_t next = (uint16_t)((s_head + 1) % ESP_RX_SIZE);

  if (next != s_tail)               /* 没满才写，满了丢这一个字节 */
  {
    s_buf[s_head] = s_byte;
    s_head = next;
  }

  HAL_UART_Receive_IT(&huart2, &s_byte, 1);
}

void Esp_Flush(void)
{
  s_tail = s_head;
}

void Esp_Send(const char *text)
{
  HAL_UART_Transmit(&huart2, (uint8_t *)text, (uint16_t)strlen(text), 1000);
}

static uint8_t Esp_GetByte(uint8_t *b)
{
  if (s_head == s_tail)
  {
    return 0;
  }
  *b = s_buf[s_tail];
  s_tail = (uint16_t)((s_tail + 1) % ESP_RX_SIZE);
  return 1;
}

/*
 * 一直收到出现 kw 或者超时。
 * 顺手把每一行打到调试口，出问题能一眼看出 ESP 到底回了什么。
 */
int Esp_Wait(const char *kw, uint32_t timeout_ms)
{
  char     line[96];
  uint8_t  n = 0;
  uint8_t  b;
  uint32_t t0 = HAL_GetTick();

  line[0] = '\0';

  for (;;)
  {
    while (Esp_GetByte(&b))
    {
      if (b == '\r' || b == '\n')
      {
        if (n > 0)
        {
          line[n] = '\0';
          printf("  <- %s\r\n", line);

          if (strstr(line, kw) != NULL)      { return 1; }
          if (strstr(line, "ERROR") != NULL) { return 0; }
          if (strstr(line, "FAIL") != NULL)  { return 0; }
          n = 0;
          line[0] = '\0';
        }
      }
      else if (n < (uint8_t)(sizeof(line) - 1))
      {
        line[n++] = (char)b;
        line[n]   = '\0';

        /*
         * '>' 提示符后面不带换行，所以不能只在换行处比对，
         * 必须边收边查。
         */
        if (strstr(line, kw) != NULL)
        {
          return 1;
        }
      }
    }

    if ((HAL_GetTick() - t0) >= timeout_ms)
    {
      return 0;
    }

    osDelay(1);          /* 让出 CPU，别把低优先级的显示任务饿死 */
  }
}

int Esp_Cmd(const char *cmd, const char *kw, uint32_t timeout_ms)
{
  Esp_Flush();

  printf("-> %s\r\n", cmd);
  Esp_Send(cmd);
  Esp_Send("\r\n");

  return Esp_Wait(kw, timeout_ms);
}

int Esp_TcpSend(const uint8_t *data, uint16_t len)
{
  char cmd[32];

  Esp_Flush();

  sprintf(cmd, "AT+CIPSEND=%u", (unsigned)len);
  printf("-> %s\r\n", cmd);
  Esp_Send(cmd);
  Esp_Send("\r\n");

  /* 必须先等到 '>' 才能往里塞数据，这是 CIPSEND 的握手 */
  if (Esp_Wait(">", 2000) != 1)
  {
    printf(">> no '>' prompt\r\n");
    return 0;
  }

  HAL_UART_Transmit(&huart2, (uint8_t *)data, len, 1000);

  return Esp_Wait("SEND OK", 5000);
}

/*
 * 从字节流里抠出 +IPD 的数据部分。
 * 流里混着 "OK"、"Recv 26 bytes" 这些文本，所以要逐字节跑状态机，
 * 不能按行切——二进制内容里本来就可能带 \r\n。
 */
int Esp_PollData(uint8_t *out, uint16_t max_len, uint16_t *out_len)
{
  uint8_t b;

  while (Esp_GetByte(&b))
  {
    switch (s_ipd_st)
    {
      case 0:                                   /* 等 '+' */
        if (b == (uint8_t)'+')
        {
          s_ipd_mi = 0;
          s_ipd_st = 1;
        }
        break;

      case 1:                                   /* 匹配 "IPD," */
        if (b == (uint8_t)"IPD,"[s_ipd_mi])
        {
          s_ipd_mi++;
          if (s_ipd_mi == 4)
          {
            s_ipd_need = 0;
            s_ipd_st   = 2;
          }
        }
        else
        {
          s_ipd_st = (b == (uint8_t)'+') ? 1 : 0;
          s_ipd_mi = 0;
        }
        break;

      case 2:                                   /* 读长度，直到 ':' */
        if (b >= (uint8_t)'0' && b <= (uint8_t)'9')
        {
          s_ipd_need = (uint16_t)(s_ipd_need * 10 + (uint16_t)(b - (uint8_t)'0'));
        }
        else if (b == (uint8_t)':')
        {
          s_ipd_got = 0;
          s_ipd_st  = (s_ipd_need == 0) ? 0 : 3;
          if (s_ipd_need == 0)
          {
            *out_len = 0;
            return 1;
          }
        }
        else
        {
          s_ipd_st = 0;
        }
        break;

      case 3:                                   /* 收数据 */
        if (s_ipd_got < max_len)
        {
          out[s_ipd_got] = b;
        }
        s_ipd_got++;
        if (s_ipd_got >= s_ipd_need)
        {
          *out_len = (s_ipd_got > max_len) ? max_len : s_ipd_got;
          s_ipd_st = 0;
          return 1;
        }
        break;

      default:
        s_ipd_st = 0;
        break;
    }
  }

  return 0;
}
