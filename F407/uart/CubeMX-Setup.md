# STM32F407 USART1 CubeMX 配置步骤（HAL + DMA + IDLE + 环形缓冲）

适配 `F407/uart/` 目录下的 uart.c / uart.h 驱动。

- CubeMX 版本：6.x
- HAL 版本要求：STM32F4xx HAL **v1.24.0 及以上**（`HAL_UARTEx_ReceiveToIdle_DMA` 依赖）
- 硬件连接：`PA9 = USART1_TX`、`PA10 = USART1_RX`、必须共地
- 串口参数：115200 / 8N1 / 无流控

---

## 步骤 1：新建工程，选择芯片

1. `File → New Project`
2. `MCU/MPU Selector` 搜索 `STM32F407`，选你板子上的具体型号（如 `STM32F407ZGTx`）
3. 点 `Start Project`

---

## 步骤 2：配置时钟（RCC + Clock Configuration）

**RCC**

1. 左侧 `System Core → RCC`
2. `High Speed Clock (HSE)` 选 **Crystal/Ceramic Resonator**

**Clock Configuration**

1. `Input frequency` 填板载晶振频率（常见 **8 MHz**）
2. `PLL Source Mux` 选 **HSE**
3. `PLLM` = 8、`PLLN` = 336、`PLLP` = 2、`PLLQ` = 7
4. `System Clock Mux` 选 **PLLCLK**
5. `HCLK (MHz)` 填 **168** 后回车，让工具自动算分频
6. 确认 `APB1 = 42MHz`、`APB2 = 84MHz`

> 时钟不对会导致波特率偏差、串口乱码。若板子是 25MHz 晶振，把 PLLM 改成 25、PLLN 改成 336 左右让 VCO 落回 336MHz。

---

## 步骤 3：配置 USART1

1. 左侧 `Connectivity → USART1`
2. `Mode` 选 **Asynchronous**
3. `Hardware Flow Control` 保持 **Disable**
4. 下方 `Parameter Settings` 按表填写：

| 参数 | 值 |
|------|-----|
| Baud Rate | **115200** Bits/s |
| Word Length | **8 Bits (including Parity)** |
| Parity | **None** |
| Stop Bits | **1** |
| Data Direction | Receive and Transmit |
| Over Sampling | **16 Samples** |
| Advanced Features → Auto Baudrate | Disable |
| Advanced Features → TX/RX Pin Swap | Disable |

5. 回到 `Pinout view`，确认 **PA9 = USART1_TX**、**PA10 = USART1_RX** 已自动标绿

---

## 步骤 4：配置 DMA（关键）

仍然在 `USART1` 配置页，切到 **DMA Settings** 标签，点 `Add` 加两条：

### 4.1 接收通道

| 参数 | 值 |
|------|-----|
| DMA Request | **USART1_RX** |
| Stream | **DMA2 Stream 5** |
| Channel | **Channel 4** |
| Direction | **Peripheral To Memory** |
| Priority | **High** |
| Mode | **Circular** ← 必须循环 |
| Increment Address | Peripheral **不勾**、Memory **勾选** |
| Data Width | Peripheral **Byte**、Memory **Byte** |
| Use Fifo | 不勾 |

### 4.2 发送通道

| 参数 | 值 |
|------|-----|
| DMA Request | **USART1_TX** |
| Stream | **DMA2 Stream 7** |
| Channel | **Channel 4** |
| Direction | **Memory To Peripheral** |
| Priority | **Medium** |
| Mode | **Normal** |
| Increment Address | Peripheral **不勾**、Memory **勾选** |
| Data Width | Peripheral **Byte**、Memory **Byte** |

> F407 上 USART1 固定映射为 `RX = DMA2_Stream5_CH4`、`TX = DMA2_Stream7_CH4`，若被改成别的 Stream，驱动收不到数据。

---

## 步骤 5：配置 NVIC 中断

1. 左侧 `System Core → NVIC`
2. `NVIC` 标签页顶部 `Priority Group` 选 **2 bits for pre-emption priority / 2 bits for subpriority**
3. 按下表勾选并使能优先级：

