/* ============================================================================
 *  main.c
 *  ---------------------------------------------------------------------------
 *  2026 南京邮电大学电赛初选（单片机方向）—— 综合驱动程序
 *
 *  任务1：GPIO 基础驱动（屏幕文本 / 70s 倒计时 / RGB 彩灯节拍 / 按键调时）
 *  任务2：简易乐器    （串口乐谱 "YP=01 02 ..." 解析 → 蜂鸣器 1s/音 循环播放）
 *  任务3：简易示波器  （ADC 采集 → 类型/频率/峰峰值/均值 → 屏幕显示+绘图
 *                       → 输出与输入同频同相的方波）
 *  ---------------------------------------------------------------------------
 *  硬件映射（与 fengming.ioc 对应）
 *    RGB LED      TIM3_CH1/2/3  → PA6(R) / PB5(G) / PB0(B)
 *    蜂鸣器        TIM4_CH1      → PD12
 *    矩阵键盘      GPIOE PE0~PE3(行) / PE4~PE7(列)   4x4
 *    串口屏        USART2        → PA2(TX) / PA3(RX)  115200 8N1
 *    上位机口令    USART1        → PA9(TX) / PA10(RX) 115200 8N1
 *    ADC 输入      ADC1_IN0      → PA0   （原 TRIG 引脚，本程序改为模拟输入）
 *    方波输出      TIM2_CH1      → PA5   （PWM 50%，同频同相输出）
 *    方波相位同步  TIM2_CH2      → PA1   （输入捕获，上升沿复位 TIM2）
 *  ---------------------------------------------------------------------------
 *  按键定义
 *    '1'/'2'/'3'  → 切换到 任务1 / 任务2 / 任务3 界面
 *    任务1： 'A' 启动倒计时   'B' 时间+0.1s   'C' 时间-0.1s   '*' 选择要调的灯
 *  ---------------------------------------------------------------------------
 *  串口屏控件要求（USART HMI 工程）
 *    t0  文本：标题（大字号）
 *    t1  文本：倒计时（大字号，如 32 号）
 *    t2  文本：彩灯时间  "CY:1.0"
 *    t3  文本：乐谱显示
 *    t4  文本：波形类型      t5  文本：频率
 *    t6  文本：峰峰值        t7  文本：均值
 *    s0  曲线/波形控件：通道数=1，x轴最大值=100，y轴 0~4095，自动滚动
 * ==========================================================================*/

/* ============================================================================
 *  第 1 部分：头文件
 * ==========================================================================*/
#include "main.h"
#include "dac.h"
#include "dma.h"
#include "gpio.h"
#include "tim.h"
#include "usart.h"

/* USER CODE BEGIN Includes */
#include "uart.h"          /* USART1 的 DMA+IDLE 环形缓冲驱动 */
#include <stdio.h>
#include <string.h>
/* USER CODE END Includes */

/* ============================================================================
 *  第 2 部分：可调参数（宏）
 * ==========================================================================*/
/* USER CODE BEGIN PD */

/* ---- 任务1 ---- */
#define CD_START_VALUE        70U     /* 倒计时起点（秒） */
#define CD_TICK_MS            1000U   /* 倒计时步进 1s */
#define CD_BLINK_MS           250U    /* 到 00 后闪烁半周期 */
#define Y_MIN10               5U      /* 单色时间下限 0.5s（单位 0.1s） */
#define Y_MAX10               20U     /* 单色时间上限 2.0s */
#define Y_STEP10              1U      /* 按键步进 0.1s */

/* ---- 任务2 ---- */
#define SCORE_LEN             7U      /* 乐谱长度固定 7 个音 */
#define NOTE_PLAY_MS          1000U   /* 每个音持续 1s */

/* ---- 任务3 ---- */
#define ADC_BUF_LEN           2048U   /* ADC DMA 采样点数 */
#define ADC_FS_HZ             21341U  /* 采样率 ≈ 10.5MHz / (480+12) */
#define ADC_VREF_MV           3300U   /* 参考电压 mV */
#define WAVE_POINTS           80U     /* 屏幕上每次绘制的点数（2.4 寸 320x240 用 80 点） */
#define ANALYSIS_MS           200U    /* 每 200ms 分析/刷新一次 */

/* ---- 2.4 寸串口屏（TJC 320x240，如 TJC3224T124 / T1-24）---- */
#define SCREEN_CJK_FONT       1U      /* 1=屏字库已含中文(GB2312)，代码直接发中文
                                         0=中文全部做成屏上静态文本，代码只发 ASCII
                                         （0 可大幅减小 .tft 体积，避免下载失败） */

/* USER CODE END PD */

/* ============================================================================
 *  第 3 部分：全局变量
 * ==========================================================================*/
/* USER CODE BEGIN PV */

