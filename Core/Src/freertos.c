/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * File Name          : freertos.c
  * Description        : Code for freertos applications
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "task.h"
#include "main.h"
#include "cmsis_os.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"
#include "bsp_uart.h"
#include "oled.h"
#include "st7789.h"
#include "app_adc.h"
#include "esp8266.h"
#include "mqtt.h"
#include "app_cmd.h"
#include "bsp_key.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
/* 一条采样数据的完整快照。用结构体一次传完，
   显示任务拿到的一定是同一次采样的 raw/avg/mv/pct，不会出现"半新半旧" */
typedef struct
{
  uint16_t raw;     /* 原始值 0~4095 */
  uint16_t avg;     /* 8 点滑动平均后的值 */
  uint16_t mv;      /* 换算后的电压，单位 mV */
  uint8_t  pct;     /* 光照百分比 0~100 */
} sensor_msg_t;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define SENSOR_PERIOD_MS    200   /* 采样周期 */
#define CMD_PERIOD_MS       10    /* 命令/按键轮询周期 */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN Variables */
/* main.c 里的全局采样值，app_cmd.c 的 GET 命令还在读，这里保持同步 */
extern uint16_t g_adc_raw;
extern uint16_t g_adc_avg;

static QueueHandle_t s_sensor_q;      /* 采样队列，长度 1，给显示任务用 */
static QueueHandle_t s_pub_q;         /* 采样队列，长度 1，给 ESP 发布用 */
static osThreadId    s_sensor_task;   /* 三个任务句柄，创建失败时用来判断 */
static osThreadId    s_display_task;
static osThreadId    s_cmd_task;
static osThreadId    s_esp_task;
/* USER CODE END Variables */
osThreadId defaultTaskHandle;

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */
static void SensorTask (void const *argument);
static void DisplayTask(void const *argument);
static void CmdTask    (void const *argument);
static void EspTask    (void const *argument);
static void DrawColorGauge(const sensor_msg_t *m);
static void DrawOledGauge (const sensor_msg_t *m);
static void DrawLabelNum  (uint16_t x, uint16_t y, const char *label,
                           uint16_t val, uint16_t color);
/* USER CODE END FunctionPrototypes */

void StartDefaultTask(void const * argument);

void MX_FREERTOS_Init(void); /* (MISRA C 2004 rule 8.1) */

/* GetIdleTaskMemory prototype (linked to static allocation support) */
void vApplicationGetIdleTaskMemory( StaticTask_t **ppxIdleTaskTCBBuffer, StackType_t **ppxIdleTaskStackBuffer, uint32_t *pulIdleTaskStackSize );

/* Hook prototypes */
void vApplicationStackOverflowHook(xTaskHandle xTask, signed char *pcTaskName);

/* USER CODE BEGIN 4 */
__weak void vApplicationStackOverflowHook(xTaskHandle xTask, signed char *pcTaskName)
{
   /* Run time stack overflow checking is performed if
   configCHECK_FOR_STACK_OVERFLOW is defined to 1 or 2. This hook function is
   called if a stack overflow is detected. */
}
/* USER CODE END 4 */

/* USER CODE BEGIN GET_IDLE_TASK_MEMORY */
static StaticTask_t xIdleTaskTCBBuffer;
static StackType_t xIdleStack[configMINIMAL_STACK_SIZE];

void vApplicationGetIdleTaskMemory( StaticTask_t **ppxIdleTaskTCBBuffer, StackType_t **ppxIdleTaskStackBuffer, uint32_t *pulIdleTaskStackSize )
{
  *ppxIdleTaskTCBBuffer = &xIdleTaskTCBBuffer;
  *ppxIdleTaskStackBuffer = &xIdleStack[0];
  *pulIdleTaskStackSize = configMINIMAL_STACK_SIZE;
  /* place for user code */
}
/* USER CODE END GET_IDLE_TASK_MEMORY */

/**
  * @brief  FreeRTOS initialization
  * @param  None
  * @retval None
  */