| 中断 | Enable | Preemption Priority | Sub Priority |
|------|--------|--------------------|--------------|
| USART1 global interrupt | ☑ | 2 | 0 |
| DMA2 stream5 global interrupt | ☑ | 2 | 1 |
| DMA2 stream7 global interrupt | ☑ | 2 | 2 |

4. 切到 `Code generation` 标签，确认这三个中断都保持：

   - ☑ **Generate IRQ handler**
   - ☑ **Call HAL handler**

   > 保留 HAL IRQ handler 和 RX DMA 的 HT/TC 中断。USART1 与两路 DMA 使用相同的抢占优先级，避免回调在收发状态更新期间互相抢占。TX DMA 为 Normal 模式，DMA 完成后还需要 USART1 中断确认最后一字节已发完。

---

## 步骤 6：工程与代码生成设置

1. 左侧 `Project Manager → Project`
   - `Toolchain/IDE`：按实际选 `MDK-ARM` / `STM32CubeIDE` / `Makefile`
2. `Project Manager → Code Generator`
   - ☑ `Generate peripheral initialization as a pair of .c/.h files per peripheral`
   - ☑ `Keep User Code when re-generating`
   - ☑ `Delete previously generated files when not re-generated`
3. `Project Manager → Advanced Settings`
   - 确认 `USART1` 的 `Driver` 列是 **HAL**（不要选 LL）
4. 点右上角 `GENERATE CODE`

生成后的目录结构（关键文件）：

```
Core/Inc/main.h          Core/Src/main.c
Core/Inc/usart.h         Core/Src/usart.c        ← 定义 huart1
Core/Inc/dma.h           Core/Src/dma.c          ← MX_DMA_Init()
Core/Src/stm32f4xx_hal_msp.c                     ← huart1.hdmarx / hdmatx 绑定
Core/Src/stm32f4xx_it.c                          ← USART1_IRQHandler / DMA2_StreamX_IRQHandler
```

---

## 步骤 7：把驱动加入工程

1. 复制 `F407/uart/uart.c` → `Core/Src/`
2. 复制 `F407/uart/uart.h` → `Core/Inc/`
3. 若工程用 Keil/IAR，记得把 `uart.c` 手动 `Add Existing Files` 到工程分组里
4. 确认 `usart.c` 中的句柄名是 **`huart1`**（默认的 `UART_HANDLE`）
   - 若用 USART2/3，需同步改 `UART_HANDLE`、`UART_INSTANCE` 和 CubeMX 外设配置。

---

## 步骤 8：修改 main.c

CubeMX 生成代码里只需在 `USER CODE` 区段插入，**不要动生成代码本身**。

```c
/* USER CODE BEGIN Includes */
#include "uart.h"
/* USER CODE END Includes */
```

```c
int main(void)
{
  HAL_Init();
  SystemClock_Config();

  MX_GPIO_Init();
  MX_DMA_Init();              /* CubeMX 会自动排在 USART 之前 */
  MX_USART1_UART_Init();

  /* USER CODE BEGIN 2 */
  static uint8_t rx[128];

  if (uart_init() != 0 || uart_puts("UART Ready\r\n") != 0) {
    Error_Handler();
  }
  /* USER CODE END 2 */

  while (1)
  {
    /* USER CODE BEGIN 3 */
    if (!uart_tx_busy()) {
      uint16_t n = uart_read(rx, sizeof(rx));
      if (n > 0 && uart_send(rx, n) != 0) {
        Error_Handler();
      }
    }

    /* 此处可继续处理其他任务。 */
    /* USER CODE END 3 */
  }
}
```

> 在 `MX_USART1_UART_Init()` 之后调用 `uart_init()`，驱动会检查 `huart1` 的 RX 和 TX DMA 配置并启动循环接收。

---

