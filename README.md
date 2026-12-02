# stm32-rtos-sensor

基于 STM32F103C8T6 + FreeRTOS 的多任务环境监测终端。采集光敏电阻的原始值，换算为电压与百分比，通过队列传给显示任务刷新 I2C OLED，同时支持串口命令查询与切页。

## 硬件

| 项目 | 型号 |
| --- | --- |
| 主控 | STM32F103C8T6（20KB RAM / 64KB Flash） |
| 显示 | 1.3 寸 OLED，ST7789 驱动，I2C 接口 |
| 传感器 | 光敏电阻模块（ADC 采集） |
| 调试 | USB-TTL 串口 |

## 任务划分

按「对响应速度的要求」排优先级，而不是按数据流顺序。

| 任务 | 优先级 | 栈（字） | 周期 | 职责 |
| --- | --- | --- | --- | --- |
| `CmdTask` | AboveNormal | 256 | 10 ms | 串口命令解析 |
| `SensorTask` | Normal | 128 | 200 ms | ADC 采样、换算、投递队列 |
| `DisplayTask` | Low | 192 | 阻塞等待 | OLED 刷新、切页重绘 |
| `IDLE` | Idle | 128 | — | 系统空闲任务 |

四个任务栈合计 704 字 ≈ 2.8KB，加上 4 个 TCB（约 100 字节/个），在 20KB RAM 里留出充足余量给内核对象与堆。

## 技术要点

**1. 长度为 1 的队列 + 覆盖写**

`xQueueCreate(1, sizeof(sensor_msg_t))`，传感器侧用 `xQueueOverwrite` 写入。

`xQueueOverwrite` 内部有硬性断言要求队列长度必须为 1。这种用法的语义是「只保留最新状态」——显示端要的永远是当前光照值，不是历史每一条。如果这里用 `xQueueSend` 配一个长队列，采样 200 ms 一次而显示刷新跟不上时，队列会积压过期数据，屏幕上滚动的就是几秒前的值。

**2. 显示任务阻塞而非轮询**

`DisplayTask` 阻塞在 `xQueueReceive(q, &msg, portMAX_DELAY)` 上，没有数据时完全不占 CPU。只在收到新数据或页面号变化时才重绘屏幕，避免无效刷新导致的闪烁。

**3. 栈大小逐个估算**

不是随手填 128。`CmdTask` 里有命令缓冲区、`printf` 调用和多层函数嵌套，给 256 字；`DisplayTask` 要画字符与图形，给 192 字；`SensorTask` 只是采样与算术，128 字足够。四个任务全填 1280 字会直接吃掉 20KB 的一半，系统起不来。

**4. 自写的 ST7789 驱动**

`st7789.c` 实现了初始化序列、窗口设置、写像素与画字符，封装成 `Screen_*` 接口供显示任务调用。

## 目录结构

```
Core/
├── Inc/
│   ├── FreeRTOSConfig.h     FreeRTOS 配置（堆大小、节拍、优先级数）
│   └── st7789.h             OLED 驱动接口
└── Src/
    ├── main.c               时钟、外设初始化、启动调度器
    ├── freertos.c           任务创建、队列创建、任务函数实现
    ├── app_cmd.c            命令解析（GET / PAGE / HELP）
    └── st7789.c             OLED 驱动实现
```

## 串口命令

| 命令 | 作用 |
| --- | --- |
| `GET` | 返回当前光照原始值、电压、百分比 |
| `PAGE n` | 切换显示页面 |
| `HELP` | 列出可用命令 |

命令以 `\r` 或 `\n` 结尾，串口助手需勾选「发送新行」。

## 运行现象

遮挡光敏电阻时，OLED 与串口输出同步变化：

```
raw=3160  mv=2541  light=0%
raw=2254  mv=1813  light=53%
raw=1011  mv=813   light=100%
```

## 编译

Keil MDK 5.36 + STM32CubeMX 生成工程，FreeRTOS 使用 CMSIS-RTOS v1 封装。

仓库内只保留与应用逻辑相关的源文件，CubeMX 自动生成的 HAL 库与启动文件未包含。
