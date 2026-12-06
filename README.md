# Stm32DeviceDrivers

## STM32F407ZGT6 驱动

- **HC-SR04 超声波测距**　[`hcsr04.c`](F407/sensor/hcsr04/hcsr04.c) · [`hcsr04.h`](F407/sensor/hcsr04/hcsr04.h)。将 `.c` 加入工程编译，并在调用文件中 `#include "hcsr04.h"`。默认接线示例为 PE4（Trig）和 PE6（Echo，TIM9_CH2 / AF3）。

在 CubeMX 中配置 Trig 为推挽输出、初始低电平，TIM9_CH2 为直接输入捕获、向上计数、ARR 为 `65535`。TIM9 输入时钟为 168 MHz 时设 `PSC = 167`，得到 1 MHz 计数频率。驱动占用 TIM9 的 CH1 和 CH2，经 TI2 同时捕获 Echo 的两个边沿。Echo 为 5 V 时先转换至 3.3 V，模块与 STM32 共地。

初始化 GPIO 和 TIM9 后调用 `HCSR04_Init(&sensor, &htim9, GPIOE, GPIO_PIN_4)`。主循环使用 `HCSR04_Measure(&sensor, &distance_cm)`，仅在返回 `HCSR04_OK` 时读取 `distance_cm`。两次触发至少间隔 60 ms，示例循环可使用 `HAL_Delay(100)`。