/* ---------- 中文用 GB2312 字节转义，避免源文件编码差异导致乱码 ---------- */
#define ZH_TITLE   "\xCE\xDE\xB4\xB4\xD0\xC2\xB2\xBB\xC4\xCF\xD3\xCA" /* 无创新不南邮 */
#define ZH_SINE    "\xD5\xFD\xCF\xD2"                                 /* 正弦 */
#define ZH_SQUARE  "\xB7\xBD\xB2\xA8"                                 /* 方波 */
#define ZH_TRI     "\xC8\xFD\xBD\xC7"                                 /* 三角 */

/* 2.4 寸屏若没有中文字库，改用 ASCII（中文标签做成屏上静态文本） */
#if (SCREEN_CJK_FONT != 0U)
#define TXT_TITLE   ZH_TITLE
#define TXT_SINE    ZH_SINE
#define TXT_SQUARE  ZH_SQUARE
#define TXT_TRI     ZH_TRI
#else
#define TXT_TITLE   ""
#define TXT_SINE    "SINE"
#define TXT_SQUARE  "SQUARE"
#define TXT_TRI     "TRI"
#endif

/* ---------- 当前任务号 ---------- */
static uint8_t g_task = 1U;                 /* 1/2/3 */

/* ---------- 任务1：倒计时 ---------- */
typedef enum { CD_IDLE = 0, CD_RUN, CD_BLINK } CdState_t;
static CdState_t cd_state = CD_IDLE;
static uint16_t  cd_value = CD_START_VALUE;
static uint32_t  cd_tick  = 0U;
static uint32_t  blink_tick = 0U;
static uint8_t   blink_step = 0U;

/* ---------- 任务1：彩灯节拍 ---------- */
static uint8_t  color_y10[3] = { 10U, 10U, 10U };  /* R/G/B 各自时间，10 = 1.0s */
static uint8_t  color_idx    = 0U;                 /* 当前亮灯 0=R 1=G 2=B 3=W */
static uint8_t  adj_idx      = 0U;                 /* 正在被调节的灯 0..2 */
static uint32_t color_tick   = 0U;

/* ---------- 任务2：乐谱 ---------- */
static const uint16_t NOTE_FREQ[7] = { 131U, 147U, 165U, 175U, 196U, 220U, 247U };
/* 若任务书右表按 262/293/... 取，只需把上面 7 个数改成 262,293,330,349,392,440,494 */
static uint8_t  score[SCORE_LEN]         = { 1,2,3,4,5,6,7 };
static uint8_t  score_pending[SCORE_LEN] = { 1,2,3,4,5,6,7 };
static uint8_t  score_pending_flag = 0U;
static uint8_t  note_idx  = 0U;
static uint32_t note_tick = 0U;
static char     line_buf[64];
static uint8_t  line_len = 0U;

/* ---------- 任务3：示波器 ---------- */
typedef enum { SIG_SINE = 0, SIG_SQUARE, SIG_TRI } SigType_t;
typedef struct {
    uint32_t vpp_mv;      /* 峰峰值 mV */
    uint32_t mean_mv;     /* 均值   mV */
    uint32_t freq_x10;    /* 频率 ×10 */
    SigType_t type;
} SignalInfo_t;

static ADC_HandleTypeDef hadc1;
static DMA_HandleTypeDef hdma_adc1;
static uint16_t adc_buf[ADC_BUF_LEN];

static SignalInfo_t g_sig = { 0U, 0U, 0U, SIG_SINE };
static uint32_t analysis_tick = 0U;
static uint32_t last_square_fx10 = 0U;

/* ---------- 按键 ---------- */
static char     last_key  = 0;
static uint32_t key_tick  = 0U;

/* USER CODE END PV */

/* ============================================================================
 *  第 4 部分：函数声明
 * ==========================================================================*/
void SystemClock_Config(void);

/* USER CODE BEGIN PFP */
static void     Screen_Send(const char *cmd);
static void     Screen_Text(uint8_t id, const char *text);
static void     Screen_Init(void);
static void     Screen_ClearAll(void);

static void     RGB_Set(uint8_t r, uint8_t g, uint8_t b);
static void     RGB_Apply(uint8_t idx);
static void     Buzzer_SetFreq(uint32_t freq);

static char     Key_Scan(void);
static void     Key_Process(char key, uint32_t now);

static void     Task1_Init(void);
static void     Task1_Loop(uint32_t now);
static void     Task1_OnKey(char key);

static void     Task2_Init(void);
static void     Task2_Loop(uint32_t now);
static void     Task2_FeedChar(char c);
static void     Task2_ParseLine(const char *s);
static void     Task2_UpdateScoreText(void);

static void     Task3_Init(void);
static void     Task3_Loop(uint32_t now);
static void     ADC1_Init_Custom(void);
static void     Square_Init(void);
static void     Square_SetFreq(uint32_t freq_x10);
static void     Task3_Analyze(void);
static void     Task3_ShowResult(void);
static void     Task3_DrawWave(void);
/* USER CODE END PFP */

