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
    uint8_t rx_buf[128];
    uint16_t n;

    HAL_Init();
    SystemClock_Config();

    MX_GPIO_Init();
    MX_DMA_Init();              /* 注意：DMA 必须先于 USART 初始化 */
    MX_USART1_UART_Init();

    /* 启动 DMA + IDLE 空闲中断接收 */
    if (uart_init() != 0) {
        /* 启动失败：通常是 CubeMX 里没开 DMA / USART1 全局中断 */
        while (1) {
        }
    }

    /* 阻塞发送：返回即表示已发完，适合启动日志 */
    uart_puts("\r\n===== UART HAL Driver Ready =====\r\n");
    uart_puts("Baud: 115200, 8N1. Type anything, I'll echo it.\r\n");
    while (1) {
        /* 上次发送结束后，才能复用 DMA 正在使用的缓冲区。 */
        if (!uart_tx_busy()) {
            n = uart_read(rx_buf, sizeof(rx_buf));
            if (n > 0 && uart_send(rx_buf, n, UART_MODE_DMA) != 0) {
                Error_Handler();
            }
        }

        /* 此示例只有回显任务，空闲时等待 RX/TX 中断。 */
        __disable_irq();
        if (uart_tx_busy() || uart_available() == 0) {
            __DSB();
            __WFI();
        }
        __enable_irq();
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
