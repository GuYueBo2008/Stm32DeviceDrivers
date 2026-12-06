/**
 * @file    uart.h
 * @brief   STM32F407 UART 驱动（HAL + DMA + IDLE 空闲中断 + 环形缓冲区）
 *
 * @note    适用于 CubeMX 生成的 HAL 工程。
 *          依赖 STM32F4xx HAL v1.24.0 及以上（HAL_UARTEx_ReceiveToIdle_DMA）。
 *
 *  ==================== CubeMX 配置要点 ====================
 *  USART1  Mode = Asynchronous, 115200 8N1, 无校验/无流控
 *          引脚 PA9 = TX, PA10 = RX
 *          NVIC 中必须使能 USART1 global interrupt（IDLE 依赖）
 *
 *  DMA Settings:
 *    USART1_RX -> DMA2 Stream5 / Channel4 / Circular / Byte->Byte / Memory 自增
 *    USART1_TX -> DMA2 Stream7 / Channel4 / Normal   / Byte->Byte / Memory 自增
 *    NVIC 中使能 DMA2 Stream5、DMA2 Stream7 global interrupt
 *    USART1 与两路 DMA 使用相同抢占优先级，保留 RX DMA 的 HT/TC 中断。
 *
 *  ==================== 使用顺序 ====================
 *      HAL_Init();
 *      SystemClock_Config();
 *      MX_GPIO_Init();
 *      MX_DMA_Init();              // 必须先于 USART
 *      MX_USART1_UART_Init();
 *      uart_init();                // 启动 DMA + IDLE 接收
 *      ...
 *      uart_send(...); uart_read(...);
 */

#ifndef __UART_H
#define __UART_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* ======================== 可修改的配置 ======================== */

/* 使用的串口句柄与实例（换 USART2 时同步改这两个宏 + CubeMX 配置） */
#ifndef UART_HANDLE
#define UART_HANDLE             huart1
#endif

#ifndef UART_INSTANCE
#define UART_INSTANCE           USART1
#endif

/* DMA 搬运缓冲区长度，必须为 2 的幂（内部用位与取模处理绕回） */
#ifndef UART_DMA_BUF_SIZE
#define UART_DMA_BUF_SIZE       64
#endif

/* 环形缓冲区大小，必须为 2 的幂 */
#ifndef UART_RING_BUF_SIZE
#define UART_RING_BUF_SIZE      256
#endif

/* ======================== 数据结构 ======================== */

/**
 * @brief 环形缓冲区（单生产者=中断，单消费者=主循环，无锁）
 */
typedef struct {
    uint8_t  buf[UART_RING_BUF_SIZE];
    volatile uint16_t head;   /* 写指针（中断侧） */
    volatile uint16_t tail;   /* 读指针（主循环侧） */
} UART_RingBuf_t;

/* ======================== 对外 API ======================== */

/**
 * @brief 启动 DMA + IDLE 空闲中断接收
 * @note  必须在 MX_DMA_Init() / MX_USART1_UART_Init() 之后调用
 * @retval 0 成功, -1 DMA 配置无效或接收启动失败
 */
int uart_init(void);

/**
 * @brief 启动 DMA 发送，立即返回
 * @param data DMA 可访问的数据缓冲区（STM32F407 的 CCM RAM 不可用）
 * @param len  长度（字节）
 * @note 驱动直接使用缓冲区。发送成功启动后，保持数据有效且不修改，
 *       直到 uart_tx_busy() 返回 0。每次只接受一笔发送。
 * @retval 0 已启动, -1 参数错误, -2 发送忙（可稍后重试）, -4 启动失败
 */
int uart_send(const uint8_t *data, uint16_t len);

/**
 * @brief 启动 DMA 发送字符串（不含结尾 '\0'，空字符串直接返回 0）
 * @param s 以 '\0' 结尾的字符串
 * @note 缓冲区要求及返回值同 uart_send()。
 */
int uart_puts(const char *s);

/**
 * @brief 将单个字符复制到驱动缓冲区并启动 DMA，立即返回
 * @retval 0 已启动, -2 发送忙, -4 启动失败
 */
int uart_putc(char c);

/**
 * @brief 非阻塞读取环形缓冲区
 * @retval 实际读取字节数（0 表示暂无数据）
 */
uint16_t uart_read(uint8_t *buf, uint16_t size);

/** @brief 环形缓冲区当前可读字节数 */
uint16_t uart_available(void);

/** @brief 清空环形缓冲区 */
void uart_flush_rx(void);

/** @brief DMA 是否仍占用发送缓冲区（完成或中止后返回 0） */
uint8_t uart_tx_busy(void);

/** @brief 接收链路是否已就绪 */
uint8_t uart_rx_ready(void);

#ifdef __cplusplus
}
#endif

#endif /* __UART_H */