/* ============================================================================
 *  第 5 部分：屏幕（USART2 + 淘晶驰 TJC）驱动
 *  ---------------------------------------------------------------------------
 *  TJC 协议：ASCII 命令 + 0xFF 0xFF 0xFF 结尾
 * ==========================================================================*/
/* USER CODE BEGIN 0 */

/* 4-1 发送一条屏幕命令（自动补三个 0xFF 结束符） */
static void Screen_Send(const char *cmd)
{
    static const uint8_t end[3] = { 0xFFU, 0xFFU, 0xFFU };

    (void)HAL_UART_Transmit(&huart2, (uint8_t *)cmd, (uint16_t)strlen(cmd), 100U);
    (void)HAL_UART_Transmit(&huart2, end, 3U, 100U);
}

/* 4-2 更新文本控件 t<id>.txt */
static void Screen_Text(uint8_t id, const char *text)
{
    char cmd[192];

    (void)snprintf(cmd, sizeof(cmd), "t%u.txt=\"%s\"", (unsigned)id, text);
    Screen_Send(cmd);
}

/* 4-3 上电初始化：等屏启动、切页、清曲线、写静态文本 */
static void Screen_Init(void)
{
    HAL_Delay(500U);                 /* 屏上电 + baud 切换需要时间 */

    Screen_Send("page 0");
    Screen_Send("cle s0,0");         /* 清空曲线通道 0 */

    Screen_Text(0U, TXT_TITLE);      /* 标题：无创新不南邮（SCREEN_CJK_FONT=0 时留空） */
    Screen_Text(1U, "70");           /* 倒计时 */
    Screen_Text(2U, "CY:1.0");       /* 彩灯时间 */
    Screen_Text(3U, "YP:1 2 3 4 5 6 7");
    Screen_Text(4U, "");
    Screen_Text(5U, "");
    Screen_Text(6U, "");
    Screen_Text(7U, "");
}

/* 4-4 切换任务时清屏 */
static void Screen_ClearAll(void)
{
    Screen_Send("cle s0,0");
    Screen_Text(1U, "");
    Screen_Text(2U, "");
    Screen_Text(3U, "");
    Screen_Text(4U, "");
    Screen_Text(5U, "");
    Screen_Text(6U, "");
    Screen_Text(7U, "");
}

/* ============================================================================
 *  第 6 部分：RGB 灯 / 蜂鸣器
 * ==========================================================================*/

/* 6-1 三路 PWM 占空比（0~255） */
static void RGB_Set(uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t period = __HAL_TIM_GET_AUTORELOAD(&htim3) + 1U;

    __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_1, (uint32_t)r * period / 255U);
    __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_2, (uint32_t)g * period / 255U);
    __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_3, (uint32_t)b * period / 255U);
}

/* 6-2 按序号点亮：0=红 1=绿 2=蓝 3=白 */
static void RGB_Apply(uint8_t idx)
{
    switch (idx)
    {
    case 0U: RGB_Set(255U, 0U,   0U);   break;
    case 1U: RGB_Set(0U,   255U, 0U);   break;
    case 2U: RGB_Set(0U,   0U,   255U); break;
    default: RGB_Set(255U, 255U, 255U); break;
    }
}

/* 6-3 蜂鸣器频率（TIM4 计数时钟 1MHz：PSC=83） */
static void Buzzer_SetFreq(uint32_t freq)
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

    period = (1000000U + freq / 2U) / freq;
    __HAL_TIM_SET_AUTORELOAD(&htim4, period - 1U);
    __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_1, period / 2U);
    (void)HAL_TIM_GenerateEvent(&htim4, TIM_EVENTSOURCE_UPDATE);
    __HAL_TIM_CLEAR_FLAG(&htim4, TIM_FLAG_UPDATE);
}

/* ============================================================================
 *  第 7 部分：4x4 矩阵键盘
 * ==========================================================================*/
static const uint16_t row_pins[4] = { GPIO_PIN_0, GPIO_PIN_1, GPIO_PIN_2, GPIO_PIN_3 };
static const uint16_t col_pins[4] = { GPIO_PIN_4, GPIO_PIN_5, GPIO_PIN_6, GPIO_PIN_7 };
static const char keymap[4][4] = {
    { '1', '2', '3', 'A' },
    { '4', '5', '6', 'B' },
    { '7', '8', '9', 'C' },
    { '*', '0', '#', 'D' }
};

/* 7-1 扫描一次（有键返回键值，无键返回 0） */
static char Key_Scan(void)
{
    const uint16_t all_rows = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3;
    int i, j;

    for (i = 0; i < 4; i++)
    {
        HAL_GPIO_WritePin(GPIOE, all_rows, GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOE, row_pins[i], GPIO_PIN_RESET);
        HAL_Delay(1);

        for (j = 0; j < 4; j++)
        {
            if (HAL_GPIO_ReadPin(GPIOE, col_pins[j]) == GPIO_PIN_RESET)
            {
                HAL_GPIO_WritePin(GPIOE, all_rows, GPIO_PIN_SET);
                return keymap[i][j];
            }
        }
    }

    HAL_GPIO_WritePin(GPIOE, all_rows, GPIO_PIN_SET);
    return 0;
}

