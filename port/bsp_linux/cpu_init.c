/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: cpu_init.c
*
*  QQ : 493578882
*
* 描述：
* ============
*  Linux（GCC 模拟）移植层：用 SIGALRM 当时钟中断，用 ucontext 做任务上下文。
*
*    SysTick_Handler      1 ms 的 ITIMER_REAL 信号 -> systick_process()
*    cpu_sr_save/restore  屏蔽 / 放行 SIGALRM（这就是“关中断”）
*    cpu_first_switch     第一次切入 wsn_active_tcb（setcontext）
*    cpu_context_switch   swapcontext(最高优先级, 当前)
*
*  任务栈由调用方提供（port_stack_init() 的 Linux 分支把静态数组当
*  uc_stack.ss_sp），所以栈的高水位线测量与 MCU 上一致。
****************************************************************************************************/

#include "cpu.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <ucontext.h>

#define handle_error(msg) \
	do { perror(msg); exit(EXIT_FAILURE); } while (0)

static CPU_SR irqs_enable_flag = 0;
static int    handler_ready    = 0;

static void sigset_alrm(sigset_t *set)
{
	sigemptyset(set);
	sigaddset(set, SIGALRM);
}

void SysTick_Handler(void)
{
	CPU_SR_ALLOC();

	WSN_ENTER_INTERRUPT();

#if( CONFIG_IRQ_PATTERN > 0 )
	port_irq_process( SYSTICK_IRQ );
#else
	systick_process( WSN_NULL, (WSN_VOID *)WSN_NULL);
#endif

	WSN_EXIT_INTERRUPT();
}

/* SIGALRM 的处理函数必须是 void(int)；转一手再进 SysTick_Handler。 */
static void sigtick(int sig)
{
	(void)sig;
	SysTick_Handler();
}

void timer_init(void)
{
	struct itimerval t;

	if( !handler_ready ) {
		struct sigaction sa;

		memset(&sa, 0, sizeof(sa));
		sa.sa_handler = sigtick;
		sigset_alrm(&sa.sa_mask);
		sa.sa_flags = SA_RESTART;
		if( sigaction(SIGALRM, &sa, NULL) < 0 ) {
			handle_error("sigaction");
		}
		handler_ready = 1;
	}

	t.it_interval.tv_usec = (OS_MSEC_PER_SYSTICK % 1000u) * 1000u;
	t.it_interval.tv_sec  = OS_MSEC_PER_SYSTICK / 1000u;
	t.it_value.tv_usec    = t.it_interval.tv_usec;
	t.it_value.tv_sec     = t.it_interval.tv_sec;

	if( setitimer(ITIMER_REAL, &t, NULL) < 0 ) {
		perror("setitimer");
	}
	irqs_enable_flag = 1;
}

void timer_uninit(void)
{
	struct itimerval t;

	memset(&t, 0, sizeof(t));
	if( setitimer(ITIMER_REAL, &t, NULL) < 0 ) {
		perror("setitimer");
	}
	irqs_enable_flag = 0;
}

/* “关中断”：屏蔽 SIGALRM；返回调用前是否开着（1 = 开着）。 */
CPU_SR cpu_sr_save(void)
{
	sigset_t set, old;

	sigset_alrm(&set);
	sigprocmask(SIG_BLOCK, &set, &old);
	return sigismember(&old, SIGALRM) == 1 ? 0 : 1;
}

/* “恢复中断”：调用前开着就放行，否则保持屏蔽。 */
void cpu_sr_restore(CPU_SR sr)
{
	if( sr != 0 ) {
		sigset_t set;

		sigset_alrm(&set);
		sigprocmask(SIG_UNBLOCK, &set, NULL);
	}
}

void cpu_first_switch(void)
{
	sigset_t set;

	/* main() 是在 CPU_ENTER_CRITICAL()（= 屏蔽 SIGALRM）里调到这里的，
	 * 而它离开 main 的临界区那一步永远不会再执行（setcontext 不返回）。
	 * 所以第一次切换前必须把时钟中断放行，否则系统起来后一个 tick 也没有。 */
	sigset_alrm(&set);
	sigprocmask(SIG_UNBLOCK, &set, NULL);

	if( setcontext((ucontext_t *)wsn_active_tcb->p_task_stack) == -1 ) {
		handle_error("setcontext");
	}
}

void cpu_context_switch(void)
{
	if( swapcontext((ucontext_t *)wsn_highest_tcb->p_task_stack,
	                (ucontext_t *)wsn_active_tcb->p_task_stack) == -1 ) {
		handle_error("swapcontext");
	}
}

void cpu_enable_irqs(void)
{
	sigset_t set;

	sigset_alrm(&set);
	sigprocmask(SIG_UNBLOCK, &set, NULL);
	irqs_enable_flag = 1;
}

void cpu_disable_irqs(void)
{
	sigset_t set;

	sigset_alrm(&set);
	sigprocmask(SIG_BLOCK, &set, NULL);
	irqs_enable_flag = 0;
}

void bsp_init(void)
{
}

void cpu_systick_irq_enable(unsigned char irq_num)
{
	(void)irq_num;
	timer_init();
}

void cpu_systick_irq_disable(unsigned char irq_num)
{
	(void)irq_num;
	timer_uninit();
}

#if( CONFIG_IRQ_PATTERN > 0 )
void irq_enable(unsigned char irq_num)
{
	(void)irq_num;
	/* Linux 模拟器没有真实的按键 / 串口中断源。 */
}

void irq_disable(unsigned char irq_num)
{
	(void)irq_num;
}
#endif
