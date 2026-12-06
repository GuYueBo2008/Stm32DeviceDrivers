/**
 * @file    uart.c
 * @brief   STM32F407 UART 驱动实现（HAL + DMA + IDLE 空闲中断 + 环形缓冲区）
 *
 * 接收链路:
 *   USART1 RX --(DMA2_Stream5, Circular)--> s_dma_buf[64]
 *                                            |
 *              IDLE / 半满(HT) / 满(TC) 中断 → 按 DMA 计数器增量搬入环形缓冲区
 *                                            |
 *                                     uart_read() 从环形缓冲区取数据
 *
 * 发送链路:
 *   uart_send() -> HAL_UART_Transmit_DMA() -> HAL_UART_TxCpltCallback()
 */

#include "uart.h"
#include <string.h>

/* CubeMX 在 usart.c 中定义的句柄 */
extern UART_HandleTypeDef UART_HANDLE;

#if UART_DMA_BUF_SIZE < 2 || UART_DMA_BUF_SIZE > 32768 || \
    (UART_DMA_BUF_SIZE & (UART_DMA_BUF_SIZE - 1)) != 0
#error "UART_DMA_BUF_SIZE 必须是 2 到 32768 之间的 2 的幂"
#endif

#if UART_RING_BUF_SIZE < 2 || UART_RING_BUF_SIZE > 32768 || \
    (UART_RING_BUF_SIZE & (UART_RING_BUF_SIZE - 1)) != 0
#error "UART_RING_BUF_SIZE 必须是 2 到 32768 之间的 2 的幂"
#endif

#define RING_MASK   (UART_RING_BUF_SIZE - 1)
#define DMA_MASK    (UART_DMA_BUF_SIZE - 1)

/* ======================== 私有变量 ======================== */

/* DMA 循环接收缓冲区 */
static uint8_t  s_dma_buf[UART_DMA_BUF_SIZE];

/* 环形缓冲区 */
static UART_RingBuf_t s_ring;

/* 上一次已搬走的数据在 s_dma_buf 中的位置（处理循环 DMA 绕回） */
static volatile uint16_t s_last_pos = 0;

/* 发送忙标志 */
static volatile uint8_t  s_tx_busy = 0;
static uint8_t s_tx_byte;

/* 接收链路就绪标志 */
static volatile uint8_t  s_rx_ready = 0;

/* ======================== 环形缓冲区内部操作 ======================== */

static inline uint16_t ring_free(void)
{
    return (uint16_t)((s_ring.tail - s_ring.head - 1) & RING_MASK);
}

uint16_t uart_available(void)
{
    return (uint16_t)((s_ring.head - s_ring.tail) & RING_MASK);
}

/**
 * @brief 写入环形缓冲区；空间不足时丢弃新数据（不会破坏已缓存数据）
 */
static void ring_write(const uint8_t *src, uint16_t len)
{
    uint16_t head = s_ring.head;
    uint16_t free = ring_free();
    uint16_t first = (uint16_t)(UART_RING_BUF_SIZE - head);

    if (len > free) {
        len = free;
    }
    if (len == 0) {
        return;
    }
    if (first > len) {
        first = len;
    }
    memcpy(&s_ring.buf[head], src, first);
    if (len > first) {
        memcpy(s_ring.buf, src + first, len - first);
    }
    __DMB();
    s_ring.head = (uint16_t)((head + len) & RING_MASK);
}

/* ======================== 初始化 ======================== */

static int rx_start(void)
{
    s_rx_ready = 0;
    if (UART_HANDLE.hdmarx->State != HAL_DMA_STATE_READY) {
        return -1;
    }

    s_last_pos = 0;
    if (HAL_UARTEx_ReceiveToIdle_DMA(&UART_HANDLE, s_dma_buf,
                                     UART_DMA_BUF_SIZE) != HAL_OK) {
        return -1;
    }

    s_rx_ready = 1;
    return 0;
}

int uart_init(void)
{
    uint32_t primask;
    int result;

    if (UART_HANDLE.Instance != UART_INSTANCE ||
        UART_HANDLE.hdmarx == NULL || UART_HANDLE.hdmarx->Init.Mode != DMA_CIRCULAR ||
        UART_HANDLE.hdmatx == NULL || UART_HANDLE.hdmatx->Init.Mode != DMA_NORMAL) {
        return -1;
    }

    primask = __get_PRIMASK();
    __disable_irq();
    result = s_rx_ready ? 0 : rx_start();
    __set_PRIMASK(primask);
    return result;
}

uint8_t uart_rx_ready(void)
{
    return s_rx_ready;
}

/* ======================== 读取 ======================== */

