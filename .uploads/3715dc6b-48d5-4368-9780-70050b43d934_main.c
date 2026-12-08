/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "dac.h"
#include "dma.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "uart.h"
#include <string.h>
#include <stdio.h>
#include <math.h>  
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define SINE_N                    100U
#define SCREEN_WAVE_MAX           199U
#define SCREEN_WAVE_INTERVAL_MS   20U
#define SCREEN_TEXT_INTERVAL_MS   100U
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
#define RGB_FADE_STEP_MS   5U
static const uint16_t notes[] = {262, 294, 330, 349, 392, 440, 494, 523};
#define NOTE_LEN           (sizeof(notes) / sizeof(notes[0]))
#define NOTE_DURATION_MS   250U
static uint16_t sine[SINE_N];
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
static void RGB_Set(uint8_t r, uint8_t g, uint8_t b);
void Buzzer_SetFreq(uint32_t freq);
static void Screen_SendCommand(const char *command);
static void Screen_Init(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static uint32_t cycles_per_us;
volatile float distance_cm = -1.0f;
static char uart_tx_buf[64];
static uint32_t last_upload_tick = 0U;

void HCSR04_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    cycles_per_us = SystemCoreClock / 1000000U;

    /* TIM2 为 32 位定时器，1MHz 计数，避免 1ms 周期导致长距离溢出 */
    __HAL_TIM_SET_AUTORELOAD(&htim2, 0xFFFFFFFFU);
    __HAL_TIM_SET_COUNTER(&htim2, 0U);
    HAL_GPIO_WritePin(TRIG_GPIO_Port, TRIG_Pin, GPIO_PIN_RESET);

    /* CH1 捕获上升沿，CH2 捕获下降沿 */
    (void)HAL_TIM_IC_Start(&htim2, TIM_CHANNEL_1);
    (void)HAL_TIM_IC_Start(&htim2, TIM_CHANNEL_2);
}

static void delay_us(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;

    while ((DWT->CYCCNT - start) < us * cycles_per_us) {
    }
}

/* Ã¨Â¿â€Ã¥â?ºÅ¾Ã¨Â·ÂÃ§Â¦Â»Ã¯Â¼Å’Ã¥Ââ?¢Ã¤Â½Â? cmÃ¯Â¼â€ºÃ¨Â¿â?Ã¥â?ºÅ? -1 Ã¨Â¡Â¨Ã§Â¤ÂºÃ¦Âµâ€¹Ã©â?¡ÂÃ¨Â¶â?¦Ã¦â?”Â? */
float HCSR04_ReadCm(void)
{
    uint32_t start;
    uint32_t rise;
    uint32_t fall;
    uint32_t pulse_us;
    uint32_t timeout_cycles = 40000U * cycles_per_us;

    /* Ã¥Ââ€˜Ã©â‚¬ÂÃ¨â€¡Â³Ã¥Â°â?? 10ÃŽÂ¼s Ã§Å¡â€žÃ¨Â§Â¦Ã¥Ââ?˜Ã¤Â¿Â¡Ã¥ÂÂ? */
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_CC1);
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_CC2);
    __HAL_TIM_SET_COUNTER(&htim2, 0U);

    HAL_GPIO_WritePin(TRIG_GPIO_Port, TRIG_Pin, GPIO_PIN_RESET);
    delay_us(2);

    HAL_GPIO_WritePin(TRIG_GPIO_Port, TRIG_Pin, GPIO_PIN_SET);
    delay_us(10);

    HAL_GPIO_WritePin(TRIG_GPIO_Port, TRIG_Pin, GPIO_PIN_RESET);

    /* Ã§Â­â€°Ã¥Â¾â?? Echo Ã¥ÂËœÃ¦Ë†ÂÃ©Â«ËœÃ§â€ÂµÃ¥Â¹Â? */
    start = DWT->CYCCNT;

    while (__HAL_TIM_GET_FLAG(&htim2, TIM_FLAG_CC1) == RESET) {
        if ((DWT->CYCCNT - start) > timeout_cycles) {
            return -1.0f;
        }
    }

    /* Ã¦Âµâ€¹Ã©â?¡Â? Echo Ã©Â«ËœÃ§â€ÂµÃ¥Â¹Â³Ã¦Å’ÂÃ§Â»Â­Ã¦â?”Â¶Ã©â?”Â? */
    rise = HAL_TIM_ReadCapturedValue(&htim2, TIM_CHANNEL_1);
    start = DWT->CYCCNT;

    while (__HAL_TIM_GET_FLAG(&htim2, TIM_FLAG_CC2) == RESET) {
        if ((DWT->CYCCNT - start) > timeout_cycles) {
            return -1.0f;
        }
    }

    fall = HAL_TIM_ReadCapturedValue(&htim2, TIM_CHANNEL_2);
    pulse_us = fall - rise;

    if ((pulse_us < 100U) || (pulse_us > 25000U)) {
        return -1.0f;
    }

    return pulse_us / 58.0f;
}
static void Sine_Table_Init(void)
{
    uint32_t i;
    for (i = 0U; i < SINE_N; i++)
    {
        sine[i] = (uint16_t)(2048.0f +
                             2047.0f * sinf(2.0f * 3.1415926f * i / SINE_N));
    }
}

