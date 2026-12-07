/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_port.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

#if( GCC_EMULATE > 0 )
#  if WSN_PLATFORM_WINDOWS
	/* Win32 Fibers 移植层：句柄存放在 TCB 的 (PORT_STACK *) 槽位中。 */
	extern void win32_drain_pending_ticks(void);
#  else
	#include <signal.h>
	#include <ucontext.h>
	ucontext_t context;
#  endif
#endif

/**********************************************************************************
 * 填充任务栈中未使用的部分，并把栈的上下边界记录到 TCB 中
 *	运行时监控通过扫描填充模式来算出栈的高水位线。
 *
 * @param p_stk_base	:栈基地址（低地址端）
 *
 * @param stack_bytes	:栈大小（字节）
 *
 * @param p_tcb		:任务的 TCB（可以为 WSN_NULL）
 *
 * @return 无
**********************************************************************************/
#if !( ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS ) )
static WSN_VOID port_stack_paint(WSN_VOID *p_stk_base, WSN_U32 stack_bytes, WSN_TASK_TCB *p_tcb)
{
#if ( CONFIG_TASK_MONITOR > 0 )
	wsn_memset((WSN_U8 *)p_stk_base, WSN_STACK_PATTERN, stack_bytes);

	if (p_tcb != WSN_NULL) {
		p_tcb->stack_low  = (WSN_ADDR)p_stk_base;
		p_tcb->stack_high = (WSN_ADDR)p_stk_base + stack_bytes;
		p_tcb->stack_size = stack_bytes;
	}
#else
	/* 没有运行时监控：栈边界无人使用，因此跳过填充
	 * （填充只会拖慢任务创建）。 */
	(void)p_stk_base;
	(void)stack_bytes;
	(void)p_tcb;
#endif
}
#endif


#if( GCC_EMULATE > 0 )
#  if WSN_PLATFORM_WINDOWS

/** Fibers 跳板函数启动任务时需要的描述信息。 */
typedef struct WIN_FIBER_DESC
{
	WSN_TASK_CODE	p_task;
	WSN_TASK_TCB	*p_tcb;
	WSN_U32			stack_bytes;
} WIN_FIBER_DESC;

#define WIN_STACK_PAGE		0x1000u
#define WIN_PAINT_SAFETY	256u		/** 离本函数自己的栈帧这么近就不要再填充 */

/**********************************************************************************
 * 填充 Fiber 自己的栈
 *	CreateFiber 会自行分配真正的栈（本移植层忽略 p_stk_base），
 *	所以填充模式只能在 Fiber 内部写入。该函数作为 Fiber 的第一段代码
 *	运行，位于任务函数之前。
 *
 *	Windows 在 CreateFiber() 时就提交全部请求的大小；这里用 VirtualQuery()
 *	定位已提交且非警戒页的页，使填充绝不会碰到警戒页或保留（未提交）内存。
 *
 * @param p_tcb			:任务的 TCB
 *
 * @param stack_bytes	:创建时请求的栈大小
 *
 * @return 无
**********************************************************************************/
static WSN_VOID win32_stack_paint(WSN_TASK_TCB *p_tcb, WSN_U32 stack_bytes)
{
#if ( CONFIG_TASK_MONITOR > 0 )
	ULONG_PTR low = 0, high = 0, committed, paint_to;
	MEMORY_BASIC_INFORMATION mbi;
	WSN_U8 *p;

	GetCurrentThreadStackLimits(&low, &high);

	committed = (high > stack_bytes)
	            ? ((high - stack_bytes) & ~(ULONG_PTR)(WIN_STACK_PAGE - 1u))
	            : low;
	if (committed < low)
		committed = low;

	/* 逐页向上查找，直到找到已提交、可写且非警戒页的页面。 */
	while (committed < high) {
		if (VirtualQuery((LPCVOID)committed, &mbi, sizeof(mbi)) &&
		    mbi.State == MEM_COMMIT &&
		    (mbi.Protect & PAGE_GUARD) == 0 &&
		    (mbi.Protect & PAGE_READWRITE) != 0)
			break;
		committed += WIN_STACK_PAGE;
	}
	if (committed >= high)
		return;			/* 没有可以安全填充的区域 */

	/* 本函数自己的栈帧（&mbi 以上）保持不动。 */
	paint_to = (ULONG_PTR)&mbi - WIN_PAINT_SAFETY;
	if (paint_to <= committed)
		return;

	for (p = (WSN_U8 *)committed; (ULONG_PTR)p < paint_to; ++p)
		*p = WSN_STACK_PATTERN;

	if (p_tcb != WSN_NULL) {
		p_tcb->stack_low  = (WSN_ADDR)committed;
		p_tcb->stack_high = (WSN_ADDR)high;
		p_tcb->stack_size = (WSN_U32)(high - committed);
	}
#else
	/* 没有运行时监控：栈边界无人使用。 */
	(void)p_tcb;
	(void)stack_bytes;
#endif
}