`uart_send(data, len)`、`uart_puts(s)` 和 `uart_putc(c)` 都启动 TX DMA 后立即返回。驱动一次接受一笔发送。返回 `0` 表示已启动，`-2` 表示发送忙，可在后续主循环中重试，`-4` 表示启动失败。`uart_send()` 和 `uart_puts()` 使用原缓冲区，`uart_tx_busy()` 返回 `0` 后才能修改或复用。DMA 缓冲区应放在 DMA 可访问的内存中，例如 SRAM1 或 SRAM2。`uart_putc()` 在驱动内保存待发送字节。

`uart_read()` 只取 RX 环形缓冲区中已有的字节，暂无数据时返回 `0`。有其他任务时，每轮主循环都可以继续处理。持续输入超过应用读取速度时，RX 环形缓冲区满后会丢弃新字节。业务帧按帧头、长度和校验等协议字段组装。

旧代码中的 `uart_send(data, len, UART_MODE_DMA)` 改用 `uart_send(data, len)`。原来通过 `uart_read_timeout()` 等待数据的状态机，可以每轮调用 `uart_read()` 并按业务需要自行维护截止时间。

## 步骤 9：验证

| 检查项 | 方法 | 期望 |
|--------|------|------|
| 接收链路就绪 | 调 `uart_rx_ready()` | 返回 1 |
| 能收数据 | 串口助手发任意字符 | `uart_available()` 递增 |
| 能回显 | 串口助手 115200 8N1 发送 | 原样返回 |
| 中断是否进 | 在 `HAL_UARTEx_RxEventCallback` 打断点 | 发数据时命中 |
| 发送是否完成 | `uart_tx_busy()` | DMA 发完变 0 |

串口助手设置：**115200 / 8 / None / 1 / 无流控**，接收建议开 **HEX 显示**排查乱码。

---

## 常见问题排查

| 现象 | 原因 | 处理 |
|------|------|------|
| `uart_init()` 返回 -1 | RX/TX DMA 未正确绑定、模式错误，或 DMA 初始化顺序错误 | 检查 DMA Settings，确认 RX 为 Circular、TX 为 Normal，且 DMA 初始化在 USART 之前 |
| 完全收不到数据 | USART1 全局中断没开，或 `Call HAL handler` 没勾 | 步骤 5 重新确认 |
| 只收到第一帧 | RX DMA 模式配成了 Normal | 改成 **Circular** |
| 收到的数据有重复片段或缺失 | RX DMA 回绕处理错误、DMA 事件处理延迟过长或应用读取过慢 | 保留 HT/TC，确认两路 RX IRQ 抢占优先级相同，检查缓冲区和应用读取频率 |
| 收到数据但内容错位 | DMA 的 Memory Increment 没勾 / Data Width 不是 Byte | 重配 DMA |
| `uart_tx_busy()` 持续为 1 | TX DMA 或 USART1 的完成中断未处理 | 检查 DMA2 Stream7、USART1 全局中断和对应 HAL IRQ handler |
| 全是乱码 | 时钟树配错（HSE 频率填错）或波特率不一致 | 重算 PLL，确认串口助手同参数 |
| `HAL_UARTEx_ReceiveToIdle_DMA` 未定义 | HAL 版本过低（< 1.24.0） | 升级 STM32F4 HAL 包，或在 CubeMX 里更新固件包版本 |
| 编译报 `huart1` 未定义 | 没包含 `usart.h` | 确认 CubeMX 生成并编译了 `usart.c`，检查 `UART_HANDLE` 是否匹配 |

---

## 参数速查表（一次性对照）

```
USART1      Asynchronous / 115200 / 8N1 / 无流控 / 16 倍采样
TX 引脚     PA9      RX 引脚 PA10
DMA RX      DMA2 Stream5 Channel4 Circular  Byte→Byte  Memory++
DMA TX      DMA2 Stream7 Channel4 Normal    Byte→Byte  Memory++
NVIC 分组   2 位抢占 / 2 位子优先级
NVIC 优先级 USART1=2:0   RX=2:1   TX=2:2
缓冲区      DMA 搬运用 64 字节, 环形缓冲区 256 字节（都需 2 的幂）
```