const uint16_t row[4] = {
    GPIO_PIN_0, GPIO_PIN_1,
    GPIO_PIN_2, GPIO_PIN_3
};
const uint16_t col[4] = {
    GPIO_PIN_4, GPIO_PIN_5,
    GPIO_PIN_6, GPIO_PIN_7
};
const char keymap[4][4] = {
    {'1', '2', '3', 'A'},
    {'4', '5', '6', 'B'},
    {'7', '8', '9', 'C'},
    {'*', '0', '#', 'D'}
};
static char Key_Scan(void)
{
    const uint16_t rows = GPIO_PIN_0 | GPIO_PIN_1 |
                          GPIO_PIN_2 | GPIO_PIN_3;
    int i, j;

    for (i = 0; i < 4; i++)
    {
        HAL_GPIO_WritePin(GPIOE, rows, GPIO_PIN_SET);      /* ÃƒÂ©Ã¢â‚¬Â¡Ã…Â ÃƒÂ¦Ã??ÂÃ‚Â¾ÃƒÂ¦Ã¢???ÃƒÂ¦Ã…â€œÃ¢â‚¬Â°ÃƒÂ¨Ã‚Â¡Ã…? */
        HAL_GPIO_WritePin(GPIOE, row[i], GPIO_PIN_RESET);  /* ÃƒÂ¥Ã‚Â½Ã¢â‚¬Å“ÃƒÂ¥Ã??Â°Ã‚ÂÃƒÂ¨Ã‚Â¡Ã…â€™ÃƒÂ¦Ã??Â¹Ã¢?Â°ÃƒÂ¤Ã‚?? */
        HAL_Delay(1);                                      /* ÃƒÂ§Ã‚Â­Ã¢â‚¬Â°ÃƒÂ§Ã??ÂÃ‚ÂµÃƒÂ¥Ã‚Â¹Ã‚Â³ÃƒÂ§Ã‚Â¨Ã‚Â³ÃƒÂ¥Ã‚?? */

        for (j = 0; j < 4; j++)
        {
            if (HAL_GPIO_ReadPin(GPIOE, col[j]) == GPIO_PIN_RESET)
            {
                HAL_GPIO_WritePin(GPIOE, rows, GPIO_PIN_SET);
                return keymap[i][j];
            }
        }
    }

    HAL_GPIO_WritePin(GPIOE, rows, GPIO_PIN_SET);
    return 0;                                              /* ÃƒÂ¦Ã‚Â²Ã‚Â¡ÃƒÂ¦Ã…â€œÃ¢â‚¬Â°ÃƒÂ¦Ã…â€™Ã??Â°ÃƒÂ©Ã¢?ÂÃ‚? */
}
static void RGB_Set(uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t period = __HAL_TIM_GET_AUTORELOAD(&htim3) + 1U;
    __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_1, (uint32_t)r * period / 255U);
    __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_2, (uint32_t)g * period / 255U);
    __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_3, (uint32_t)b * period / 255U);
}

