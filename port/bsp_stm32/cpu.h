#ifndef CPU_H_
#define CPU_H_

/*
 *  Cortex-M3（STM32F10x）的 **CPU 接口**。
 *
 *  和 bsp_linux/cpu.h 一一对应：port/wsn_port.h 只从这里取
 *
 *      OS_MSEC_PER_SYSTICK / SEC2TICKS / MSEC2TICKS / TICKS2MSEC
 *      cpu_sr_save / restore / first_switch / context_switch
 *      cpu_enable_irqs / disable_irqs / int_exit_switch
 *      bsp_init / cpu_systick_irq_enable / disable
 *      irq_enable / irq_disable（CONFIG_IRQ_PATTERN）
 *
 *  所以这个头文件**不再包含任何芯片 / 板级头文件**：内核和其它移植层
 *  都能在没有 STM32 库的情况下编译。板子相关的东西（HC-05、按键、SD、
 *  串口）在 board.h 里，只有 BSP 自己的 .c 才包含它。
 *
 *  实现：cpu_init.c（C 侧）+ os_cpu_a.asm（Keil）/ os_cpu_a.S（GCC）。
 */

#include "wsn_internal.h"

#include <stdio.h>

#define	OS_MSEC_PER_SYSTICK			1UL		/* 两次 tick 之间的毫秒数 */
#define	SEC2TICKS( seconds )		( seconds * 1000UL / OS_MSEC_PER_SYSTICK )
#define	MSEC2TICKS( milliseconds )	( milliseconds / OS_MSEC_PER_SYSTICK )
#define	TICKS2MSEC( ticks )			( ticks * OS_MSEC_PER_SYSTICK )

/* 控制台走 USART 的 printf 重定向（SYSTEM/usart.c）。 */
#define	cpu_printf 	printf

/* CPU_SR 由 kernel/inc/wsn_type.h 统一定义（32 位目标上就是 unsigned int），
 * 这里不要再 typedef 一次：C99 下重复 typedef 是错误。 */

/*******************declaration in cpu.S / os_cpu_a.asm*******************/
extern CPU_SR 	cpu_sr_save( void );
extern void 	cpu_sr_restore( CPU_SR sr );
extern void 	cpu_first_switch( void );
extern void 	cpu_context_switch( void );

#if defined( __GNUC__ )
#define			cpu_enable_irqs()			__asm__ volatile ( "cpsie i" ::: "memory" )
#define			cpu_disable_irqs()			__asm__ volatile ( "cpsid i" ::: "memory" )
#else
#define			cpu_enable_irqs()			__asm("CPSIE   I")
#define			cpu_disable_irqs()			__asm("CPSID   I")
#endif

#define			cpu_int_exit_switch()		cpu_context_switch()

/******************declaration in cpu_init.c*****************/
extern void bsp_init( void );
extern void cpu_systick_irq_enable( unsigned char irq_num );
extern void cpu_systick_irq_disable( unsigned char irq_num );

#if( CONFIG_IRQ_PATTERN > 0 )
extern void irq_enable( unsigned char irq_num );
extern void irq_disable( unsigned char irq_num );
#endif

#endif /* CPU_H_ */
