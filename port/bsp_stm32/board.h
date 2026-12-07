#ifndef BOARD_STM32_H_
#define BOARD_STM32_H_

/*
 *  这块 STM32F103 板子的"板级"头文件：HC-05 蓝牙、按键、GPIO、SPI/SD、
 *  串口、延时。和 CPU 接口（cpu.h）分开，只有 BSP 自己的实现文件包含它，
 *  内核、LVGL、JS 这些平台无关的层永远看不到。
 *
 *  芯片型号 / 外设库由工程定义：-DUSE_STDPERIPH_DRIVER -DSTM32F10X_MD，
 *  并把 CMSIS、StdPeriph 的 include 目录加进工程。
 */

#include "usart.h"
#include "delay.h"
#include "exti.h"
#include "key.h"
#include "gpio.h"
#include "spi.h"
#include "mmc_sd.h"

#include "stm32f10x_exti.h"
#include "stm32f10x.h"

#include "cpu.h"

/* ALIENTEK / 原工程用的是短类型名；StdPeriph 只给 uint8_t。
 * 板级代码（delay/usart/mmc_sd/spi/gpio）大量使用 u8/u16/u32，这里补上。 */
typedef unsigned char   u8;
typedef unsigned short  u16;
typedef unsigned int    u32;
typedef signed char     s8;
typedef signed short    s16;
typedef signed int      s32;

/* HC-05 的 AT 模式引脚（PC8）。 */
#define HC05_INTER_AT_MODE()	GPIO_SetBits(GPIOC, GPIO_Pin_8)
#define	HC05_EXIT_AT_MODE()		GPIO_ResetBits(GPIOC, GPIO_Pin_8)

extern WSN_BOOL hc05_sent_cmd( WSN_U8 *cmd );

#endif /* BOARD_STM32_H_ */