/**********************************************************************************
 * Fiber 入口：先填充栈，再运行任务函数
 *
 * @param param		:WIN_FIBER_DESC *
 *
 * @return 无
**********************************************************************************/
static VOID CALLBACK win32_fiber_entry(PVOID param)
{
	WIN_FIBER_DESC *p_desc = (WIN_FIBER_DESC *)param;
	WSN_TASK_CODE p_task = p_desc->p_task;
	WSN_TASK_TCB *p_tcb = p_desc->p_tcb;

	win32_stack_paint(p_tcb, p_desc->stack_bytes);

	free(p_desc);

	p_task();

	/* 任务函数不应返回。这里把 Fiber 挂起，而不是让入口函数返回，
	 * 否则会终止整个线程。 */
	wsn_printf("! task function returned, fiber parked\r\n");
	for ( ; ; )
		Sleep(1000);
}
#  endif
#endif


/**********************************************************************************
 * 任务栈初始化
 *
 * @param p_stk_base	:栈基地址
 *
 * @param stk_size		:栈大小
 *
 * @param p_task		:任务函数指针
 *
 * @param p_tcb		:任务的 TCB，用于接收栈边界（可以为 WSN_NULL）
 *
 * @return 无
**********************************************************************************/
PORT_STACK  *port_stack_init(PORT_STACK  *p_stk_base, WSN_U16 stk_size, WSN_TASK_CODE p_task, WSN_TASK_TCB *p_tcb)
{
	WSN_U32 stack_bytes = (WSN_U32)stk_size * (WSN_U32)sizeof(PORT_STACK);

#if( GCC_EMULATE > 0 )
#  if WSN_PLATFORM_WINDOWS
	/* Win32：忽略 p_stk_base（用户提供的静态缓冲区），栈由 CreateFiber
	 * 自己管理。这里使用 stk_size * sizeof(PORT_STACK)，使最终的 Fiber
	 * 栈与调用者通过 PORT_STACK stack[stk_size] 期望的字节数一致。
	 * Fiber 从 win32_fiber_entry() 开始运行，该入口先填充 Fiber 栈，
	 * 再调用任务函数。 */
	WIN_FIBER_DESC *p_desc;
	LPVOID fiber;

	(void)p_stk_base;

	p_desc = (WIN_FIBER_DESC *)malloc(sizeof(WIN_FIBER_DESC));
	if (p_desc == WSN_NULL)
		return WSN_NULL;

	p_desc->p_task      = p_task;
	p_desc->p_tcb       = p_tcb;
	p_desc->stack_bytes = stack_bytes;

	fiber = CreateFiber((SIZE_T)stack_bytes, win32_fiber_entry, p_desc);
	if (fiber == WSN_NULL) {
		free(p_desc);
		return WSN_NULL;
	}
	return (PORT_STACK *)fiber;
#  else
	ucontext_t *stk = (ucontext_t *)malloc(sizeof(ucontext_t));
	getcontext( stk );
	stk->uc_link = 0;
	stk->uc_stack.ss_sp = p_stk_base;
	/* stk_size 是 PORT_STACK 数组的元素个数（参见 test_sleep.c 这类调用者：
	 * `PORT_STACK test_stack[N][SLEEP_TASK_STACK_SIZE]`）。
	 * Linux 的 ucontext API 要求 ss_size 以字节为单位，因此要乘上元素大小。
	 * 没有这一修正时，空闲任务只有 CONFIG_IDLE_STACK_SIZE 字节（4 KB）的
	 * 栈，会在 printf 中溢出 —— 表现为没有任何输出的段错误。
	 * 这是 wsnOS 原有的缺陷。 */
	stk->uc_stack.ss_size = (size_t)stk_size * sizeof(PORT_STACK);
	stk->uc_stack.ss_flags = 0;
	/* 任务被创建时 main() 正处在临界区（SIGALRM 被屏蔽），makecontext
	 * 会把那一刻的信号掩码带进新上下文 —— 不清掉的话每个任务一进来时钟
	 * 中断就是关着的，wsn_sleep() 永远醒不过来。 */
	sigemptyset(&stk->uc_sigmask);
	port_stack_paint(p_stk_base, stack_bytes, p_tcb);
	makecontext( stk, p_task, 0 );
	return (PORT_STACK *)stk;
#  endif
#else

    PORT_STACK *stk;

    /* 先填充：下面压入的初始上下文帧必须存活下来。 */
    port_stack_paint(p_stk_base, stack_bytes, p_tcb);

	stk  = &p_stk_base[stk_size-1];                            /* 载入栈指针                                 */
                                                 /* 各寄存器按异常自动保存时的布局压栈    */
    *(stk)    = (WSN_U32)0x01000000L;             /* xPSR                                               */
    *(--stk)  = (WSN_U32)p_task;                    /* 入口地址                                        */
    *(--stk)  = (WSN_U32)0xFFFFFFFEL;             /* R14 (LR)（初值一旦被使用就会触发故障）*/
    *(--stk)  = (WSN_U32)0x12121212L;             /* R12                                                */
    *(--stk)  = (WSN_U32)0x03030303L;             /* R3                                                 */
    *(--stk)  = (WSN_U32)0x02020202L;             /* R2                                                 */
    *(--stk)  = (WSN_U32)0x01010101L;             /* R1                                                 */
    *(--stk)  = (WSN_U32)0x00000000L;             /* R0 : 参数                                      */
                                      /* 其余寄存器保存在进程栈上         */
    *(--stk)  = (WSN_U32)0x11111111L;             /* R11                                                */
    *(--stk)  = (WSN_U32)0x10101010L;             /* R10                                                */
    *(--stk)  = (WSN_U32)0x09090909L;             /* R9                                                 */
    *(--stk)  = (WSN_U32)0x08080808L;             /* R8                                                 */
    *(--stk)  = (WSN_U32)0x07070707L;             /* R7                                                 */
    *(--stk)  = (WSN_U32)0x06060606L;             /* R6                                                 */
    *(--stk)  = (WSN_U32)0x05050505L;             /* R5                                                 */
    *(--stk)  = (WSN_U32)0x04040404L;             /* R4                                                 */

    return stk;
#endif
}

