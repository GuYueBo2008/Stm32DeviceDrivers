# Stm32DeviceDrivers

## STM32F407ZGT6 驱动

- **HC-SR04 超声波测距**　[`hcsr04.c`](F407/sensor/hcsr04/hcsr04.c) · [`hcsr04.h`](F407/sensor/hcsr04/hcsr04.h)。将 `.c` 加入工程编译，并在调用文件中 `#include "hcsr04.h"`。默认接线示例为 PE4（Trig）和 PE6（Echo，TIM9_CH2 / AF3）。

在 CubeMX 中配置 Trig 为推挽输出、初始低电平，PE6 为 TIM9_CH2（AF3）直接输入捕获，关闭内部上下拉（`GPIO_NOPULL`）。TIM9 向上计数，ARR 为 `65535`。TIM9 输入时钟为 168 MHz 时设 `PSC = 167`，得到 1 MHz 计数频率。驱动占用 TIM9 的 CH1 和 CH2，经 TI2 同时捕获 Echo 的两个边沿。

模块与 STM32 共地。3.3～5 V 是宽电压模块的 VCC 供电范围，Echo 电平以模块规格书或实测为准。3.3 V Echo 可直连 PE6。5 V Echo 也可直连这颗 MCU 的 PE6（FT），条件是 STM32 正常以 3.3 V 供电、PE6 用作数字输入并关闭内部上下拉，且 Echo 峰值不超过 5.5 V。STM32 掉电时应避免模块向 PE6 输出 5 V。若换用非 FT 引脚，5 V Echo 需先降压。[ST 数据手册 DS8626，表 7、9、14](https://www.st.com/resource/en/datasheet/stm32f407vg.pdf)

初始化 GPIO 和 TIM9 后调用 `HCSR04_Init(&sensor, &htim9, GPIOE, GPIO_PIN_4)`。主循环使用 `HCSR04_Measure(&sensor, &distance_cm)`，仅在返回 `HCSR04_OK` 时读取 `distance_cm`。两次触发至少间隔 60 ms，示例循环可使用 `HAL_Delay(100)`。
