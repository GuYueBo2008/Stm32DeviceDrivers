/**
 * @file    tjc_hmi.c
 * @brief   淘晶驰 USART HMI 串口屏驱动实现（STM32F407 + HAL）
 */

#include "tjc_hmi.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define TJC_HMI_END_BYTE       0xFFU
#define TJC_HMI_END_LEN        3U
#define TJC_HMI_ADDT_END_LEN   4U

static tjc_hmi_t *s_active_dev = NULL;

static void parser_reset(tjc_hmi_t *dev)
{
    dev->rx_len = 0U;
    dev->rx_expected = 0U;
    dev->rx_ff_count = 0U;
    dev->rx_string_discard = 0U;
}

static uint8_t is_error_packet(uint8_t code)
{
    switch (code) {
    case 0x00U: case 0x01U: case 0x02U: case 0x03U: case 0x04U:
    case 0x05U: case 0x11U: case 0x12U: case 0x1AU: case 0x1BU:
    case 0x1CU: case 0x1DU: case 0x1EU: case 0x1FU: case 0x20U:
    case 0x23U: case 0x24U: case 0x86U: case 0x87U: case 0x89U:
        return 1U;
    default:
        return 0U;
    }
}

static uint16_t fixed_packet_length(uint8_t type)
{
    switch (type) {
    case 0x65U: return 7U; /* 触摸事件 */
    case 0x66U: return 5U; /* 当前页面 */
    case 0x67U: return 9U; /* 触摸坐标 */
    case 0x71U: return 8U; /* 32-bit 数值 */
    case 0x88U: return 4U; /* 上电启动 */
    case 0xFEU: return 4U; /* addt 数据就绪 */
    case 0xFDU: return 4U; /* addt 数据结束 */
    default:
        return is_error_packet(type) ? 4U : 0U;
    }
}

static void queue_event(tjc_hmi_t *dev, const tjc_hmi_event_t *event)
{
    uint16_t head = dev->event_head;
    uint16_t tail = dev->event_tail;

    if ((uint16_t)(head - tail) >= TJC_HMI_EVENT_QUEUE_SIZE) {
        dev->event_dropped++;
        return;
    }

    dev->event_queue[head & TJC_HMI_EVENT_QUEUE_MASK] = *event;
    __DMB();
    dev->event_head = (uint16_t)(head + 1U);
}

static uint8_t has_valid_terminator(const uint8_t *frame, uint16_t len)
{
    return (uint8_t)(len >= 3U &&
                     frame[len - 3U] == 0xFFU &&
                     frame[len - 2U] == 0xFFU &&
                     frame[len - 1U] == 0xFFU);
}

static void parse_fixed_packet(tjc_hmi_t *dev)
{
    tjc_hmi_event_t event;
    const uint8_t *f = dev->rx_frame;

    if (!has_valid_terminator(f, dev->rx_len)) {
        dev->rx_error_count++;
        return;
    }

    memset(&event, 0, sizeof(event));

    switch (f[0]) {
    case 0x65U:
        event.type = TJC_HMI_EVENT_TOUCH;
        event.page_id = f[1];
        event.component_id = f[2];
        event.event = f[3];
        break;

    case 0x66U:
        event.type = TJC_HMI_EVENT_PAGE;
        event.page_id = f[1];
        break;

    case 0x67U:
        event.type = TJC_HMI_EVENT_COORDINATE;
        event.page_id = f[1];
        event.x = (uint16_t)(((uint16_t)f[2] << 8) | f[3]);
        event.y = (uint16_t)(((uint16_t)f[4] << 8) | f[5]);
        event.event = f[6];
        break;

    case 0x71U:
        event.type = TJC_HMI_EVENT_NUMBER;
        event.number = ((uint32_t)f[4] << 24) |
                       ((uint32_t)f[3] << 16) |
                       ((uint32_t)f[2] << 8)  |
                       (uint32_t)f[1];
        break;

    case 0x88U:
        event.type = TJC_HMI_EVENT_STARTUP;
        break;

    case 0xFEU:
        event.type = TJC_HMI_EVENT_WAVE_READY;
        break;

    case 0xFDU:
        event.type = TJC_HMI_EVENT_WAVE_DONE;
        break;

    default:
        if (is_error_packet(f[0])) {
            event.type = TJC_HMI_EVENT_ERROR;
            event.error_code = f[0];
        } else {
            return;
        }
        break;
    }

    queue_event(dev, &event);
}

static void parse_string_packet(tjc_hmi_t *dev)
{
    tjc_hmi_event_t event;
    uint16_t text_len;

    if (!has_valid_terminator(dev->rx_frame, dev->rx_len)) {
        dev->rx_error_count++;
        return;
    }

    text_len = (uint16_t)(dev->rx_len - 4U); /* 去掉 0x70 与 FF FF FF */
    if (text_len > TJC_HMI_TEXT_MAX_LEN) {
        dev->rx_error_count++;
        return;
    }

    memset(&event, 0, sizeof(event));
    event.type = TJC_HMI_EVENT_STRING;
    if (text_len > 0U) {
        memcpy(event.text, &dev->rx_frame[1], text_len);
    }
    event.text[text_len] = '\0';
    queue_event(dev, &event);
}