void MX_FREERTOS_Init(void) {
  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* USER CODE BEGIN RTOS_MUTEX */
  /* add mutexes, ... */
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
  /* 长度 1、元素是 sensor_msg_t。配合 xQueueOverwrite 只保留最新值 */
  s_sensor_q = xQueueCreate(1, sizeof(sensor_msg_t));
  /* 同一个结构体再开一条队列给 ESP 任务，两个消费者各拿一份，互不干扰 */
  s_pub_q    = xQueueCreate(1, sizeof(sensor_msg_t));
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* definition and creation of defaultTask */
  osThreadDef(defaultTask, StartDefaultTask, osPriorityNormal, 0, 128);
  defaultTaskHandle = osThreadCreate(osThread(defaultTask), NULL);

  /* USER CODE BEGIN RTOS_THREADS */
  /* 栈单位是"字"，1 字 = 4 字节：
     sensor  128 字 = 512 B
     display 384 字 = 1536 B（里面要画字，ShowChar 的临时行缓冲在栈上）
     cmd     256 字 = 1024 B（里面有 printf，要给足）
     esp     384 字 = 1536 B（AT 回应逐行 printf，还要拼 MQTT 报文） */
  osThreadDef(sensorTask,  SensorTask,  osPriorityNormal,      0, 128);
  osThreadDef(displayTask, DisplayTask, osPriorityLow,         0, 384);
  osThreadDef(cmdTask,     CmdTask,     osPriorityAboveNormal, 0, 256);
  osThreadDef(espTask,     EspTask,     osPriorityNormal,      0, 384);

  s_sensor_task  = osThreadCreate(osThread(sensorTask),  NULL);
  s_display_task = osThreadCreate(osThread(displayTask), NULL);
  s_cmd_task     = osThreadCreate(osThread(cmdTask),     NULL);
  s_esp_task     = osThreadCreate(osThread(espTask),     NULL);

  /* 堆不够时 osThreadCreate 会返回 NULL，但编译不会报错，所以这里必须自己查 */
  if ((s_sensor_q == NULL) || (s_pub_q == NULL) ||
      (s_sensor_task == NULL) ||
      (s_display_task == NULL) || (s_cmd_task == NULL) ||
      (s_esp_task == NULL))
  {
    printf(">> task create failed, free heap=%u\r\n",
           (unsigned)xPortGetFreeHeapSize());
    for (;;)
    {
      osDelay(1000);
    }
  }
  /* USER CODE END RTOS_THREADS */

}

/* USER CODE BEGIN Header_StartDefaultTask */
/**
  * @brief  Function implementing the defaultTask thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_StartDefaultTask */
void StartDefaultTask(void const * argument)
{
  /* USER CODE BEGIN StartDefaultTask */
  /* 彩屏点屏测试已通过，测试代码已撤除 */
  for(;;)
  {
    osDelay(1000);
  }
  /* USER CODE END StartDefaultTask */
}

/* Private application code --------------------------------------------------*/
/* USER CODE BEGIN Application */

/* ================== 彩屏配色 ================== */
#define UI_BG       ST7789_BLACK
#define UI_TITLE    0x18E3    /* 深灰蓝，标题条底色 */
#define UI_TRACK    0x2104    /* 进度条底槽 */

/* 光越强颜色越"热"：暗=蓝，中=绿，强=红 */
static uint16_t PctColor(uint8_t pct)
{
  if (pct < 30) { return (uint16_t)0x04BF; }   /* 暗蓝 */
  if (pct < 70) { return ST7789_GREEN; }
  return ST7789_RED;
}

/* 一行 "RAW 1234"：左边 4 个字符的标签，右边 4 位定长数字 */
static void DrawLabelNum(uint16_t x, uint16_t y, const char *label,
                         uint16_t val, uint16_t color)
{
  ST7789_ShowString(x, y, label, color, UI_BG, 1);
  ST7789_ShowNum((uint16_t)(x + 4 * 8), y, val, 4, color, UI_BG, 1);
}

/*
 * 彩屏整屏重画：一次填 240x320 全屏，再叠标题条、超大百分比、
 * 彩色进度条、三行明细。整屏传输约 0.27 秒（SPI2 4.5MHz），
 * 所以只在数据真变了的时候才调用。
 */
static void DrawColorGauge(const sensor_msg_t *m)
{
  char     buf[4];
  uint8_t  digits;
  uint16_t color = PctColor(m->pct);
  uint16_t x, w, fill;

  ST7789_Fill(UI_BG);

  /* 1. 顶部标题条 */
  ST7789_FillRect(0, 0, ST7789_WIDTH, 44, UI_TITLE);
  ST7789_ShowString(12, 14, "LIGHT MONITOR", ST7789_WHITE, UI_TITLE, 1);

  /* 2. 中间超大百分比：scale=4 时一个字 32x64 */
  digits = (m->pct >= 100) ? 3 : ((m->pct >= 10) ? 2 : 1);
  buf[0] = (char)('0' + m->pct / 100);
  buf[1] = (char)('0' + (m->pct / 10) % 10);
  buf[2] = (char)('0' + m->pct % 10);
  buf[3] = '\0';

  w = (uint16_t)(digits * 32);
  x = (uint16_t)((ST7789_WIDTH - w) / 2);
  ST7789_ShowString(x, 64, &buf[3 - digits], color, UI_BG, 4);
  ST7789_ShowChar((uint16_t)(x + w + 2), 108, '%', color, UI_BG, 2);

  /* 3. 进度条：白框 + 深色底槽 + 彩色填充 */
  ST7789_FillRect(10, 176, 220, 48, ST7789_WHITE);
  ST7789_FillRect(14, 180, 212, 40, UI_TRACK);
  fill = (uint16_t)((uint32_t)212 * m->pct / 100);
  if (fill > 0)
  {
    ST7789_FillRect(14, 180, fill, 40, color);
  }

  /* 4. 底部三行明细 */
  DrawLabelNum(12, 240, "RAW ", m->raw, ST7789_WHITE);
  DrawLabelNum(12, 264, "AVG ", m->avg, ST7789_WHITE);
  DrawLabelNum(12, 288, "MV  ", m->mv,  ST7789_WHITE);
}

