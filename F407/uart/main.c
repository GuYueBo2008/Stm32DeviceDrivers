/**
 * @file    main.c
 * @brief   UART 驱动使用示例（CubeMX + HAL 工程）—— echo 回显
 *
 * 接线:
 *    PA9  (USART1_TX) -> USB-TTL 的 RX
 *    PA10 (USART1_RX) <- USB-TTL 的 TX
 *    GND              -> GND（必须共地）
 *
 * @note 本文件是完整示例。若放进 CubeMX 生成的工程，只需在 USER CODE 区段
 *       补上 include 与 uart_init()/收发调用，其余生成代码保持不变。
 */

#include "main.h"
#include "uart.h"

/* CubeMX 生成的初始化函数声明（生成代码中通常在 main.h / usart.h 里） */
extern void SystemClock_Config(void);
extern void MX_GPIO_Init(void);
extern void MX_DMA_Init(void);
extern void MX_USART1_UART_Init(void);

int main(void)
{
    static uint8_t rx_buf[128];

    HAL_Init();
    SystemClock_Config();

    MX_GPIO_Init();
    MX_DMA_Init();              /* 注意：DMA 必须先于 USART 初始化 */
    MX_USART1_UART_Init();

    /* 启动 DMA + IDLE 空闲中断接收 */
    if (uart_init() != 0 ||
        uart_puts("\r\n===== UART DMA Driver Ready =====\r\n"
                  "Baud: 115200, 8N1. Type anything, I'll echo it.\r\n") != 0) {
        Error_Handler();
    }

    while (1) {
        /* 发送期间保留回显缓冲区，接收 DMA 继续写入 RX 环形缓冲区。 */
        if (!uart_tx_busy()) {
            uint16_t n = uart_read(rx_buf, sizeof(rx_buf));

            if (n > 0 && uart_send(rx_buf, n) != 0) {
                Error_Handler();
            }
        }

        /* 此处可继续处理按键、显示和其他任务。 */
    }
}

/**
 * @brief 若工程里没有 CubeMX 生成的错误处理，可保留此实现
 */
void Error_Handler(void)
{
    __disable_irq();
    while (1) {
    }
}