static void parser_feed(tjc_hmi_t *dev, uint8_t byte)
{
    uint16_t expected;

    if (dev->rx_string_discard != 0U) {
        if (byte == 0xFFU) {
            if (dev->rx_ff_count < 3U) {
                dev->rx_ff_count++;
            }
        } else {
            dev->rx_ff_count = 0U;
        }
        if (dev->rx_ff_count >= 3U) {
            parser_reset(dev);
        }
        return;
    }

    if (dev->rx_len == 0U) {
        expected = fixed_packet_length(byte);
        if (byte != 0x70U && expected == 0U) {
            return; /* 忽略未知字节 */
        }
        dev->rx_frame[0] = byte;
        dev->rx_len = 1U;
        dev->rx_expected = expected;
        dev->rx_ff_count = 0U;
        return;
    }

    if (dev->rx_len >= TJC_HMI_RX_FRAME_MAX_LEN) {
        dev->rx_string_discard = 1U;
        dev->rx_len = 0U;
        dev->rx_expected = 0U;
        dev->rx_ff_count = (byte == 0xFFU) ? 1U : 0U;
        return;
    }

    dev->rx_frame[dev->rx_len++] = byte;

    if (dev->rx_frame[0] == 0x70U) {
        if (byte == 0xFFU) {
            if (dev->rx_ff_count < 3U) {
                dev->rx_ff_count++;
            }
        } else {
            dev->rx_ff_count = 0U;
        }

        if (dev->rx_ff_count >= 3U) {
            parse_string_packet(dev);
            parser_reset(dev);
        } else if (dev->rx_len >= TJC_HMI_RX_FRAME_MAX_LEN) {
            dev->rx_string_discard = 1U;
            dev->rx_len = 0U;
            dev->rx_expected = 0U;
            dev->rx_ff_count = 0U;
        }
        return;
    }

    if (dev->rx_len >= dev->rx_expected) {
        parse_fixed_packet(dev);
        parser_reset(dev);
    }
}

static HAL_StatusTypeDef start_rx(tjc_hmi_t *dev)
{
    HAL_StatusTypeDef status;

    if (dev->rx_armed != 0U) {
        return HAL_OK;
    }

    status = HAL_UART_Receive_IT(dev->huart, &dev->rx_byte, 1U);
    if (status == HAL_OK) {
        dev->rx_armed = 1U;
    } else {
        dev->rx_error_count++;
    }
    return status;
}

HAL_StatusTypeDef tjc_hmi_init(tjc_hmi_t *dev)
{
    if (dev == NULL) {
        return HAL_ERROR;
    }

    if (s_active_dev != NULL && s_active_dev != dev) {
        return HAL_BUSY;
    }

    memset(dev, 0, sizeof(*dev));
    dev->huart = &TJC_HMI_UART_HANDLE;

    if (dev->huart->Instance != TJC_HMI_UART_INSTANCE) {
        dev->huart = NULL;
        return HAL_ERROR;
    }

    s_active_dev = dev;
    return start_rx(dev);
}

void tjc_hmi_uart_rx_cplt_callback(UART_HandleTypeDef *huart)
{
    tjc_hmi_t *dev = s_active_dev;

    if (dev == NULL || huart != dev->huart) {
        return;
    }

    dev->rx_armed = 0U;
    parser_feed(dev, dev->rx_byte);
    (void)start_rx(dev);
}

HAL_StatusTypeDef tjc_hmi_process(tjc_hmi_t *dev)
{
    if (dev == NULL || dev != s_active_dev || dev->huart == NULL) {
        return HAL_ERROR;
    }

    /* UART 错误会使 HAL 将 RxState 复位；在主循环中安全地重新挂接接收。 */
    if (dev->huart->RxState != HAL_UART_STATE_BUSY_RX) {
        dev->rx_armed = 0U;
        return start_rx(dev);
    }

    return HAL_OK;
}

int tjc_hmi_get_event(tjc_hmi_t *dev, tjc_hmi_event_t *event)
{
    uint16_t tail;

    if (dev == NULL || event == NULL) {
        return -1;
    }

    tail = dev->event_tail;
    if (tail == dev->event_head) {
        return 0;
    }

    __DMB();
    *event = dev->event_queue[tail & TJC_HMI_EVENT_QUEUE_MASK];
    __DMB();
    dev->event_tail = (uint16_t)(tail + 1U);
    return 1;
}

