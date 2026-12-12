# 淘晶驰 TJC 串口屏驱动配置（STM32F407ZGT6 + USART2）

适配屏幕：**TJC4827T143_011C_I_P20**（T1 系列、4.3 英寸、480×272、电容触摸）。

本驱动独立使用 **USART2 / huart2**，不调用 `F407/uart/uart.c` 的 `uart_*()` API，
也不占用该通用 UART 驱动的 USART1、DMA2 Stream5/7 或 DMA/IDLE 接收回调。

## 1. 硬件连接

| TJC 屏幕 | STM32F407ZGT6 | 说明 |
|---|---|---|
| TX | PA3 / USART2_RX | 屏幕发送到 MCU |
| RX | PA2 / USART2_TX | MCU 发送到屏幕 |
| GND | GND | 必须共地 |
| VCC | 独立 5V 电源 | 按屏幕规格供电，不建议由 MCU 板载 3.3V 引脚供电 |

屏幕串口为 3.3V TTL 电平。接线时 TX/RX 交叉连接；上电前确认屏幕供电规格和接口电平。淘晶驰串口屏默认通讯波特率通常为 9600，若在 USART HMI 工程中改成其他值，CubeMX 也必须同步修改。

## 2. CubeMX 配置

1. `Connectivity → USART2` 选择 `Asynchronous`。
2. 确认引脚：`PA2 = USART2_TX`、`PA3 = USART2_RX`（AF7）。
3. 参数建议：

   | 参数 | 设置 |
   |---|---|
   | Baud Rate | **9600（淘晶驰默认值）**；若 HMI 工程改过波特率，双方必须一致 |
   | Word Length | 8 Bits |
   | Parity | None |
   | Stop Bits | 1 |
   | Data Direction | Receive and Transmit |
   | Hardware Flow Control | None |

4. 在 `System Core → NVIC` 中使能 `USART2 global interrupt`。
5. 本驱动使用单字节 `HAL_UART_Receive_IT()` 接收，不需要为 USART2 配置 DMA。
6. 生成代码后，确认 `usart.c` 中存在 `UART_HandleTypeDef huart2` 和 `MX_USART2_UART_Init()`。

## 3. 加入驱动

将以下文件加入工程：

- `tjc_hmi.c` → 工程源文件目录并加入编译；
- `tjc_hmi.h` → 工程头文件目录；
- `tjc_hmi_example.c` → 可选示例文件。

默认配置在 `tjc_hmi.h` 中：

```c
#define TJC_HMI_UART_HANDLE   huart2
#define TJC_HMI_UART_INSTANCE USART2
```

如果需要改用其他串口，可在编译器预定义宏中同时覆盖这两个宏，并同步配置 CubeMX。

## 4. HAL 接收回调接入（重要）

驱动**不会自行定义 HAL 全局回调**，避免与工程其他驱动争抢回调符号。请在工程现有的
`HAL_UART_RxCpltCallback()` 中加入一行：

```c
#include "tjc_hmi.h"

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    tjc_hmi_uart_rx_cplt_callback(huart);

    /* 这里保留工程中其他外设的接收完成处理。 */
}
```

如果工程已经定义了 `HAL_UART_RxCpltCallback()`，只需把
`tjc_hmi_uart_rx_cplt_callback(huart);` 加进原函数，不要再定义第二个同名函数。

当前仓库的 `F407/uart/uart.c` 定义的是 `HAL_UARTEx_RxEventCallback()`、
`HAL_UART_TxCpltCallback()` 和 `HAL_UART_ErrorCallback()`，并且只处理 USART1；
本驱动使用 USART2 的 `HAL_UART_RxCpltCallback()` 分发钩子，因此无需修改原 UART 驱动。

## 5. 初始化与主循环

在 `main.c` 中：

```c
/* USER CODE BEGIN Includes */
#include "tjc_hmi.h"
void tjc_hmi_demo_init(void);
void tjc_hmi_demo_task(void);
/* USER CODE END Includes */

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    MX_GPIO_Init();
    MX_USART2_UART_Init();

    /* USER CODE BEGIN 2 */
    tjc_hmi_demo_init();
    /* USER CODE END 2 */

    while (1)
    {
        /* USER CODE BEGIN 3 */
        tjc_hmi_demo_task();
        /* USER CODE END 3 */
    }
}
```

`MX_USART2_UART_Init()` 必须先于 `tjc_hmi_init()`。主循环持续调用 `tjc_hmi_process()`（示例任务已调用），
用于在串口错误后恢复接收。

## 6. 常用 API

```c
static tjc_hmi_t hmi;
tjc_hmi_init(&hmi);

tjc_hmi_set_text(&hmi, "t0.txt", "Hello STM32");
tjc_hmi_set_number(&hmi, "n0.val", 123);
tjc_hmi_set_page(&hmi, "0");
tjc_hmi_set_brightness(&hmi, 80);

tjc_hmi_wave_add(&hmi, 1, 0, 120);  /* add 1,0,120 */
tjc_hmi_wave_clear(&hmi, 1, 0);     /* cle 1,0 */
```

`attribute` 参数传控件属性名，例如 `t0.txt`、`n0.val`；字符串命令不需要自行添加结束符。
驱动会自动在普通指令末尾追加三个原始字节 `0xFF 0xFF 0xFF`。

## 7. 接收事件

在主循环调用 `tjc_hmi_get_event()` 读取事件队列：

- `TJC_HMI_EVENT_TOUCH`：`page_id`、`component_id`、`event`（0 弹起 / 1 按下）；
- `TJC_HMI_EVENT_NUMBER`：`number`，按小端序解析 32 位数值；
- `TJC_HMI_EVENT_STRING`：`text`；
- `TJC_HMI_EVENT_PAGE`：`page_id`；
- `TJC_HMI_EVENT_COORDINATE`：`page_id`、`x`、`y`、`event`；
- `TJC_HMI_EVENT_STARTUP`：屏幕启动；
- `TJC_HMI_EVENT_ERROR`：`error_code`；
- `TJC_HMI_EVENT_WAVE_READY`：`addt` 数据透传就绪。

事件队列满时丢弃新事件，计数记录在 `hmi.event_dropped`；接收异常计数记录在
`hmi.rx_error_count`。

## 8. 波形数据透传（addt）

少量采样点可直接使用 `tjc_hmi_wave_add()`。连续数据可使用 `addt` 两阶段接口：

```c
uint8_t samples[10] = {10, 20, 30, 40, 50, 60, 70, 80, 90, 100};

tjc_hmi_wave_addt_begin(&hmi, 1, 0, sizeof(samples));
/* 收到 TJC_HMI_EVENT_WAVE_READY 后： */
tjc_hmi_wave_addt_write(&hmi, samples, sizeof(samples));
```

`addt` 的采样值以原始字节发送；发送完毕后驱动追加 `0xFD 0xFF 0xFF 0xFF`。
该接口使用阻塞发送，避免在定时器或高优先级中断中调用。

## 9. 与通用 UART 驱动的隔离

- 通用字节流驱动保持在 `F407/uart/`，默认 USART1（`huart1`）。
- 淘晶驰屏幕驱动位于 `F407/screen/tjc_hmi/`，默认 USART2（`huart2`）。
- 两者不共用 DMA、接收缓冲区、发送忙标志或 `uart_*()` API。
- 不要把 USART2 同时交给其他接收驱动使用；USART2 应专用于屏幕通信。