/* ============================================================================
 *  第 8 部分：任务1 —— GPIO 基础驱动
 * ==========================================================================*/

/* 8-1 任务1 初始化 */
static void Task1_Init(void)
{
    color_y10[0] = 10U;
    color_y10[1] = 10U;
    color_y10[2] = 10U;
    adj_idx     = 0U;
    color_idx   = 0U;
    color_tick  = HAL_GetTick();

    cd_state    = CD_IDLE;
    cd_value    = CD_START_VALUE;

    RGB_Apply(color_idx);
    Screen_Text(1U, "70");
    Screen_Text(2U, "CY:1.0");
}

/* 8-2 某一路灯的持续时间（ms）：前三路用各自 Y，白色取三者平均 */
static uint32_t Task1_ColorMs(uint8_t idx)
{
    uint32_t y10;

    if (idx < 3U)
    {
        y10 = color_y10[idx];
    }
    else
    {
        y10 = ((uint32_t)color_y10[0] + color_y10[1] + color_y10[2]) / 3U;
    }
    return y10 * 100U;
}

/* 8-3 屏幕显示 "CY:x.x"（显示当前正在调节的那一路） */
static void Task1_ShowTime(void)
{
    char txt[16];
    uint8_t y = color_y10[adj_idx];

    (void)snprintf(txt, sizeof(txt), "CY:%u.%u", (unsigned)(y / 10U), (unsigned)(y % 10U));
    Screen_Text(2U, txt);
}

/* 8-4 任务1 主循环（每次主循环调用） */
static void Task1_Loop(uint32_t now)
{
    char txt[8];

    /* --- 彩灯：按各自时间循环 红→绿→蓝→白 --- */
    if ((now - color_tick) >= Task1_ColorMs(color_idx))
    {
        color_tick = now;
        color_idx  = (uint8_t)((color_idx + 1U) & 0x03U);
        RGB_Apply(color_idx);
        Task1_ShowTime();
    }

    /* --- 倒计时状态机 --- */
    if (cd_state == CD_RUN)
    {
        if ((now - cd_tick) >= CD_TICK_MS)
        {
            cd_tick += CD_TICK_MS;

            if (cd_value > 0U)
            {
                cd_value--;
                (void)snprintf(txt, sizeof(txt), "%02u", (unsigned)cd_value);
                Screen_Text(1U, txt);
            }

            if (cd_value == 0U)
            {
                cd_state    = CD_BLINK;
                blink_step  = 0U;
                blink_tick  = now;
            }
        }
    }
    else if (cd_state == CD_BLINK)
    {
        if ((now - blink_tick) >= CD_BLINK_MS)
        {
            blink_tick += CD_BLINK_MS;
            blink_step++;

            Screen_Text(1U, ((blink_step & 1U) != 0U) ? "" : "00");

            if (blink_step >= 4U)          /* 闪 2 下（亮灭亮灭） */
            {
                cd_value = CD_START_VALUE;
                cd_state = CD_RUN;
                cd_tick  = now;
                Screen_Text(1U, "70");
            }
        }
    }
}

/* 8-5 任务1 按键处理 */
static void Task1_OnKey(char key)
{
    switch (key)
    {
    case 'A':                                  /* 启动/复位倒计时 */
        cd_value = CD_START_VALUE;
        cd_state = CD_RUN;
        cd_tick  = HAL_GetTick();
        Screen_Text(1U, "70");
        break;

    case 'B':                                  /* 时间 +0.1s */
        if (color_y10[adj_idx] < Y_MAX10)
        {
            color_y10[adj_idx] += Y_STEP10;
            Task1_ShowTime();
        }
        break;

    case 'C':                                  /* 时间 -0.1s */
        if (color_y10[adj_idx] > Y_MIN10)
        {
            color_y10[adj_idx] -= Y_STEP10;
            Task1_ShowTime();
        }
        break;

    case '*':                                  /* 切换要调节的灯 */
        adj_idx = (uint8_t)((adj_idx + 1U) % 3U);
        Task1_ShowTime();
        break;

    default:
        break;
    }
}

/* ============================================================================
 *  第 9 部分：任务2 —— 简易乐器
 * ==========================================================================*/

/* 9-1 任务2 初始化 */
static void Task2_Init(void)
{
    note_idx  = 0U;
    note_tick = HAL_GetTick();
    line_len  = 0U;
    Task2_UpdateScoreText();
    Buzzer_SetFreq(NOTE_FREQ[score[note_idx] - 1U]);
}

/* 9-2 把当前乐谱显示到 t3 */
static void Task2_UpdateScoreText(void)
{
    char txt[40];
    int n = 0, i;

    n += snprintf(txt + n, sizeof(txt) - (size_t)n, "YP:");
    for (i = 0; i < (int)SCORE_LEN; i++)
    {
        n += snprintf(txt + n, sizeof(txt) - (size_t)n, "%u%s",
                      (unsigned)score[i], (i == (int)SCORE_LEN - 1) ? "" : " ");
    }
    Screen_Text(3U, txt);
}