/* 单色屏：第 1 页只显示一个核心数据（百分比 + 进度条），
   第 2 页给原始值明细。按键 / 串口 PAGE 命令切换（g_page） */
static void DrawOledGauge(const sensor_msg_t *m)
{
  if (g_page == 2)
  {
    OLED_ShowString(0, 0, "RAW DATA");
    OLED_ShowString(0, 2, "RAW");
    OLED_ShowNum(32, 2, m->raw, 4);
    OLED_ShowString(0, 4, "AVG");
    OLED_ShowNum(32, 4, m->avg, 4);
    OLED_ShowString(0, 6, "MV");
    OLED_ShowNum(32, 6, m->mv, 4);
    return;
  }

  OLED_ShowString(0, 0, "LIGHT");
  OLED_ShowNum(48, 0, m->pct, 3);
  OLED_ShowChar(72, 0, '%');

  OLED_ShowBar(1, (uint8_t)((uint32_t)m->pct * 128 / 100));

  OLED_ShowString(0, 2, "RAW");
  OLED_ShowNum(32, 2, m->raw, 4);
  OLED_ShowString(72, 2, "MV");
  OLED_ShowNum(88, 2, m->mv, 4);
}

/* 采集任务：每 200ms 读一次光敏，满窗口平均后整包塞进队列 */
static void SensorTask(void const *argument)
{
  sensor_msg_t msg;

  (void)argument;

  for (;;)
  {
    msg.raw = App_AdcReadRaw();
    msg.avg = App_AdcSmooth(msg.raw);
    msg.mv  = (uint16_t)((uint32_t)msg.avg * APP_ADC_VREF / APP_ADC_FULL);
    msg.pct = App_AdcPercent(msg.avg);

    g_adc_raw = msg.raw;          /* app_cmd.c 的 GET 还要读这两个全局量 */
    g_adc_avg = msg.avg;

    xQueueOverwrite(s_sensor_q, &msg);   /* 给显示任务 */
    xQueueOverwrite(s_pub_q,    &msg);   /* 给 ESP 任务 */
    osDelay(SENSOR_PERIOD_MS);
  }
}

/* 显示任务：阻塞等队列，数据变了才重画两块屏 */
static void DisplayTask(void const *argument)
{
  sensor_msg_t msg;
  sensor_msg_t last = { 0, 0, 0, 0 };
  uint16_t     diff;
  uint8_t      first = 1;
  uint8_t      last_page = g_page;

  (void)argument;

  OLED_Clear();
  ST7789_Fill(UI_BG);

  for (;;)
  {
    if (xQueueReceive(s_sensor_q, &msg, portMAX_DELAY) != pdTRUE)
    {
      continue;
    }

    diff = (msg.mv > last.mv) ? (uint16_t)(msg.mv - last.mv)
                              : (uint16_t)(last.mv - msg.mv);

    /* 翻页时先清屏，否则长字符串会留残影 */
    if (g_page != last_page)
    {
      OLED_Clear();
      last_page = g_page;
      first     = 1;
    }

    /* 整屏重画要 0.27 秒，光照没变化就别刷，否则屏一直在闪 */
    if (first || (msg.pct != last.pct) || (diff >= 20))
    {
      DrawColorGauge(&msg);
      DrawOledGauge(&msg);
      last  = msg;
      first = 0;
    }
  }
}

/* 命令任务：轮询串口命令 + 按键消抖扫描 */
static void CmdTask(void const *argument)
{
  (void)argument;

  for (;;)
  {
    Cmd_Process();

    if (BspKey_Scan())
    {
      Cmd_NextPage();
    }

    osDelay(CMD_PERIOD_MS);
  }
}

