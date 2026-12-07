/****************************************************************************************************
 *  wsnOS - Windows 移植层（MinGW-w64）
 *
 *  File: cpu.h
 *
 *  接口与 port/bsp_linux/cpu.h 保持一致，但实现改用 Win32 Fibers
 *  （替代 ucontext_t）和 CreateTimerQueueTimer
 *  （替代 setitimer + SIGALRM）。
 ****************************************************************************************************/

#ifndef CPU_H_
#define CPU_H_

#include "wsn_internal.h"
#include "win_log.h"

#define OS_MSEC_PER_SYSTICK         1UL
#define SEC2TICKS(seconds)          ((seconds) * 1000UL / OS_MSEC_PER_SYSTICK)
#define MSEC2TICKS(milliseconds)    ((milliseconds) / OS_MSEC_PER_SYSTICK)
#define TICKS2MSEC(ticks)           ((ticks) * OS_MSEC_PER_SYSTICK)


/* 每次 cpu_printf()/wsn_printf() 调用都会经过 win_log_printf()，
 * 它会把文本同时输出到 stdout（控制台 / 测试脚本）和屏幕上的
 * 日志窗口（port/bsp_win32/win_log.c）。 */
#define cpu_printf  win_log_printf

extern CPU_SR   cpu_sr_save(void);
extern void     cpu_sr_restore(CPU_SR sr);
extern void     cpu_first_switch(void);
extern void     cpu_context_switch(void);
extern void     cpu_enable_irqs(void);
extern void     cpu_disable_irqs(void);
#define cpu_int_exit_switch()       cpu_context_switch()

extern void bsp_init(void);
extern void cpu_systick_irq_enable(unsigned char irq_num);
extern void cpu_systick_irq_disable(unsigned char irq_num);

#if (CONFIG_IRQ_PATTERN > 0)
extern void irq_enable(unsigned char irq_num);
extern void irq_disable(unsigned char irq_num);
#endif

#endif /* CPU_H_ */