/* 9-3 逐字符喂入（USART1 收到的数据） */
static void Task2_FeedChar(char c)
{
    if (c == '\r')
    {
        return;
    }
    if (c == '\n')
    {
        line_buf[line_len] = '\0';
        if (line_len >= 4U)
        {
            Task2_ParseLine(line_buf);
        }
        line_len = 0U;
        return;
    }

    if (line_len < (uint8_t)(sizeof(line_buf) - 1U))
    {
        line_buf[line_len++] = c;
    }
    else
    {
        line_len = 0U;                 /* 超长丢弃 */
    }
}

/* 9-4 解析 "YP=01 02 03 04 05 06 07" */
static void Task2_ParseLine(const char *s)
{
    uint8_t tmp[SCORE_LEN];
    uint8_t cnt = 0U;
    uint8_t i;
    const char *p = s;

    if (strncmp(s, "YP=", 3) != 0)
    {
        return;
    }
    p = s + 3;

    while ((*p != '\0') && (cnt < SCORE_LEN))
    {
        while (*p == ' ')
        {
            p++;
        }
        if ((*p < '1') || (*p > '7'))
        {
            break;
        }
        tmp[cnt++] = (uint8_t)(*p - '0');
        p++;
        while ((*p >= '0') && (*p <= '9'))
        {
            p++;                        /* 跳过两位数字的第二位 */
        }
    }

    if (cnt == 0U)
    {
        return;
    }
    for (i = cnt; i < SCORE_LEN; i++)
    {
        tmp[i] = 1U;                    /* 不足 7 个用 1 补齐 */
    }

    memcpy(score_pending, tmp, SCORE_LEN);
    score_pending_flag = 1U;            /* 本轮播完后切换新乐谱 */
}

/* 9-5 任务2 主循环：每 1s 换一个音，7 个音一轮 */
static void Task2_Loop(uint32_t now)
{
    if ((now - note_tick) >= NOTE_PLAY_MS)
    {
        note_tick += NOTE_PLAY_MS;

        note_idx++;
        if (note_idx >= SCORE_LEN)      /* 一轮结束：刚好 7s，接收新乐谱 */
        {
            note_idx = 0U;
            if (score_pending_flag != 0U)
            {
                memcpy(score, score_pending, SCORE_LEN);
                score_pending_flag = 0U;
                Task2_UpdateScoreText();
            }
        }

        Buzzer_SetFreq(NOTE_FREQ[score[note_idx] - 1U]);
    }
}

/* ============================================================================
 *  第 10 部分：任务3 —— 简易示波器
 * ==========================================================================*/

/* 10-1 ADC1 + DMA2_Stream0 初始化（工程里没有 ADC，这里手动建立） */
static void ADC1_Init_Custom(void)
{
    GPIO_InitTypeDef        gpio = { 0 };
    ADC_ChannelConfTypeDef  ch   = { 0 };

    /* PA0 → 模拟输入 */
    __HAL_RCC_GPIOA_CLK_ENABLE();
    gpio.Pin  = GPIO_PIN_0;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* DMA2 Stream0 / Channel0 → ADC1，循环模式 */
    __HAL_RCC_DMA2_CLK_ENABLE();
    hdma_adc1.Instance                 = DMA2_Stream0;
    hdma_adc1.Init.Channel             = DMA_CHANNEL_0;
    hdma_adc1.Init.Direction           = DMA_PERIPH_TO_MEMORY;
    hdma_adc1.Init.PeriphInc           = DMA_PINC_DISABLE;
    hdma_adc1.Init.MemInc              = DMA_MINC_ENABLE;
    hdma_adc1.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_adc1.Init.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    hdma_adc1.Init.Mode                = DMA_CIRCULAR;
    hdma_adc1.Init.Priority            = DMA_PRIORITY_HIGH;
    hdma_adc1.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_adc1) != HAL_OK)
    {
        Error_Handler();
    }
    __HAL_LINKDMA(&hadc1, DMA_Handle, hdma_adc1);

    /* ADC1：连续转换 + DMA 循环请求 */
    __HAL_RCC_ADC1_CLK_ENABLE();
    hadc1.Instance                   = ADC1;
    hadc1.Init.ClockPrescaler        = ADC_CLOCK_SYNC_PCLK_DIV8;   /* 84M/8 = 10.5MHz */
    hadc1.Init.Resolution            = ADC_RESOLUTION_12B;
    hadc1.Init.ScanConvMode          = DISABLE;
    hadc1.Init.ContinuousConvMode    = ENABLE;
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.ExternalTrigConvEdge  = ADC_EXTERNALTRIGCONVEDGE_NONE;
    hadc1.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
    hadc1.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
    hadc1.Init.NbrOfConversion       = 1U;
    hadc1.Init.DMAContinuousRequests = ENABLE;
    hadc1.Init.EOCSelection          = ADC_EOC_SINGLE_CONV;
    if (HAL_ADC_Init(&hadc1) != HAL_OK)
    {
        Error_Handler();
    }

    ch.Channel      = ADC_CHANNEL_0;
    ch.Rank         = 1U;
    ch.SamplingTime = ADC_SAMPLETIME_480CYCLES;   /* 492 周期 ≈ 46.9us ≈ 21.3kSps */
    ch.Offset       = 0U;
    if (HAL_ADC_ConfigChannel(&hadc1, &ch) != HAL_OK)
    {
        Error_Handler();
    }

    if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)adc_buf, ADC_BUF_LEN) != HAL_OK)
    {
        Error_Handler();
    }
}

