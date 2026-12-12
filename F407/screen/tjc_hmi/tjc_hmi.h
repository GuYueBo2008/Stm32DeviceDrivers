/**
 * @file    tjc_hmi.h
 * @brief   淘晶驰 USART HMI 串口屏驱动（STM32F407 + HAL）
 *
 * 默认使用 USART2（huart2），与 F407/uart 中使用 USART1 的 DMA + IDLE
 * 通用 UART 驱动相互独立。驱动使用 USART2 单字节中断接收，不占用 DMA。
 *
 * 注意：本驱动不定义 HAL_UART_RxCpltCallback 等 HAL 全局回调。应用需要在
 * 自己的 HAL_UART_RxCpltCallback() 中调用 tjc_hmi_uart_rx_cplt_callback()。
 */

#ifndef __TJC_HMI_H__
#define __TJC_HMI_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32f4xx_hal.h"
#include <stdint.h>

/* 默认 USART2；如需更换串口，可在编译器预定义宏中同时覆盖这两个宏。 */
#ifndef TJC_HMI_UART_HANDLE
#define TJC_HMI_UART_HANDLE       huart2
#endif

#ifndef TJC_HMI_UART_INSTANCE
#define TJC_HMI_UART_INSTANCE     USART2
#endif

#ifndef TJC_HMI_CMD_MAX_LEN
#define TJC_HMI_CMD_MAX_LEN       128U
#endif

#ifndef TJC_HMI_TEXT_MAX_LEN
#define TJC_HMI_TEXT_MAX_LEN      64U
#endif

#ifndef TJC_HMI_EVENT_QUEUE_SIZE
#define TJC_HMI_EVENT_QUEUE_SIZE  8U
#endif

#ifndef TJC_HMI_TX_TIMEOUT_MS
#define TJC_HMI_TX_TIMEOUT_MS     1000U
#endif

#define TJC_HMI_EVENT_QUEUE_MASK  (TJC_HMI_EVENT_QUEUE_SIZE - 1U)
#define TJC_HMI_RX_FRAME_MAX_LEN  (TJC_HMI_TEXT_MAX_LEN + 8U)

#if (TJC_HMI_EVENT_QUEUE_SIZE < 2U) || \
    ((TJC_HMI_EVENT_QUEUE_SIZE & (TJC_HMI_EVENT_QUEUE_SIZE - 1U)) != 0U)
#error "TJC_HMI_EVENT_QUEUE_SIZE must be a power of two and >= 2"
#endif

/* CubeMX 在 usart.c 中生成的默认句柄。 */
extern UART_HandleTypeDef TJC_HMI_UART_HANDLE;

typedef enum {
    TJC_HMI_EVENT_NONE = 0,
    TJC_HMI_EVENT_TOUCH,
    TJC_HMI_EVENT_NUMBER,
    TJC_HMI_EVENT_STRING,
    TJC_HMI_EVENT_PAGE,
    TJC_HMI_EVENT_COORDINATE,
    TJC_HMI_EVENT_STARTUP,
    TJC_HMI_EVENT_WAVE_READY,
    TJC_HMI_EVENT_WAVE_DONE,
    TJC_HMI_EVENT_ERROR
} tjc_hmi_event_type_t;

typedef struct {
    tjc_hmi_event_type_t type;
    uint8_t page_id;
    uint8_t component_id;
    uint8_t event;          /* 触摸事件：0=弹起，1=按下 */
    uint16_t x;
    uint16_t y;
    uint32_t number;        /* 0x71 数值返回，小端序 */
    uint8_t error_code;     /* 屏幕返回的错误码 */
    char text[TJC_HMI_TEXT_MAX_LEN + 1U];
} tjc_hmi_event_t;

typedef struct {
    UART_HandleTypeDef *huart;
    uint8_t rx_byte;
    volatile uint8_t rx_armed;

    uint8_t rx_frame[TJC_HMI_RX_FRAME_MAX_LEN];
    uint16_t rx_len;
    uint16_t rx_expected;
    uint8_t rx_ff_count;
    uint8_t rx_string_discard;

    tjc_hmi_event_t event_queue[TJC_HMI_EVENT_QUEUE_SIZE];
    volatile uint16_t event_head;
    volatile uint16_t event_tail;
    volatile uint32_t event_dropped;
    volatile uint32_t rx_error_count;

    uint8_t addt_pending;
    uint16_t addt_expected;
} tjc_hmi_t;

