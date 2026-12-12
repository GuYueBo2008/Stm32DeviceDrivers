/**
 * @file    tjc_hmi_example.c
 * @brief   淘晶驰 TJC4827T143_011C_I_P20 串口屏示例（USART2）
 *
 * 将本文件加入 CubeMX 工程，并按 CubeMX-Setup.md 配置 USART2。
 * 在 main.c 中调用 tjc_hmi_demo_init()，主循环持续调用 tjc_hmi_demo_task()。
 * HAL_UART_RxCpltCallback() 的接入方式见 CubeMX-Setup.md。
 */

#include "main.h"
#include "tjc_hmi.h"

static tjc_hmi_t s_hmi;

void tjc_hmi_demo_init(void)
{
    if (tjc_hmi_init(&s_hmi) != HAL_OK) {
        Error_Handler();
    }

    (void)tjc_hmi_set_page(&s_hmi, "0");
    (void)tjc_hmi_set_text(&s_hmi, "t0.txt", "STM32F407 + TJC HMI");
    (void)tjc_hmi_set_number(&s_hmi, "n0.val", 0);
    (void)tjc_hmi_set_brightness(&s_hmi, 80U);
    (void)tjc_hmi_wave_clear(&s_hmi, 1U, 0U);
}

void tjc_hmi_demo_task(void)
{
    tjc_hmi_event_t event;

    (void)tjc_hmi_process(&s_hmi);

    while (tjc_hmi_get_event(&s_hmi, &event) > 0) {
        switch (event.type) {
        case TJC_HMI_EVENT_TOUCH:
            /* 例如：按下 page 0 上 component 1 时更新数字控件。 */
            if (event.page_id == 0U && event.component_id == 1U &&
                event.event == 1U) {
                (void)tjc_hmi_set_number(&s_hmi, "n0.val", 123);
            }
            break;

        case TJC_HMI_EVENT_NUMBER:
            /* 数值返回：event.number */
            break;

        case TJC_HMI_EVENT_STRING:
            /* 字符串返回：event.text */
            break;

        case TJC_HMI_EVENT_PAGE:
            /* 页面切换：event.page_id */
            break;

        case TJC_HMI_EVENT_COORDINATE:
            /* 坐标触摸：event.x / event.y / event.event */
            break;

        case TJC_HMI_EVENT_STARTUP:
            /* 屏幕上电启动 */
            break;

        case TJC_HMI_EVENT_WAVE_READY:
            /* addt 就绪后再调用 tjc_hmi_wave_addt_write() 发送原始采样字节。 */
            break;

        case TJC_HMI_EVENT_WAVE_DONE:
        case TJC_HMI_EVENT_ERROR:
        case TJC_HMI_EVENT_NONE:
        default:
            break;
        }
    }
}

/*
 * 将下面这一行调用合并到工程已有的 HAL_UART_RxCpltCallback() 中：
 *
 *     tjc_hmi_uart_rx_cplt_callback(huart);
 *
 * 不要在多个 .c 文件中重复定义 HAL_UART_RxCpltCallback()。
 */
