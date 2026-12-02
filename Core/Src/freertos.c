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
#include "app_adc.h"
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

static QueueHandle_t s_sensor_q;      /* 采样队列，长度 1 */
static osThreadId    s_sensor_task;   /* 三个任务句柄，创建失败时用来判断 */
static osThreadId    s_display_task;
static osThreadId    s_cmd_task;
/* USER CODE END Variables */
osThreadId defaultTaskHandle;

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */
static void SensorTask (void const *argument);
static void DisplayTask(void const *argument);
static void CmdTask    (void const *argument);
static void DrawFrame  (void);
static void ShowPercent(uint8_t x, uint8_t page, uint8_t pct);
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

/* USER CODE BEGIN 5 */
/*
 * 下面两个画图函数原来在 main.c 的主循环里，
 * 现在只有 DisplayTask 会用，所以搬过来并保持 static。
 */

/* 显示 1~3 位百分数，右对齐。先写三个空格是为了擦掉原来更长数字的高位 */
static void ShowPercent(uint8_t x, uint8_t page, uint8_t pct)
{
  OLED_ShowString(x, page, "   ");

  if (pct >= 100)
  {
    OLED_ShowNum(x, page, pct, 3);
  }
  else if (pct >= 10)
  {
    OLED_ShowNum(x + 8, page, pct, 2);
  }
  else
  {
    OLED_ShowNum(x + 16, page, pct, 1);
  }
}

/* 画当前页的固定框架（标题和文字标签），不含数值 */
static void DrawFrame(void)
{
  if (g_page == 1)
  {
    OLED_ShowString(0, 0, "ENV MONITOR");
    OLED_ShowString(0, 2, "LIGHT");
    OLED_ShowString(72, 2, "%");
    OLED_ShowString(32, 4, "V");
    OLED_ShowBar(6, 0);
  }
  else
  {
    OLED_ShowString(0, 0, "ENV DATA");
    OLED_ShowString(0, 2, "RAW");
    OLED_ShowString(0, 4, "AVG");
    OLED_ShowString(0, 6, "V");
  }
}

/*
 * 任务 1：采集
 * 优先级 Normal，每 200ms 采一次，算完就丢进队列。
 * 它不碰屏幕，所以即使 OLED 刷得慢也不会拖累采样节奏。
 */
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

    /* app_cmd.c 的 GET 命令还在读这两个全局量，保持同步 */
    g_adc_raw = msg.raw;
    g_adc_avg = msg.avg;

    /* 队列长度是 1，用覆盖写：显示任务没来得及取时，旧值直接被新值冲掉，
       既不堆积也不会阻塞采样 */
    xQueueOverwrite(s_sensor_q, &msg);

    osDelay(SENSOR_PERIOD_MS);
  }
}

/*
 * 任务 2：显示
 * 优先级 Low，阻塞等队列。没有新数据时完全不占 CPU。
 * OLED 刷一屏要几十毫秒，放在低优先级不会影响采样和串口响应。
 */
static void DisplayTask(void const *argument)
{
  sensor_msg_t msg;
  uint8_t last_page = 0;
  uint8_t last_pct  = 255;

  (void)argument;

  for (;;)
  {
    /* 没有新数据就一直挂在这里，直到采集任务写队列 */
    if (xQueueReceive(s_sensor_q, &msg, portMAX_DELAY) != pdTRUE)
    {
      continue;
    }

    /* 页号被 CmdTask 改过：清屏重画框架。
       g_page 是 uint8_t，Cortex-M3 单字节读写是原子的，不需要加锁 */
    if (g_page != last_page)
    {
      last_page = g_page;
      last_pct  = 255;          /* 强制重画进度条 */
      OLED_Clear();
      DrawFrame();
    }

    if (g_page == 1)
    {
      const char *level;

      if (msg.pct < 15)
      {
        level = "DARK  ";
      }
      else if (msg.pct < 60)
      {
        level = "NORMAL";
      }
      else
      {
        level = "BRIGHT";
      }

      ShowPercent(48, 2, msg.pct);

      OLED_ShowNum(0, 4, msg.mv / 1000, 1);
      OLED_ShowChar(8, 4, '.');
      OLED_ShowNum(16, 4, (msg.mv % 1000) / 10, 2);
      OLED_ShowString(64, 4, level);

      /* 百分比没变就不重画进度条，省一次 128 字节的 I2C 传输 */
      if (msg.pct != last_pct)
      {
        last_pct = msg.pct;
        OLED_ShowBar(6, (uint8_t)((uint32_t)msg.pct * 128 / 100));
      }
    }
    else
    {
      OLED_ShowNum(32, 2, msg.raw, 4);
      OLED_ShowNum(32, 4, msg.avg, 4);
      OLED_ShowNum(16, 6, msg.mv / 1000, 1);
      OLED_ShowChar(24, 6, '.');
      OLED_ShowNum(32, 6, (msg.mv % 1000) / 10, 2);
    }
  }
}

/*
 * 任务 3：命令与按键
 * 优先级 AboveNormal，保证串口输入不被刷屏拖慢。
 * 10ms 轮询一次：足够按键消抖，也不会白烧 CPU。
 */
static void CmdTask(void const *argument)
{
  (void)argument;

  for (;;)
  {
    Cmd_Process();          /* 串口命令，内部只搬环形缓冲，不阻塞 */

    if (BspKey_Scan())      /* 按键按一下就翻页 */
    {
      Cmd_NextPage();
    }

    osDelay(CMD_PERIOD_MS);
  }
}
/* USER CODE END 5 */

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
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* definition and creation of defaultTask */
  osThreadDef(defaultTask, StartDefaultTask, osPriorityNormal, 0, 128);
  defaultTaskHandle = osThreadCreate(osThread(defaultTask), NULL);

  /* USER CODE BEGIN RTOS_THREADS */
  /* 栈单位是"字"，1 字 = 4 字节：
     sensor  128 字 = 512 B
     display 192 字 = 768 B
     cmd     256 字 = 1024 B（里面有 printf，要给足） */
  osThreadDef(sensorTask,  SensorTask,  osPriorityNormal,      0, 128);
  osThreadDef(displayTask, DisplayTask, osPriorityLow,         0, 192);
  osThreadDef(cmdTask,     CmdTask,     osPriorityAboveNormal, 0, 256);

  s_sensor_task  = osThreadCreate(osThread(sensorTask),  NULL);
  s_display_task = osThreadCreate(osThread(displayTask), NULL);
  s_cmd_task     = osThreadCreate(osThread(cmdTask),     NULL);

  /* 堆不够时 osThreadCreate 会返回 NULL，但编译不会报错，所以这里必须自己查 */
  if ((s_sensor_q == NULL) || (s_sensor_task == NULL) ||
      (s_display_task == NULL) || (s_cmd_task == NULL))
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

/* USER CODE END Application */