/* 10-2 TIM2 方波输出：CH1(PA5) 输出 PWM，CH2(PA1) 上升沿作为从模式复位源 */
static void Square_Init(void)
{
    GPIO_InitTypeDef       gpio = { 0 };
    TIM_OC_InitTypeDef     oc   = { 0 };
    TIM_IC_InitTypeDef     ic   = { 0 };
    TIM_SlaveConfigTypeDef sl   = { 0 };

    /* PA5 → TIM2_CH1 复用推挽 */
    __HAL_RCC_GPIOA_CLK_ENABLE();
    gpio.Pin       = GPIO_PIN_5;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF1_TIM2;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* 时基：1MHz 计数 */
    htim2.Instance               = TIM2;
    htim2.Init.Prescaler         = 83U;
    htim2.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim2.Init.Period            = 10000U - 1U;   /* 默认 100Hz */
    htim2.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    (void)HAL_TIM_PWM_Init(&htim2);

    /* CH1：50% 占空比方波 */
    oc.OCMode     = TIM_OCMODE_PWM1;
    oc.Pulse      = 5000U;
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    (void)HAL_TIM_PWM_ConfigChannel(&htim2, &oc, TIM_CHANNEL_1);

    /* CH2：上升沿输入捕获（仅用作从模式触发源） */
    ic.ICPolarity  = TIM_INPUTCHANNELPOLARITY_RISING;
    ic.ICSelection = TIM_ICSELECTION_DIRECTTI;
    ic.ICPrescaler = TIM_ICPSC_DIV1;
    ic.ICFilter    = 0U;
    (void)HAL_TIM_IC_ConfigChannel(&htim2, &ic, TIM_CHANNEL_2);

    /* 从模式：每次输入上升沿复位计数器 → 输出与输入同频同相 */
    sl.SlaveMode       = TIM_SLAVEMODE_RESET;
    sl.InputTrigger    = TIM_TS_TI2FP2;
    sl.TriggerPolarity = TIM_TRIGGERPOLARITY_RISING;
    sl.TriggerPrescaler= TIM_TRIGGERPRESCALER_DIV1;
    sl.TriggerFilter   = 0U;
    /* 若编译器报未定义，改成 HAL_TIM_SlaveConfigSynchronization */
    (void)HAL_TIM_SlaveConfigSynchro(&htim2, &sl);

    (void)HAL_TIM_PWM_Start(&htim2, TIM_CHANNEL_1);
    (void)HAL_TIM_IC_Start(&htim2, TIM_CHANNEL_2);
}

/* 10-3 设置方波频率（freq_x10 = Hz×10） */
static void Square_SetFreq(uint32_t freq_x10)
{
    uint32_t period;

    if ((freq_x10 < 100U) || (freq_x10 > 5000U))     /* 限幅 10Hz~500Hz */
    {
        return;
    }
    if (freq_x10 == last_square_fx10)                /* 没变化不重复写 */
    {
        return;
    }
    last_square_fx10 = freq_x10;

    period = 10000000U / freq_x10;                   /* 1MHz / f */
    if (period < 100U)
    {
        period = 100U;
    }
    __HAL_TIM_SET_AUTORELOAD(&htim2, period - 1U);
    __HAL_TIM_SET_COMPARE(&htim2, TIM_CHANNEL_1, period / 2U);
}

