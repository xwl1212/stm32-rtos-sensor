/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
#include "main.h"
#include "cmsis_os.h"
#include "adc.h"
#include "i2c.h"
#include "spi.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

#include "bsp_uart.h"
#include "oled.h"
#include "app_adc.h"
#include "app_cmd.h"
#include "bsp_key.h"
#include "app_power.h"
#include "w25q64.h"
#include "st7789.h"
#include "esp8266.h"
#include "FreeRTOS.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */

uint16_t g_adc_raw = 0;     /* 最近一次原始采样值 0~4095，由 SensorTask 更新 */
uint16_t g_adc_avg = 0;     /* 8 点滑动平均后的值，由 SensorTask 更新 */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
void MX_FREERTOS_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
/* 显示相关的 ShowPercent / DrawFrame 已随三任务改造搬到 freertos.c 的 DisplayTask 里 */

/**
  * @brief  实心圆：中点画圆算法的填充版本
  * @note   只用整数加减，不依赖 math.h，也不占浮点运算单元
  */
static void Screen_FillCircle(uint16_t cx, uint16_t cy, uint16_t r, uint16_t color)
{
  int16_t x = (int16_t)r;
  int16_t y = 0;
  int16_t d = (int16_t)(1 - (int16_t)r);   /* 决策参数 */

  while (x >= y)
  {
    /* 圆的上下两段：以 x 为半宽 */
    ST7789_FillRect((uint16_t)(cx - x), (uint16_t)(cy + y), (uint16_t)(2 * x + 1), 1, color);
    ST7789_FillRect((uint16_t)(cx - x), (uint16_t)(cy - y), (uint16_t)(2 * x + 1), 1, color);

    /* 圆的左右两段：以 y 为半宽 */
    ST7789_FillRect((uint16_t)(cx - y), (uint16_t)(cy + x), (uint16_t)(2 * y + 1), 1, color);
    ST7789_FillRect((uint16_t)(cx - y), (uint16_t)(cy - x), (uint16_t)(2 * y + 1), 1, color);

    y++;
    if (d <= 0)
    {
      d += (int16_t)(2 * y + 1);
    }
    else
    {
      x--;
      d += (int16_t)(2 * (y - x) + 1);
    }
  }
}

/**
  * @brief  彩屏开机画面：彩条 + 灰度渐变 + 实心圆
  * @note   只在启动时画一次，之后不再刷新，不占用 CPU。
  *         所有图形都用 ST7789_FillRect 拼出来，不需要字库和图片文件。
  */
static void Screen_ShowDemo(void)
{
  static const uint16_t bars[8] = {
    ST7789_RED, ST7789_GREEN, ST7789_BLUE, ST7789_YELLOW,
    ST7789_CYAN, ST7789_MAGENTA, ST7789_WHITE, 0x7BEF
  };
  uint8_t  i;
  uint16_t gray;
  uint16_t color;

  ST7789_Init();                       /* 内部最后会刷一屏黑色 */

  /* 上半部分 y=0~119：8 段竖彩条，每段 30 像素宽 */
  for (i = 0; i < 8; i++)
  {
    ST7789_FillRect((uint16_t)(i * 30), 0, 30, 120, bars[i]);
  }

  /* 中间 y=120~199：从黑到白的灰度渐变，8 级，每级 10 像素高 */
  for (i = 0; i < 8; i++)
  {
    gray  = (uint16_t)(i * 36);                                   /* 0,36,...,252 */
    color = (uint16_t)(((gray >> 3) << 11) | ((gray >> 2) << 5) | (gray >> 3));
    ST7789_FillRect(0, (uint16_t)(120 + i * 10), ST7789_WIDTH, 10, color);
  }

  /* 下半部分 y=200~319：黑底上的红色实心圆 */
  Screen_FillCircle(120, 260, 50, ST7789_RED);
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_I2C1_Init();
  MX_USART1_UART_Init();
  MX_ADC1_Init();
  MX_SPI1_Init();
  MX_SPI2_Init();
  MX_USART2_UART_Init();
  /* USER CODE BEGIN 2 */

  printf("\r\nboot\r\n");

  OLED_Init();                /* 初始化屏幕 */
  App_AdcInit();              /* ADC 校准一次 */
  BspUart_Init();             /* 打开串口中断接收 */
  Esp_Init();                 /* 挂上 USART2 中断接收，ESP8266 靠它收数据 */
  Cmd_Init();                 /* 页号回到第 1 页 */

  /* Power_Task() 目前不在任何任务里调用：STOP 会停掉 SysTick，
     RTOS 下这样会冻结调度。低功耗留到后面用 tickless 方案再做 */
  Power_Init();

  /* SPI Flash 自检：正常应打印 EF 40 17 */
  W25Q_Init();

  /* 彩屏开机画面：只在启动时画一次，之后不刷新 */
  Screen_ShowDemo();

  /* USER CODE END 2 */

  /* Call init function for freertos objects (in cmsis_os2.c) */
  MX_FREERTOS_Init();

  /* Start scheduler */
  osKernelStart();

  /* We should never get here as control is now taken by the scheduler */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    /* 业务逻辑已全部搬进 FreeRTOS 任务（freertos.c），这里不会再被执行 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADC;
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM4 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM4)
  {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */

  /* USER CODE END Callback 1 */
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
