# stm32-rtos-sensor

基于 STM32F103C8T6 + FreeRTOS 的多任务环境监测终端。ADC 采集光敏电阻，经滑动平均换算为电压与光照百分比，一路驱动 ST7789 彩屏与 SSD1306 OLED，一路经 ESP8266 以 MQTT 3.1.1 报文上报至公共 broker。

## 硬件

| 项目 | 型号 |
| --- | --- |
| 主控 | STM32F103C8T6（20KB RAM / 64KB Flash） |
| 主屏 | 2.4 寸 ST7789 彩屏，240×320，SPI2 接口，4.5 MHz |
| 辅屏 | 0.96 寸 SSD1306 OLED，128×64，I2C1 接口 |
| 传感器 | 光敏电阻模块，ADC1_IN0，12 位采样 |
| 联网 | ESP-12F（ESP8266），AT 固件 1.7.4，USART2 @ 115200 |
| 调试 | USART1 @ 115200 |

## 任务划分

按「对响应速度的要求」排优先级，而不是按数据流顺序。

| 任务 | 优先级 | 栈（字） | 职责 |
| --- | --- | --- | --- |
| `CmdTask` | AboveNormal | 256 | 串口命令解析（GET / PAGE / HELP） |
| `SensorTask` | Normal | 128 | ADC 采样、滑动平均、投递队列 |
| `DisplayTask` | Low | 384 | 彩屏仪表盘与 OLED 刷新 |
| `EspTask` | Normal | 384 | AT 指令驱动、MQTT 报文封装与上报 |

四个应用任务栈合计 1152 字 ≈ 4.5KB，FreeRTOS 堆配置 6144 字节。`osThreadCreate` 失败只返回 NULL 不报错，创建后逐个判空。

## 技术要点

**1. 长度为 1 的队列 + 覆盖写**

`xQueueCreate(1, sizeof(sensor_msg_t))`，传感器侧用 `xQueueOverwrite` 写入。

`xQueueOverwrite` 内部有硬性断言要求队列长度必须为 1。这种用法的语义是「只保留最新状态」——显示端要的永远是当前光照值，不是历史每一条。如果这里用 `xQueueSend` 配一个长队列，采样 200 ms 一次而显示刷新跟不上时，队列会积压过期数据，屏幕上滚动的就是几秒前的值。

**2. 一份数据两个消费者**

显示和 MQTT 都要用采样值，而一个队列只能有一个消费者。做法是开两条长度 1 的队列，`SensorTask` 每帧各写一次，`DisplayTask` 与 `EspTask` 各阻塞在自己的队列上，互不抢数据。

**3. 显示任务阻塞而非轮询**

`DisplayTask` 阻塞在 `xQueueReceive(q, &msg, portMAX_DELAY)` 上，没有数据时完全不占 CPU。只在收到新数据或页面号变化时才重绘，避免无效刷新导致的闪烁。

**4. 自写的 ST7789 驱动**

`st7789.c` 实现初始化序列、窗口设置、写像素、填充矩形与字符绘制。字模复用 `oledfont.h` 的 8×16 列优先数据，按位取出后转成行优先像素流发送，支持 1~4 倍整数缩放，用于绘制超大号百分比。

**5. MQTT 3.1.1 报文封装**

ESP8266 只作为 TCP 通道（`AT+CIPSTART` / `AT+CIPSEND`），MQTT 报文在 STM32 侧按协议规范组装：

- `CONNECT`：固定头 `0x10`，变长剩余长度，协议名 `MQTT`，协议级别 `0x04`，连接标志（clean session），keepalive，client id
- `PUBLISH`：固定头 `0x30`（QoS0），topic 长度 + topic + JSON payload
- 剩余长度采用变长编码：每字节低 7 位存数据，最高位表示后续是否还有字节，最长 4 字节
- `CONNACK` 由 `+IPD` 上报，用逐字节状态机解析——`+IPD` 后面是二进制，可能含 `\r\n`，不能按行切分

**6. 串口中断 + 环形缓冲**

USART1 与 USART2 由同一个 `HAL_UART_RxCpltCallback` 按 Instance 分流，中断只做入队，任务侧取字节。彩屏整帧刷新约 0.4 秒，期间不丢字节。

**7. AT 指令状态机**

AT 指令有三种握手：`OK`（命令完成）、`>`（可以发送数据）、`SEND OK`（数据发出）。其中 `>` 提示符后面不带换行，按行解析永远等不到，必须边收边匹配。发送流程固定为：`AT+CIPSEND=<len>` → 等 `>` → 写二进制 → 等 `SEND OK`。

## 目录结构

```
Core/
├── Inc/
│   ├── FreeRTOSConfig.h     FreeRTOS 配置（堆大小、节拍、优先级数）
│   ├── st7789.h             彩屏驱动接口
│   ├── oled.h               OLED 驱动接口
│   ├── esp8266.h            ESP8266 AT 驱动接口
│   └── mqtt.h               MQTT 报文封装接口
└── Src/
    ├── main.c               时钟、外设初始化、启动调度器
    ├── freertos.c           任务创建、队列创建、任务函数实现
    ├── app_cmd.c            命令解析（GET / PAGE / HELP）
    ├── st7789.c             彩屏驱动实现
    ├── esp8266.c            AT 指令、环形缓冲、+IPD 解析
    ├── mqtt.c               CONNECT / PUBLISH 报文组装
    └── bsp_uart.c           串口中断回调分流
```

## 串口命令

| 命令 | 作用 |
| --- | --- |
| `GET` | 返回当前光照原始值、电压、百分比 |
| `PAGE n` | 切换显示页面 |
| `HELP` | 列出可用命令 |

命令以 `\r` 或 `\n` 结尾，串口助手需勾选「发送新行」。

## MQTT 上报

| 项 | 值 |
| --- | --- |
| Broker | `broker.emqx.io:1883` |
| Topic | `xwl/stm32/light` |
| QoS | 0 |
| Payload | `{"pct":78,"raw":1701,"mv":1370}` |
| 周期 | 每秒一条，兼作 keepalive |

`EspTask` 每收到 5 次采样（约 1 秒）组装一条 PUBLISH 报文，经 `AT+CIPSEND` 发出。

## 运行现象

遮挡光敏电阻时，彩屏、OLED 与 MQTT 输出同步变化：

```
raw=3160  mv=2541  light=0%
raw=2254  mv=1813  light=53%
raw=1011  mv=813   light=100%
```

## 编译

Keil MDK 5.36 + STM32CubeMX 生成工程，FreeRTOS 使用 CMSIS-RTOS v1 封装。

仓库内只保留与应用逻辑相关的源文件，CubeMX 自动生成的 HAL 库与启动文件未包含。