uint16_t uart_read(uint8_t *buf, uint16_t size)
{
    uint16_t available;
    uint16_t to_read;
    uint16_t tail;
    uint16_t first;

    if (buf == NULL || size == 0) {
        return 0;
    }

    available = uart_available();
    to_read = (available < size) ? available : size;

    if (to_read == 0) {
        return 0;
    }

    tail = s_ring.tail;
    first = (uint16_t)(UART_RING_BUF_SIZE - tail);
    if (first > to_read) {
        first = to_read;
    }
    __DMB();
    memcpy(buf, &s_ring.buf[tail], first);
    if (to_read > first) {
        memcpy(buf + first, s_ring.buf, to_read - first);
    }
    __DMB();
    s_ring.tail = (uint16_t)((tail + to_read) & RING_MASK);
    return to_read;
}

void uart_flush_rx(void)
{
    s_ring.tail = s_ring.head;
}

/* ======================== 发送 ======================== */

static int tx_start(const uint8_t *data, uint16_t len, uint8_t copy_byte)
{
    uint32_t primask;
    int result = -2;

    if (UART_HANDLE.hdmatx == NULL || UART_HANDLE.hdmatx->Init.Mode != DMA_NORMAL) {
        return -4;
    }

    /* 同步主循环与 IRQ，直到 HAL 完成 DMA 启动。 */
    primask = __get_PRIMASK();
    __disable_irq();
    if (!s_tx_busy) {
        HAL_StatusTypeDef status;

        if (copy_byte) {
            s_tx_byte = *data;
            data = &s_tx_byte;
        }
        __DMB();
        status = HAL_UART_Transmit_DMA(&UART_HANDLE, (uint8_t *)data, len);
        s_tx_busy = (status == HAL_OK);
        result = (status == HAL_OK) ? 0 : (status == HAL_BUSY ? -2 : -4);
    }
    __set_PRIMASK(primask);
    return result;
}

int uart_send(const uint8_t *data, uint16_t len)
{
    if (data == NULL || len == 0) {
        return -1;
    }
    return tx_start(data, len, 0);
}

uint8_t uart_tx_busy(void)
{
    return s_tx_busy;
}

int uart_puts(const char *s)
{
    size_t len;

    if (s == NULL) {
        return -1;
    }

    len = strlen(s);
    if (len == 0) {
        return 0;
    }
    if (len > 0xFFFFU) {
        return -1;
    }

    return uart_send((const uint8_t *)s, (uint16_t)len);
}

int uart_putc(char c)
{
    return tx_start((const uint8_t *)&c, 1, 1);
}

/* ======================== HAL 回调 ======================== */

/**
 * @brief IDLE / 半满(HT) / 满(TC) 事件统一入口
 *
 * @note  读取 DMA 当前写入位置，按上次位置计算增量并忽略重复通知。
 *        USART 与 RX DMA IRQ 必须使用相同的抢占优先级，且须保留 HT/TC。
 */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    uint16_t cur;

    (void)Size;

    if (huart != &UART_HANDLE || !s_rx_ready) {
        return;
    }

    /* 已写入位置 = 缓冲区长度 - DMA 剩余计数，掩码处理绕回 */
    cur = (uint16_t)((UART_DMA_BUF_SIZE -
                      __HAL_DMA_GET_COUNTER(huart->hdmarx)) & DMA_MASK);

    if (cur == s_last_pos) {
        return;
    }

    if (cur > s_last_pos) {
        ring_write(&s_dma_buf[s_last_pos], (uint16_t)(cur - s_last_pos));
    } else {
        /* 循环 DMA 绕回：先搬尾部，再搬头部 */
        ring_write(&s_dma_buf[s_last_pos],
                   (uint16_t)(UART_DMA_BUF_SIZE - s_last_pos));
        ring_write(&s_dma_buf[0], cur);
    }

    s_last_pos = cur;
}

/**
 * @brief DMA 发送完成，释放发送缓冲区
 */
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart == &UART_HANDLE) {
        s_tx_busy = 0;
    }
}

void HAL_UART_AbortTransmitCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart == &UART_HANDLE) {
        s_tx_busy = 0;
    }
}

void HAL_UART_AbortReceiveCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart == &UART_HANDLE) {
        (void)rx_start();
    }
}

/**
 * @brief 错误处理：溢出/噪声等异常后重启接收，避免接收永久停摆
 */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart != &UART_HANDLE) {
        return;
    }

    /* HAL 的 DMA 错误路径可能已结束 UART 状态，但 DMA 仍在运行。 */
    if (s_tx_busy && huart->gState == HAL_UART_STATE_READY &&
        huart->hdmatx->State != HAL_DMA_STATE_ABORT) {
        (void)HAL_UART_AbortTransmit_IT(huart);
    }

    if (huart->RxState == HAL_UART_STATE_READY && huart->hdmarx != NULL &&
        huart->hdmarx->State != HAL_DMA_STATE_ABORT) {
        s_rx_ready = 0;
        (void)HAL_UART_AbortReceive_IT(huart);
    }
}