/*
 * ESP8266 任务：现在的阶段是"AT 探针"，只做三件事——
 *   1. 确认 AT 通不通（接线、供电、波特率）
 *   2. 打固件版本 AT+GMR（决定后面用 AT+MQTTCONN 还是自己拼 MQTT 报文）
 *   3. 看 STA 模式下有没有分到 IP
 * 后面接 MQTT 时，在这个任务里接着往下写就行。
 */
static void EspTask(void const *argument)
{
  (void)argument;

  osDelay(500);                      /* 等 ESP 上电稳定，别一上来就发 AT */

  printf("\r\n===== ESP8266 AT probe =====\r\n");

  if (Esp_Cmd("AT", "OK", 1000) != 1)
  {
    printf(">> AT no reply: check TX/RX swap, 3.3V, GND\r\n");
  }

  Esp_Cmd("ATE0",     "OK", 1000);   /* 关回显，后面的回应干净些 */
  Esp_Cmd("AT+GMR",   "OK", 2000);   /* 关键：固件版本 */
  Esp_Cmd("AT+CWMODE=1", "OK", 2000);
  Esp_Cmd("AT+CIFSR", "OK", 3000);   /* 有没有分到 IP，没连 WiFi 时会报 ERROR */

  /*
   * 连手机热点。ESP8266 只支持 2.4GHz，热点必须开 2.4GHz 频段，
   * 否则会返回 +CWJAP:3（找不到 AP）。
   * 用 _CUR 版本：只改当前运行配置，不写 Flash，反复调试不磨损。
   */
  if (Esp_Cmd("AT+CWJAP_CUR=\"HONOR80GT\",\"12345678\"", "OK", 20000) == 1)
  {
    Esp_Cmd("AT+CIFSR", "OK", 3000);   /* 这次应该能拿到 STAIP */

    /* TCP 连公共 broker，成功会先回 CONNECT 再回 OK */
    if (Esp_Cmd("AT+CIPSTART=\"TCP\",\"broker.emqx.io\",1883", "OK", 15000) == 1)
    {
      uint8_t  frame[96];
      uint16_t len;

      printf(">> TCP to broker.emqx.io:1883 OK\r\n");

      /* 自己拼 MQTT CONNECT，丢进这条 TCP */
      len = Mqtt_BuildConnect(frame, "xwl_stm32_01");
      printf(">> CONNECT frame = %u bytes\r\n", (unsigned)len);

      if (Esp_TcpSend(frame, len) == 1)
      {
        uint8_t  pkt[32];
        uint16_t pn = 0;
        uint32_t t0;

        printf(">> MQTT CONNECT sent, wait CONNACK\r\n");

        t0 = HAL_GetTick();
        while (((HAL_GetTick() - t0) < 3000) && (pn == 0))
        {
          if (Esp_PollData(pkt, sizeof(pkt), &pn) != 1)
          {
            osDelay(10);
          }
        }

        if ((pn >= 4) && (pkt[0] == 0x20))
        {
          printf(">> CONNACK rc=%u (0 = accepted)\r\n", (unsigned)pkt[3]);

          if (pkt[3] == 0)
          {
            uint8_t  pub[96];
            uint16_t pub_len;
            char     js[48];
            int      jn;
            uint8_t  cnt = 0;

            printf(">> MQTT connected, start publishing\r\n");

            /*
             * 进发布循环，永不返回。
             * 采样是 200ms 一次，这里攒 5 次再发，等于 1 秒一条，
             * 顺带也满足 broker 的 keepalive（60 秒内有数据就不用发 PINGREQ）。
             */
            for (;;)
            {
              sensor_msg_t m;

              if (xQueueReceive(s_pub_q, &m, pdMS_TO_TICKS(1000)) != pdTRUE)
              {
                continue;
              }

              cnt++;
              if (cnt < 5)
              {
                continue;
              }
              cnt = 0;

              jn = sprintf(js, "{\"pct\":%u,\"raw\":%u,\"mv\":%u}",
                           (unsigned)m.pct, (unsigned)m.raw, (unsigned)m.mv);

              pub_len = Mqtt_BuildPublish(pub, "xwl/stm32/light",
                                          (const uint8_t *)js, (uint16_t)jn);

              if (Esp_TcpSend(pub, pub_len) != 1)
              {
                printf(">> publish failed\r\n");
              }
            }
          }
        }
        else
        {
          printf(">> no CONNACK\r\n");
        }
      }
      else
      {
        printf(">> MQTT CONNECT send failed\r\n");
      }
    }
    else
    {
      printf(">> TCP connect failed (DNS? network?)\r\n");
    }
  }
  else
  {
    printf(">> WiFi join failed: check 2.4GHz band / password\r\n");
  }

  printf("===== probe done =====\r\n");

  for (;;)
  {
    osDelay(1000);
  }
}

/* USER CODE END Application */

