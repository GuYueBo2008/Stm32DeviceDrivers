/**
 * @file hcsr04.c
 * @brief HC-SR04 测距驱动（STM32F407ZGT6 + STM32Cube HAL）。
 */
#include "hcsr04.h"

#define HCSR04_TRIGGER_US              12U
#define HCSR04_TRIGGER_TIMEOUT_MS      2U
/* 预留一个毫秒节拍的量化误差，确保两次触发间隔至少 60 ms。 */
#define HCSR04_TRIGGER_INTERVAL_MS     61U
#define HCSR04_ECHO_TIMEOUT_MS         40U
#define HCSR04_CM_PER_US                0.01715f
#define HCSR04_CAPTURE_FLAGS           (TIM_FLAG_CC1 | TIM_FLAG_CC2)
#define HCSR04_OVERCAPTURE_FLAGS       (TIM_FLAG_CC1OF | TIM_FLAG_CC2OF)

/* 两次读数相隔不足一个计数周期，兼容 16 位和 32 位计数器。 */
static uint32_t HCSR04_ElapsedUs(uint32_t start, uint32_t end, uint32_t period)
{
    if (end >= start) {
        return end - start;
    }

    return (period - start) + 1U + end;
}

HCSR04_StatusTypeDef HCSR04_Init(HCSR04_HandleTypeDef *dev,
                                TIM_HandleTypeDef *htim,
                                GPIO_TypeDef *trig_port,
                                uint16_t trig_pin)
{
    TIM_IC_InitTypeDef config = {0};

    if (dev == NULL) {
        return HCSR04_INVALID_ARGUMENT;
    }

    dev->htim = NULL;
    if ((htim == NULL) || !IS_TIM_CC2_INSTANCE(htim->Instance) ||
        (htim->Init.CounterMode != TIM_COUNTERMODE_UP) ||
        (__HAL_TIM_GET_AUTORELOAD(htim) < UINT16_MAX) ||
        (trig_port == NULL) || (trig_pin == 0U) ||
        ((trig_pin & (trig_pin - 1U)) != 0U)) {
        return HCSR04_INVALID_ARGUMENT;
    }

    HAL_GPIO_WritePin(trig_port, trig_pin, GPIO_PIN_RESET);

    config.ICPolarity = TIM_INPUTCHANNELPOLARITY_RISING;
    config.ICSelection = TIM_ICSELECTION_DIRECTTI;
    config.ICPrescaler = TIM_ICPSC_DIV1;
    config.ICFilter = 0U;
    if (HAL_TIM_IC_ConfigChannel(htim, &config, TIM_CHANNEL_2) != HAL_OK) {
        return HCSR04_TIMER_ERROR;
    }

    config.ICPolarity = TIM_INPUTCHANNELPOLARITY_FALLING;
    config.ICSelection = TIM_ICSELECTION_INDIRECTTI;
    if (HAL_TIM_IC_ConfigChannel(htim, &config, TIM_CHANNEL_1) != HAL_OK) {
        return HCSR04_TIMER_ERROR;
    }

    if (HAL_TIM_IC_Start(htim, TIM_CHANNEL_2) != HAL_OK) {
        return HCSR04_TIMER_ERROR;
    }

    if (HAL_TIM_IC_Start(htim, TIM_CHANNEL_1) != HAL_OK) {
        (void)HAL_TIM_IC_Stop(htim, TIM_CHANNEL_2);
        return HCSR04_TIMER_ERROR;
    }

    dev->trig_port = trig_port;
    dev->trig_pin = trig_pin;
    dev->has_triggered = false;
    dev->htim = htim;
    return HCSR04_OK;
}

HCSR04_StatusTypeDef HCSR04_Measure(HCSR04_HandleTypeDef *dev, float *distance_cm)
{
    TIM_HandleTypeDef *htim;
    uint32_t period;
    uint32_t capture_start;
    uint32_t trigger_start;
    uint32_t trigger_tick;
    uint32_t flags;
    uint32_t rising_us;
    uint32_t falling_us;
    float distance;

    if ((dev == NULL) || (dev->htim == NULL) || (distance_cm == NULL)) {
        return HCSR04_INVALID_ARGUMENT;
    }

    if (dev->has_triggered &&
        ((HAL_GetTick() - dev->last_trigger_ms) < HCSR04_TRIGGER_INTERVAL_MS)) {
        return HCSR04_BUSY;
    }

    htim = dev->htim;
    period = __HAL_TIM_GET_AUTORELOAD(htim);
    __HAL_TIM_CLEAR_FLAG(htim, HCSR04_CAPTURE_FLAGS | HCSR04_OVERCAPTURE_FLAGS);
    capture_start = __HAL_TIM_GET_COUNTER(htim);

    HAL_GPIO_WritePin(dev->trig_port, dev->trig_pin, GPIO_PIN_SET);
    trigger_start = __HAL_TIM_GET_COUNTER(htim);
    trigger_tick = HAL_GetTick();
    while (HCSR04_ElapsedUs(trigger_start, __HAL_TIM_GET_COUNTER(htim), period) <
           HCSR04_TRIGGER_US) {
        if ((HAL_GetTick() - trigger_tick) >= HCSR04_TRIGGER_TIMEOUT_MS) {
            break;
        }
    }
    HAL_GPIO_WritePin(dev->trig_port, dev->trig_pin, GPIO_PIN_RESET);

    dev->last_trigger_ms = HAL_GetTick();
    dev->has_triggered = true;
    if ((dev->last_trigger_ms - trigger_tick) >= HCSR04_TRIGGER_TIMEOUT_MS) {
        return HCSR04_TIMER_ERROR;
    }

    /* 两个 CCR 由硬件独立锁存，无需在 Echo 高电平期间切换极性。 */
    do {
        if ((HAL_GetTick() - dev->last_trigger_ms) >= HCSR04_ECHO_TIMEOUT_MS) {
            return HCSR04_TIMEOUT;
        }

        flags = htim->Instance->SR;
        if ((flags & HCSR04_OVERCAPTURE_FLAGS) != 0U) {
            return HCSR04_CAPTURE_ERROR;
        }
    } while ((flags & HCSR04_CAPTURE_FLAGS) != HCSR04_CAPTURE_FLAGS);

    rising_us = HCSR04_ElapsedUs(capture_start,
                                HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_2), period);
    falling_us = HCSR04_ElapsedUs(capture_start,
                                 HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_1), period);
    if (((htim->Instance->SR & HCSR04_OVERCAPTURE_FLAGS) != 0U) ||
        (falling_us <= rising_us) || (falling_us >= HCSR04_ECHO_TIMEOUT_MS * 1000U)) {
        return HCSR04_CAPTURE_ERROR;
    }

    distance = (float)(falling_us - rising_us) * HCSR04_CM_PER_US;
    if ((distance < 2.0f) || (distance > 400.0f)) {
        return HCSR04_OUT_OF_RANGE;
    }

    *distance_cm = distance;
    return HCSR04_OK;
}