/**
 * @brief 初始化驱动并启动 USART2 单字节中断接收。
 * @note  必须先调用 MX_USART2_UART_Init()；默认句柄为 huart2。
 *        当前驱动只允许一个活动实例。
 */
HAL_StatusTypeDef tjc_hmi_init(tjc_hmi_t *dev);

/**
 * @brief 在应用自己的 HAL_UART_RxCpltCallback() 中调用此分发函数。
 * @note  本函数只处理本驱动绑定的 USART2，不会接管其他串口。
 */
void tjc_hmi_uart_rx_cplt_callback(UART_HandleTypeDef *huart);

/**
 * @brief 主循环中周期调用，负责检查并恢复因 UART 错误而停止的接收。
 */
HAL_StatusTypeDef tjc_hmi_process(tjc_hmi_t *dev);

/**
 * @brief 从事件队列取出一个事件。
 * @retval 1 有事件；0 暂无事件；-1 参数错误。
 */
int tjc_hmi_get_event(tjc_hmi_t *dev, tjc_hmi_event_t *event);

/** @brief 发送一条 HMI ASCII 指令，自动追加 FF FF FF。 */
HAL_StatusTypeDef tjc_hmi_send_command(tjc_hmi_t *dev, const char *command);

/** @brief printf 风格发送指令，自动追加 FF FF FF。 */
HAL_StatusTypeDef tjc_hmi_sendf(tjc_hmi_t *dev, const char *format, ...);

/**
 * @brief 设置文本控件属性，侂如 attribute="t0.txt"。
 * @note  text 暂不支持双引号、反斜杠和控制字符；普通 ASCII 文本可直接使用。
 */
HAL_StatusTypeDef tjc_hmi_set_text(tjc_hmi_t *dev,
                                   const char *attribute,
                                   const char *text);

/** @brief 设置数值属性，侂如 attribute="n0.val"。 */
HAL_StatusTypeDef tjc_hmi_set_number(tjc_hmi_t *dev,
                                     const char *attribute,
                                     int32_t value);

/** @brief 切换页面，page_name 可为页面名称或页面编号字符串。 */
HAL_StatusTypeDef tjc_hmi_set_page(tjc_hmi_t *dev, const char *page_name);

/** @brief 设置背光亮度，范围 0~100，对应 dims 指令。 */
HAL_StatusTypeDef tjc_hmi_set_brightness(tjc_hmi_t *dev, uint8_t brightness);

/** @brief 向当前页面的波形控件追加一个点（add 指令）。 */
HAL_StatusTypeDef tjc_hmi_wave_add(tjc_hmi_t *dev,
                                   uint8_t component_id,
                                   uint8_t channel,
                                   uint8_t value);

/** @brief 清除当前页面波形控件指定通道（cle 指令）。 */
HAL_StatusTypeDef tjc_hmi_wave_clear(tjc_hmi_t *dev,
                                     uint8_t component_id,
                                     uint8_t channel);

/**
 * @brief 启动波形数据透传（addt）。
 * @note  发送命令后等待 TJC_HMI_EVENT_WAVE_READY，再调用 wave_addt_write。
 *        count 为后续需要发送的原始采样字节数。
 */
HAL_StatusTypeDef tjc_hmi_wave_addt_begin(tjc_hmi_t *dev,
                                          uint8_t component_id,
                                          uint8_t channel,
                                          uint16_t count);

/**
 * @brief 发送 addt 原始采样数据并追加 FD FF FF FF 结束标记。
 * @note  values 中每个采样字节 1 字节，范围 0~255；count 必须与 begin 一致。
 */
HAL_StatusTypeDef tjc_hmi_wave_addt_write(tjc_hmi_t *dev,
                                          const uint8_t *values,
                                          uint16_t count);

#ifdef __cplusplus
}
#endif

#endif /* __TJC_HMI_H__ */