/* 10-4 分析 ADC 数据：峰峰值 / 均值 / 频率 / 波形类型 */
static void Task3_Analyze(void)
{
    uint32_t i;
    uint32_t vmin = 4095U, vmax = 0U, vsum = 0U;
    uint32_t mean, amp, thr;
    uint32_t crest = 0U;
    uint32_t crossings = 0U;
    double   period_sum = 0.0;
    double   last_pos   = 0.0;
    uint8_t  armed      = 0U;
    uint32_t freq_x10;

    for (i = 0U; i < ADC_BUF_LEN; i++)
    {
        uint32_t v = adc_buf[i];
        if (v < vmin) { vmin = v; }
        if (v > vmax) { vmax = v; }
        vsum += v;
    }

    mean = vsum / ADC_BUF_LEN;
    amp  = vmax - vmin;

    /* 峰峰值 / 均值换算成 mV */
    g_sig.vpp_mv  = amp  * ADC_VREF_MV / 4095U;
    g_sig.mean_mv = mean * ADC_VREF_MV / 4095U;

    /* 频率：带迟滞的上升过零检测 + 线性插值 */
    if (amp > 100U)
    {
        thr = amp / 8U;                       /* 迟滞阈值 */

        for (i = 1U; i < ADC_BUF_LEN; i++)
        {
            uint32_t prev = adc_buf[i - 1U];
            uint32_t cur  = adc_buf[i];

            if (cur < (mean - thr))
            {
                armed = 1U;                   /* 已回到低电平，允许下一次上升沿 */
            }
            else if ((armed != 0U) && (prev <= mean) && (cur > mean))
            {
                double frac = ((double)mean - (double)prev) /
                              ((double)cur - (double)prev);
                double pos  = (double)(i - 1U) + frac;

                if (crossings > 0U)
                {
                    period_sum += (pos - last_pos);
                }
                last_pos = pos;
                crossings++;
                armed = 0U;
            }
        }
    }

    freq_x10 = 0U;
    if ((crossings >= 2U) && (period_sum > 0.0))
    {
        double freq = (double)ADC_FS_HZ * (double)(crossings - 1U) / period_sum;
        freq_x10 = (uint32_t)(freq * 10.0 + 0.5);
    }
    g_sig.freq_x10 = freq_x10;

    /* 波形类型：统计 "接近峰值" 的样本占比 */
    if (amp > 100U)
    {
        thr = (amp * 7U) / 20U;               /* 0.35×峰峰值 = 0.7×幅度 */
        for (i = 0U; i < ADC_BUF_LEN; i++)
        {
            uint32_t d = (adc_buf[i] > mean) ? (adc_buf[i] - mean)
                                             : (mean - adc_buf[i]);
            if (d > thr)
            {
                crest++;
            }
        }
        {
            uint32_t pct = crest * 100U / ADC_BUF_LEN;
            if (pct >= 85U)      { g_sig.type = SIG_SQUARE; }
            else if (pct >= 38U) { g_sig.type = SIG_SINE;   }
            else                 { g_sig.type = SIG_TRI;    }
        }
    }

    /* 输出同频同相方波 */
    if (g_sig.freq_x10 > 0U)
    {
        Square_SetFreq(g_sig.freq_x10);
    }
}

/* 10-5 把分析结果写到屏幕 t4~t7 */
static void Task3_ShowResult(void)
{
    char txt[48];
    const char *type_str;

    switch (g_sig.type)
    {
    case SIG_SQUARE: type_str = TXT_SQUARE; break;
    case SIG_TRI:    type_str = TXT_TRI;    break;
    default:         type_str = TXT_SINE;   break;
    }

    (void)snprintf(txt, sizeof(txt), "%s", type_str);
    Screen_Text(4U, txt);

    if (g_sig.freq_x10 > 0U)
    {
        (void)snprintf(txt, sizeof(txt), "%u.%u Hz",
                       (unsigned)(g_sig.freq_x10 / 10U),
                       (unsigned)(g_sig.freq_x10 % 10U));
    }
    else
    {
        (void)snprintf(txt, sizeof(txt), "-- Hz");
    }
    Screen_Text(5U, txt);

    (void)snprintf(txt, sizeof(txt), "%u.%02u V",
                   (unsigned)(g_sig.vpp_mv / 1000U),
                   (unsigned)((g_sig.vpp_mv % 1000U) / 10U));
    Screen_Text(6U, txt);

    (void)snprintf(txt, sizeof(txt), "%u.%02u V",
                   (unsigned)(g_sig.mean_mv / 1000U),
                   (unsigned)((g_sig.mean_mv % 1000U) / 10U));
    Screen_Text(7U, txt);
}

/* 10-6 在 s0 曲线上绘制约 2 个周期的波形 */
static void Task3_DrawWave(void)
{
    char     cmd[200];
    int      n;
    uint32_t per_samples, step, start, i;

    if (g_sig.freq_x10 < 100U)                 /* 没有有效频率就清屏 */
    {
        Screen_Send("cle s0,0");
        return;
    }

    per_samples = (ADC_FS_HZ * 10U) / g_sig.freq_x10;   /* 一个周期的采样点数 */
    step        = (2U * per_samples) / WAVE_POINTS;
    if (step == 0U)
    {
        step = 1U;
    }
    start = (2U * per_samples < ADC_BUF_LEN) ? (ADC_BUF_LEN - 2U * per_samples) : 0U;

    Screen_Send("cle s0,0");

    n = snprintf(cmd, sizeof(cmd), "add s0,0");
    for (i = 0U; i < WAVE_POINTS; i++)
    {
        uint32_t idx = start + i * step;
        if (idx >= ADC_BUF_LEN)
        {
            break;
        }
        n += snprintf(cmd + n, sizeof(cmd) - (size_t)n, ",%u", (unsigned)adc_buf[idx]);
        if (n > (int)sizeof(cmd) - 16)
        {
            Screen_Send(cmd);
            n = snprintf(cmd, sizeof(cmd), "add s0,0");
        }
    }
    if (n > 9)
    {
        Screen_Send(cmd);
    }
}