void Buzzer_SetFreq(uint32_t freq)
{
    uint32_t period;

    if (freq == 0U)
    {
        __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_1, 0U);
        return;
    }
    if ((freq < 20U) || (freq > 20000U))
    {
        return;
    }

    period = (1000000U + freq / 2U) / freq;      /* ÃƒÂ¥Ã¢â‚¬Â°Ã‚ÂÃƒÂ¦Ã‚ÂÃ‚ÂÃƒÂ¯Ã‚Â¼Ã…Â¡TIM4 ÃƒÂ¨Ã‚Â®Ã‚Â¡ÃƒÂ¦Ã¢â‚¬Â¢Ã‚Â°ÃƒÂ¦Ã??â€Ã‚Â¶ÃƒÂ©Ã??â„¢Ã?? 1MHzÃƒÂ¯Ã‚Â¼Ã…â€™PSC=83 */
    __HAL_TIM_SET_AUTORELOAD(&htim4, period - 1U);
    __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_1, period / 2U);
    (void)HAL_TIM_GenerateEvent(&htim4, TIM_EVENTSOURCE_UPDATE);
    __HAL_TIM_CLEAR_FLAG(&htim4, TIM_FLAG_UPDATE);
}

static void Screen_SendCommand(const char *command)
{
    static const uint8_t terminator[3] = {0xFFU, 0xFFU, 0xFFU};

    (void)HAL_UART_Transmit(&huart2, (uint8_t *)command,
                            (uint16_t)strlen(command), 100U);
    (void)HAL_UART_Transmit(&huart2, (uint8_t *)terminator, 3U, 100U);
}

