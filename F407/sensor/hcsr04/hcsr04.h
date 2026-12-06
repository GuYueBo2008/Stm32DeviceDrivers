/**
 * @file hcsr04.h
 * @brief HC-SR04 测距驱动（STM32F407ZGT6 + STM32Cube HAL）。
 */
#ifndef HCSR04_H
#define HCSR04_H

#include <stdbool.h>
#include <stdint.h>
#include "stm32f4xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HCSR04_OK = 0,
    HCSR04_INVALID_ARGUMENT,  /**< 参数或定时器配置无效 */
    HCSR04_BUSY,              /**< 距上次触发的间隔不足 */
    HCSR04_TIMEOUT,           /**< 未在约 40 ms 内收到完整 Echo */
    HCSR04_OUT_OF_RANGE,      /**< 换算距离超出 2～400 cm */
    HCSR04_CAPTURE_ERROR,    /**< 捕获被覆盖或边沿顺序异常 */
    HCSR04_TIMER_ERROR        /**< 定时器启动失败或无法生成触发脉冲 */
} HCSR04_StatusTypeDef;

typedef struct {
    TIM_HandleTypeDef *htim;
    GPIO_TypeDef *trig_port;
    uint16_t trig_pin;
    uint32_t last_trigger_ms;
    bool has_triggered;
} HCSR04_HandleTypeDef;

/**
 * @brief 初始化驱动，在 CubeMX 的 GPIO 和 HAL_TIM_IC_Init 完成后调用一次。
 * @param dev 调用方提供的句柄，同一个实例由一个主循环或任务使用。
 * @param htim 专用定时器，使用内部时钟，预分频后以 1 MHz 向上计数，ARR >= 65535。
 *             驱动占用 CH1 和 CH2，Echo 接 TIMx_CH2 的复用引脚。
 * @param trig_port Trig GPIO 端口，配置为推挽输出、初始低电平。
 * @param trig_pin 单个 Trig GPIO 引脚，例如 GPIO_PIN_4。
 * @note F407 示例为 TIM9，Echo 接 PE6（AF3），Trig 接 PE4。
 *       驱动通过 CH2 直接捕获上升沿、CH1 间接捕获同一 TI2 的下降沿。
 *       CubeMX 只需为 CH2 配置输入捕获，驱动负责启动两个捕获通道。
 */
HCSR04_StatusTypeDef HCSR04_Init(HCSR04_HandleTypeDef *dev,
                                TIM_HandleTypeDef *htim,
                                GPIO_TypeDef *trig_port,
                                uint16_t trig_pin);

/**
 * @brief 阻塞测距。仅在 HCSR04_OK 时写入 distance_cm。
 * @note 从主循环或任务串行调用，保持 HAL 默认的 1 ms 时基运行。
 *       两次测量建议间隔至少 61 ms，正常等待上限约 40 ms。
 *       使用约 20 °C 的声速 343 m/s 换算距离。
 */
HCSR04_StatusTypeDef HCSR04_Measure(HCSR04_HandleTypeDef *dev, float *distance_cm);

#ifdef __cplusplus
}
#endif

#endif /* HCSR04_H */