HAL_StatusTypeDef tjc_hmi_send_command(tjc_hmi_t *dev, const char *command)
{
    uint8_t tx_buf[TJC_HMI_CMD_MAX_LEN + TJC_HMI_END_LEN];
    size_t len;

    if (dev == NULL || dev->huart == NULL || command == NULL) {
        return HAL_ERROR;
    }

    len = strlen(command);
    if (len == 0U || len > TJC_HMI_CMD_MAX_LEN) {
        return HAL_ERROR;
    }

    memcpy(tx_buf, command, len);
    tx_buf[len] = TJC_HMI_END_BYTE;
    tx_buf[len + 1U] = TJC_HMI_END_BYTE;
    tx_buf[len + 2U] = TJC_HMI_END_BYTE;

    return HAL_UART_Transmit(dev->huart, tx_buf, (uint16_t)(len + 3U),
                             TJC_HMI_TX_TIMEOUT_MS);
}

HAL_StatusTypeDef tjc_hmi_sendf(tjc_hmi_t *dev, const char *format, ...)
{
    char command[TJC_HMI_CMD_MAX_LEN + 1U];
    int len;
    va_list args;

    if (format == NULL) {
        return HAL_ERROR;
    }

    va_start(args, format);
    len = vsnprintf(command, sizeof(command), format, args);
    va_end(args);

    if (len < 0 || (size_t)len >= sizeof(command)) {
        return HAL_ERROR;
    }

    return tjc_hmi_send_command(dev, command);
}

HAL_StatusTypeDef tjc_hmi_set_text(tjc_hmi_t *dev,
                                   const char *attribute,
                                   const char *text)
{
    const char *p;

    if (attribute == NULL || text == NULL) {
        return HAL_ERROR;
    }

    for (p = text; *p != '\0'; ++p) {
        if (*p == '"' || *p == '\\' || *p == '\r' || *p == '\n') {
            return HAL_ERROR;
        }
    }

    return tjc_hmi_sendf(dev, "%s=\"%s\"", attribute, text);
}

HAL_StatusTypeDef tjc_hmi_set_number(tjc_hmi_t *dev,
                                     const char *attribute,
                                     int32_t value)
{
    if (attribute == NULL) {
        return HAL_ERROR;
    }
    return tjc_hmi_sendf(dev, "%s=%ld", attribute, (long)value);
}

HAL_StatusTypeDef tjc_hmi_set_page(tjc_hmi_t *dev, const char *page_name)
{
    if (page_name == NULL || page_name[0] == '\0') {
        return HAL_ERROR;
    }
    return tjc_hmi_sendf(dev, "page %s", page_name);
}

HAL_StatusTypeDef tjc_hmi_set_brightness(tjc_hmi_t *dev, uint8_t brightness)
{
    if (brightness > 100U) {
        return HAL_ERROR;
    }
    return tjc_hmi_sendf(dev, "dims=%u", (unsigned int)brightness);
}

HAL_StatusTypeDef tjc_hmi_wave_add(tjc_hmi_t *dev,
                                   uint8_t component_id,
                                   uint8_t channel,
                                   uint8_t value)
{
    return tjc_hmi_sendf(dev, "add %u,%u,%u",
                         (unsigned int)component_id,
                         (unsigned int)channel,
                         (unsigned int)value);
}

HAL_StatusTypeDef tjc_hmi_wave_clear(tjc_hmi_t *dev,
                                     uint8_t component_id,
                                     uint8_t channel)
{
    return tjc_hmi_sendf(dev, "cle %u,%u",
                         (unsigned int)component_id,
                         (unsigned int)channel);
}

HAL_StatusTypeDef tjc_hmi_wave_addt_begin(tjc_hmi_t *dev,
                                          uint8_t component_id,
                                          uint8_t channel,
                                          uint16_t count)
{
    HAL_StatusTypeDef status;

    if (dev == NULL || count == 0U || dev->addt_pending != 0U) {
        return HAL_ERROR;
    }

    dev->addt_pending = 1U;
    dev->addt_expected = count;
    status = tjc_hmi_sendf(dev, "addt %u,%u,%u",
                           (unsigned int)component_id,
                           (unsigned int)channel,
                           (unsigned int)count);
    if (status != HAL_OK) {
        dev->addt_pending = 0U;
        dev->addt_expected = 0U;
    }
    return status;
}

HAL_StatusTypeDef tjc_hmi_wave_addt_write(tjc_hmi_t *dev,
                                          const uint8_t *values,
                                          uint16_t count)
{
    static const uint8_t end_marker[TJC_HMI_ADDT_END_LEN] = {
        0xFDU, 0xFFU, 0xFFU, 0xFFU
    };
    HAL_StatusTypeDef status;

    if (dev == NULL || dev->huart == NULL || values == NULL ||
        dev->addt_pending == 0U || count != dev->addt_expected) {
        return HAL_ERROR;
    }

    status = HAL_UART_Transmit(dev->huart, (uint8_t *)values, count,
                               TJC_HMI_TX_TIMEOUT_MS);
    if (status == HAL_OK) {
        status = HAL_UART_Transmit(dev->huart, (uint8_t *)end_marker,
                                   sizeof(end_marker), TJC_HMI_TX_TIMEOUT_MS);
    }

    dev->addt_pending = 0U;
    dev->addt_expected = 0U;
    return status;
}