/******************************************************************
 * 返回 CPSR，并在 CPSR 中置位 IRQ 以关闭所有中断，
 * 定义在 wsn_port.h 中
 * 	由用户移植实现。
 *
 * function :	CPU_SR port_sr_save( WSN_VOID )
 *
 * @param 无
 *
 * @return type(CPU_SR):  CPSR 的值。
 * ****************************************************************/

/******************************************************************
 * 把 sr 载入 CPSR
 * 定义在 wsn_port.h 中
 * 	由用户移植实现。
 *
 * function :	 WSN_VOID port_sr_restore( CPU_SR sr )
 *
 * @param type(CPU_SR):	将被载入 CPSR 的 cpsr 值
 *
 * @return 无
 * ****************************************************************/

/**********************************************************************************
 * 关闭所有中断源，定义在 wsn_port.h 中
 * 	由用户移植实现。
 *
 * function name:	port_disable_irqs()
 *
 * @param 无
 *
 * @return 无
**********************************************************************************/

/**********************************************************************************
 * 打开所有中断源，定义在 wsn_port.h 中
 * 	由用户移植实现。
 *
 * function name:	port_enable_irqs()
 *
 * @param 无
 *
 * @return 无
**********************************************************************************/



/**********************************************************************************
 * 切换到 wsn_active_tcb->p_task_stack，定义在 wsn_port.h 中
 * 	由用户移植实现。
 * 	必须载入 wsn_active_tcb->p_task_stack。
 *
 * function name:	port_first_switch()
 *
 * @param 无
 *
 * @return 无
**********************************************************************************/



/**********************************************************************************
 * 上下文切换，定义在 wsn_port.h 中
 * 	由用户移植实现。
 * 	当前上下文保存到 wsn_highest_tcb->p_task_stack，
 * 	并且必须载入 wsn_active_tcb->p_task_stack。
 *
 * function name:	port_context_switch()
 *
 * @param 无
 *
 * @return 无
**********************************************************************************/

/**********************************************************************************
 * 中断退出时切换到最高优先级任务，定义在 wsn_port.h 中
 * 	由用户移植实现。
 *  中断返回上下文保存到 wsn_highest_tcb->p_task_stack，
 *  并把中断返回上下文改为：wsn_active_tcb->p_task_stack。
 *
 * function name:	port_int_exit_switch()
 *
 * @param 无
 *
 * @return 无
**********************************************************************************/

/**********************************************************************************
 * 中断退出到中断下半部任务，定义在 wsn_port.h 中
 * 	由用户移植实现。
 * 	中断返回上下文保存到 wsn_active_tcb->p_task_stack，
 * 	并把中断返回上下文改为：wsn_int_btm_tcb->p_task_stack。
 *
 * function name:	port_int_exit_to_btm()
 *
 * @param 无
 *
 * @return 无
**********************************************************************************/