/* 10-7 任务3 初始化 */
static void Task3_Init(void)
{
    analysis_tick    = HAL_GetTick();
    last_square_fx10 = 0U;
    Screen_Send("cle s0,0");
    Screen_Text(4U, "--");
    Screen_Text(5U, "-- Hz");
    Screen_Text(6U, "-- V");
    Screen_Text(7U, "-- V");
}

/* 10-8 任务3 主循环：每 200ms 分析 + 刷新 */
static void Task3_Loop(uint32_t now)
{
    if ((now - analysis_tick) >= ANALYSIS_MS)
    {
        analysis_tick = now;
        Task3_Analyze();
        Task3_ShowResult();
        Task3_DrawWave();
    }
}

/* ============================================================================
 *  第 11 部分：按键分发（任务切换 + 任务内按键）
 * ==========================================================================*/
static void Key_Process(char key, uint32_t now)
{
    (void)now;

    if (key == 0)
    {
        return;
    }

    /* 任务切换 */
    if (key == '1' && g_task != 1U)
    {
        g_task = 1U;
        Buzzer_SetFreq(0U);
        Screen_ClearAll();
        Task1_Init();
        return;
    }
    if (key == '2' && g_task != 2U)
    {
        g_task = 2U;
        RGB_Set(0U, 0U, 0U);
        Screen_ClearAll();
        Task2_Init();
        return;
    }
    if (key == '3' && g_task != 3U)
    {
        g_task = 3U;
        RGB_Set(0U, 0U, 0U);
        Buzzer_SetFreq(0U);
        Screen_ClearAll();
        Task3_Init();
        return;
    }

    /* 任务内按键 */
    if (g_task == 1U)
    {
        Task1_OnKey(key);
    }
}

/* USER CODE END 0 */

/* ============================================================================
 *  第 12 部分：main
 * ==========================================================================*/
int main(void)
{
  /* USER CODE BEGIN 1 */
  char     key;
  uint8_t  rx_buf[128];
  uint16_t n;
  uint16_t i;
  /* USER CODE END 1 */

  HAL_Init();
  SystemClock_Config();

  MX_GPIO_Init();
  MX_DMA_Init();
  MX_TIM4_Init();
  MX_TIM3_Init();
  MX_USART1_UART_Init();
  MX_DAC_Init();            /* 本程序未使用 DAC，保留不影响 */
  MX_TIM6_Init();
  MX_USART2_UART_Init();
  MX_TIM2_Init();           /* 之后由 Square_Init 重新配置为 PWM+从模式 */

  /* USER CODE BEGIN 2 */

  /* ---- 11-1 输出通道初始化 ---- */
  HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_1);   /* RGB R */
  HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_2);   /* RGB G */
  HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_3);   /* RGB B */
  HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_1);   /* 蜂鸣器 */
  Buzzer_SetFreq(0U);
  RGB_Set(0U, 0U, 0U);

  /* ---- 11-2 方波输出（同频同相） ---- */
  Square_Init();

  /* ---- 11-3 ADC 采集 ---- */
  ADC1_Init_Custom();

  /* ---- 11-4 上位机串口（DMA + IDLE） ---- */
  if (uart_init() != 0)
  {
    while (1)
    {
    }
  }

  /* ---- 11-5 串口屏 ---- */
  Screen_Init();

  /* ---- 11-6 默认进入任务1 ---- */
  g_task = 1U;
  Task1_Init();

  key      = 0;
  last_key = 0;
  key_tick = 0U;
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    uint32_t now = HAL_GetTick();

    /* ---- 12-1 按键：10ms 扫描一次，按下沿触发 ---- */
    if ((now - key_tick) >= 10U)
    {
      key_tick = now;
      key = Key_Scan();

      if ((key != 0) && (key != last_key))
      {
        Key_Process(key, now);
      }
      last_key = key;
    }

    /* ---- 12-2 上位机数据：喂给乐谱解析器 ---- */
    n = uart_read(rx_buf, (uint16_t)sizeof(rx_buf));
    for (i = 0U; i < n; i++)
    {
      Task2_FeedChar((char)rx_buf[i]);
    }

    /* ---- 12-3 按当前任务调度 ---- */
    switch (g_task)
    {
    case 1U:
      Task1_Loop(now);
      break;

    case 2U:
      Task2_Loop(now);
      break;

    default:
      Task3_Loop(now);
      break;
    }
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/* ============================================================================
 *  第 13 部分：系统时钟（CubeMX 生成，勿改）
 * ==========================================================================*/
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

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

/* ============================================================================
 *  第 14 部分：错误处理
 * ==========================================================================*/
void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}

#ifdef  USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
  (void)file;
  (void)line;
}
#endif /* USE_FULL_ASSERT */