static void Screen_Init(void)
{
    HAL_Delay(500U);
    Screen_SendCommand("page 0");
    Screen_SendCommand("cle s0.id,255");
    Screen_SendCommand("t0.txt=\"Wave:Sine\"");
    Screen_SendCommand("t1.txt=\"F:1000Hz\"");
    Screen_SendCommand("t2.txt=\"Vpp:3.30V\"");
    Screen_SendCommand("t3.txt=\"U:0.00V\"");
    Screen_SendCommand("t4.txt=\"Pin:PA4\"");
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */
	char     key=0;
char     last_key = 0;
uint32_t key_tick = 0U;
  uint8_t  rx_buf[128];
  uint16_t n;
  static const char dma_msg[] = "[DMA] hello from STM32F407\r\n";

  uint32_t fade_tick;
  uint32_t fade_level;
  uint8_t  fade_dir;
  uint32_t note_tick;
  uint32_t note_index;
  uint32_t screen_wave_tick;
  uint32_t screen_text_tick;
  uint16_t screen_index;
	
  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_TIM4_Init();
  MX_TIM3_Init();
  MX_USART1_UART_Init();
  MX_DAC_Init();
  MX_TIM6_Init();
  MX_USART2_UART_Init();
  MX_TIM2_Init();
  /* USER CODE BEGIN 2 */
HCSR04_Init();
  if (uart_init() != 0)
  {
    /* ÃƒÂ¥Ã‚ÂÃ‚Â¯ÃƒÂ¥Ã…Â Ã‚Â¨ÃƒÂ¥Ã‚Â¤Ã‚Â±ÃƒÂ¨Ã‚Â´Ã‚Â¥ÃƒÂ¯Ã‚Â¼Ã…Â¡ÃƒÂ©?Ã…Â¡ÃƒÂ¥Ã‚Â¸Ã‚Â¸ÃƒÂ¦Ã‹Å“? CubeMX ÃƒÂ©Ã¢â‚¬Â¡Ã…â?™ÃƒÂ¦Ã‚Â²Ã‚Â¡ÃƒÂ¥Ã??? DMA / USART1 ÃƒÂ¥Ã¢â‚¬Â¦Ã‚Â¨ÃƒÂ¥Ã‚Â±Ã¢â?šÂ¬ÃƒÂ¤Ã‚Â¸Ã‚Â­ÃƒÂ¦Ã¢â‚¬â€œÃ?? */
    while (1)
		{
		}
  }
  HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_1);
  HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_2);
  HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_3);
  HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_1);

  /* ÃƒÂ©Ã‹Å“Ã‚Â»ÃƒÂ¥Ã‚Â¡Ã…Â¾ÃƒÂ¦Ã¢â‚¬â?Ã‚Â¥ÃƒÂ¥Ã‚Â¿Ã??â€ÃƒÂ¥Ã??Â¦Ã‹â€ ÃƒÂ¥Ã‚ÂÃ??ËœÃƒÂ¯Ã‚Â¼Ã…â€™ÃƒÂ¥Ã‚Â¼Ã??Å¡ÃƒÂ¦Ã‚?? DMA ÃƒÂ¦Ã¢â‚¬ÂÃ‚Â¾ÃƒÂ¦Ã…â?œÃ¢â?šÂ¬ÃƒÂ¥Ã‚Â?? */
  uart_puts("\r\n===== UART HAL Driver Ready =====\r\n");
  uart_puts("Baud: 115200, 8N1. Type anything, I'll echo it.\r\n");
  (void)uart_send((const uint8_t *)dma_msg, (uint16_t)strlen(dma_msg),
                  UART_MODE_DMA);

  fade_level = 0U;
  fade_dir   = 1U;
  fade_tick  = HAL_GetTick();
  RGB_Set(0, 0, 255);

  Buzzer_SetFreq(notes[0]);
  note_index = 1U;
  note_tick  = HAL_GetTick();
	 Sine_Table_Init();
  HAL_DAC_Start(&hdac, DAC_CHANNEL_1);
  if (HAL_DAC_Start_DMA(&hdac, DAC_CHANNEL_1,
                        (uint32_t *)sine, SINE_N,
                        DAC_ALIGN_12B_R) != HAL_OK)
  {
      Error_Handler();
  }
  HAL_TIM_Base_Start(&htim6);

  Screen_Init();
  screen_wave_tick = HAL_GetTick();
  screen_text_tick = screen_wave_tick;
  screen_index = 0U;
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
	  uint32_t now = HAL_GetTick();

    /* Ã¦Â¯Â 200ms Ã¤Â¸Å Ã¤Â¼Â Ã¤Â¸â‚¬Ã¦Â¬Â¡Ã¯Â¼Å’Ã¤Â¸â?Ã¤Â¸Å Ã¤Â¸â‚¬Ã¦Â¬Â¡Ã¤Â¸Â²Ã¥ÂÂ£Ã¥Ââ€˜Ã©â‚¬ÂÃ¥Â·Â²Ã§Â»ÂÃ¥Â®Å’Ã¦Ë†Â */
    if ((uart_tx_busy() == 0U) &&
        ((now - last_upload_tick) >= 200U)) {

        int len;

        last_upload_tick = now;
        distance_cm = HCSR04_ReadCm();

        if (distance_cm >= 0.0f) {
            uint32_t distance_x10 =
                (uint32_t)(distance_cm * 10.0f + 0.5f);

            len = snprintf(uart_tx_buf,
                           sizeof(uart_tx_buf),
                           "Distance: %lu.%lu cm\r\n",
                           (unsigned long)(distance_x10 / 10U),
                           (unsigned long)(distance_x10 % 10U));
        } else {
            len = snprintf(uart_tx_buf,
                           sizeof(uart_tx_buf),
                           "Distance: timeout\r\n");
        }

        (void)uart_send((const uint8_t *)uart_tx_buf,
                        (uint16_t)len,
                        UART_MODE_IRQ);
    }
    now = HAL_GetTick();

    /* RGBÃƒÂ¯Ã‚Â¼Ã…Â¡ÃƒÂ§Ã‚ÂºÃ‚Â¢ÃƒÂ¨Ã¢â‚¬Å“Ã‚ÂÃƒÂ¦Ã‚Â¸Ã‚ÂÃƒÂ¥Ã‚ÂÃ‹Å“ÃƒÂ¯Ã‚Â¼Ã…â?™ÃƒÂ¦Ã??? 5ms ÃƒÂ¥Ã‚ÂÃ‹Å“ÃƒÂ¤Ã‚Â¸Ã¢â€šÂ¬ÃƒÂ§Ã??? */
    if ((now - fade_tick) >= RGB_FADE_STEP_MS)
    {
      fade_tick += RGB_FADE_STEP_MS;

      if (fade_dir != 0U)
      {
        if (fade_level < 255U) { fade_level++; }
        else                   { fade_dir = 0U; }
      }
      else
      {
        if (fade_level > 0U)   { fade_level--; }
        else                   { fade_dir = 1U; }
      }

      RGB_Set((uint8_t)fade_level, 0U, (uint8_t)(255U - fade_level));
    }

    /* ÃƒÂ©Ã…Â¸Ã‚Â³ÃƒÂ©Ã‹Å“Ã‚Â¶ÃƒÂ¯Ã‚Â¼Ã…Â¡ÃƒÂ¦Ã‚Â¯Ã‚Â 250ms ÃƒÂ¤Ã‚Â¸?ÃƒÂ¤Ã‚Â¸Ã‚ÂªÃƒÂ©Ã…Â¸Ã‚Â³ÃƒÂ¯Ã‚Â¼?8 ÃƒÂ¤Ã‚Â¸Ã‚ÂªÃƒÂ¦Ã¢â‚¬â„¢Ã‚Â­ÃƒÂ¥Ã‚Â®Ã…â€™ÃƒÂ¥Ã‚ÂÃ…Â½ÃƒÂ©Ã‚ÂÃ¢â?žÂ¢ÃƒÂ©Ã…Â¸Ã‚Â? */
    if ((now - note_tick) >= NOTE_DURATION_MS)
    {
      note_tick += NOTE_DURATION_MS;
      if (note_index < NOTE_LEN)
      {
        Buzzer_SetFreq(notes[note_index]);
        note_index++;
      }
      else
      {
        Buzzer_SetFreq(0U);
      }
    }

    /* ÃƒÂ¤Ã‚Â¸Ã‚Â²ÃƒÂ¥Ã‚ÂÃ‚Â£ÃƒÂ¥Ã¢â‚¬ÂºÃ…Â¾ÃƒÂ¦Ã‹Å“Ã‚Â¾ÃƒÂ¯Ã‚Â¼Ã…Â¡ÃƒÂ©Ã‚ÂÃ…Â¾ÃƒÂ©Ã‹Å“Ã‚Â»ÃƒÂ¥Ã‚Â¡Ã…Â¾ÃƒÂ¨Ã‚Â¯Ã‚Â»ÃƒÂ¥Ã‚ÂÃ??â€œÃƒÂ¯Ã‚Â¼Ã…â?™ÃƒÂ©Ã‚ÂÃ‚Â¿ÃƒÂ¥Ã??Â¦Ã‚ÂÃƒÂ¦Ã¢?Â¹Ã¢?â€œÃƒÂ¦Ã???? 5ms ÃƒÂ¦Ã‚Â¸Ã‚ÂÃƒÂ¥Ã‚ÂÃ‹Å“ */
    n = uart_read(rx_buf, (uint16_t)sizeof(rx_buf));
    if (n > 0U)
    {
      (void)uart_send(rx_buf, n, UART_MODE_BLOCK);
		}
		if ((now - key_tick) >= 10U)
    {
      key_tick = now;
      key = Key_Scan();
		
      if ((key != 0) && (key != last_key))
      {
        char msg[12];
        (void)sprintf(msg, "[KEY] %c\r\n", key);
        (void)uart_send((const uint8_t *)msg, (uint16_t)strlen(msg),
                        UART_MODE_BLOCK);
      }
      last_key = key;
    
    }

    if ((now - screen_wave_tick) >= SCREEN_WAVE_INTERVAL_MS)
    {
      char cmd[40];
      uint32_t value;

      screen_wave_tick = now;
      value = (uint32_t)sine[screen_index] * SCREEN_WAVE_MAX / 4095U;
      (void)sprintf(cmd, "add s0.id,0,%lu", (unsigned long)value);
      Screen_SendCommand(cmd);

      screen_index++;
      if (screen_index >= SINE_N)
      {
        screen_index = 0U;
      }
    }

    if ((now - screen_text_tick) >= SCREEN_TEXT_INTERVAL_MS)
    {
      char cmd[40];
      uint32_t mv;

      screen_text_tick = now;
      mv = (uint32_t)sine[screen_index] * 3300U / 4095U;
      (void)sprintf(cmd, "t3.txt=\"U:%lu.%02luV\"",
                    (unsigned long)(mv / 1000U),
                    (unsigned long)((mv % 1000U) / 10U));
      Screen_SendCommand(cmd);
    }
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