/**********************************************************************************
 * 中断退出到任务 0，定义在 wsn_port.h 中
 * 	由用户移植实现。
 * 	中断返回上下文保存到 wsn_active_tcb->p_task_stack，
 * 	并把中断返回上下文改为：wsn_task0_tcb->p_task_stack。

 * function name:	port_int_exit_to_task0()
 *
 * @param 无
 *
 * @return 无
**********************************************************************************/

/**********************************************************************************
 * 使能系统 tick 中断，定义在 wsn_port.h 中
 * 	由用户移植实现。
 *
 * function name:	port_systick_irq_enable( WSN_U8 irq_num )
 *
 * @param[in] irq_num(WSN_U8)	:中断号（由 wsnOS 内核给出）
 *
 * @return 无
**********************************************************************************/

/**********************************************************************************
 * 关闭系统 tick 中断，定义在 wsn_port.h 中
 * 	由用户移植实现。
 *
 * function name:	port_systick_irq_disable( WSN_U8 irq_num )
 *
 * @param[in] irq_num	:中断号
 *
 * @return 无
**********************************************************************************/

/**********************************************************************************
 * 所有中断源的处理函数
 * ，定义在 wsn_port.h 中
 *
 * function name:	WSN_VOID port_irq_process( WSN_U8 irq_num )
 *
 * 若启用了中断模式，irq_num 中断的 ISR 直接调用它，且无需修改。
 * 若未启用，用户必须自行处理，而不要调用本函数。
 *
 * 本函数必须由 irq_num 中断的 ISR 调用
 *
 * @param irq_num(WSN_U8):	中断号
 *
 * @return 无
**********************************************************************************/

/**********************************************************************************
 * 打印信息，定义在 wsn_port.h 中
 * 	由用户移植实现。
 *
 * function name:	wsn_printf(const char *p_fmt, ...)
 *
 *
 * @return 无
**********************************************************************************/



#if ( CONFIG_BDD_PATTERN > 0 )
WSN_VOID port_bdd_init(WSN_VOID)
{
	os_vbus_init();		//不要删除这一行

	//------------------------------ //
	//在此处添加你的设备 bdd 初始化     //
	//------------------------------ //
//	spi_sd_bdd_init();
#if ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )
	/* Windows 模拟器扬声器：/vbus/speaker，由 waveOut 驱动。
	 * 演示程序和手表 UI 只走 BDD 路径，从不直接使用 winmm。 */
	bdd_spk_register();

	/* Windows 模拟器视频播放器：/vbus/video，由 Media Foundation 驱动
	 * （MP4 / MPEG-TS）。解码在自己的线程上运行；参见
	 * bdd/bdd_video/bdd_video.c。 */
	bdd_vid_register();

	/* Windows 模拟器显示屏：/vbus/lcd，一个窗口加上模拟的 PSRAM 区域，
	 * 该区域存放 RGB565 / ARGB8888 帧缓冲；窗口的消息循环是一个 wsnOS 任务
	 * （bdd/bdd_lcd/）。 */
	bdd_lcd_register();

	/* Windows 模拟器触摸 + 键盘：/vbus/touch，数据由 LCD 窗口的窗口过程
	 * 送入（bdd/bdd_touch/）。 */
	bdd_touch_register();

	/* Windows 模拟器人体传感器：/vbus/sensors，一个低优先级任务，
	 * 伪造心率、步数、电量、天气等数据（bdd/bdd_sensors/）。 */
	bdd_sensors_register();

	/* Windows 模拟器旋转编码器（表冠）：/vbus/encoder，滚轮转、中键按；
	 * 单击 / 连击 / 长按由驱动归纳（bdd/bdd_encoder/）。 */
	bdd_encoder_register();
#endif
}

#endif

#if( CONFIG_FATFS_MODULE > 0 )
static FATFS g_fatfs;
WSN_VOID port_fatfs_init( WSN_VOID )
{

	if( f_mount(&g_fatfs, "", 1 ) != FR_OK ) {
		wsn_printf( "! f_mount fail...\r\n" );
	}	
}
#endif


#if ( CONFIG_USER_HOOK > 0 )
WSN_VOID wsn_tick_hook( WSN_VOID ){

}
WSN_VOID wsn_idle_task_hook( WSN_VOID )
{
#if WSN_PLATFORM_WINDOWS
	/* Win32 移植层：补上定时器工作线程中排队的 systick。
	 * win32_drain_pending_ticks() 内部会阻塞在定时器回调所设置的自动重置
	 * 事件上，因此这里同时也是我们的让出点 —— 不需要额外的 Sleep。 */
	win32_drain_pending_ticks();
#endif
}
#endif


