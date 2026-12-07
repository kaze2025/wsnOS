/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_port.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/


#ifndef WSN_PORT_H_
#define WSN_PORT_H_

#include "wsn_type.h"
#include "wsn_task.h"
#include "cpu.h"






#define wsn_printf	cpu_printf


#define port_sr_save()				cpu_sr_save()
#define port_sr_restore( sr )		cpu_sr_restore( sr )
#define port_disable_irqs()			cpu_disable_irqs()
#define	port_enable_irqs()			cpu_enable_irqs()

#define	port_first_switch()			cpu_first_switch()
#define port_context_switch()		cpu_context_switch()
#define	port_int_exit_switch()		cpu_int_exit_switch()
	
#define port_systick_irq_enable		cpu_systick_irq_enable
#define port_systick_irq_disable	cpu_systick_irq_disable

#define	port_irq_process( irq_num )	irq_process( irq_num )

/* 构建任务栈。p_tcb 是任务的控制块：移植层会把栈的上下边界写进去，
 * 并用 WSN_STACK_PATTERN 填充未使用的栈，以便运行时监控
 * 计算栈的高水位线。 */
extern PORT_STACK  *port_stack_init(PORT_STACK  *p_stk_base, WSN_U16 stk_size, WSN_TASK_CODE p_task, WSN_TASK_TCB *p_tcb);


#if 0
#if ( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )
	#define port_int_exit_to_task0()	cpu_int_exit_to_task0()
#endif


#if( CONFIG_IRQ_PATTERN > 0 )

	#if ( CONFIG_INT_BOTTOM > 0 )
		#define port_int_exit_to_btm()		cpu_int_exit_to_btm()
	#endif

#endif

#endif


#if (CONFIG_BDD_PATTERN )
extern WSN_VOID port_bdd_init(WSN_VOID);
#endif

#if( CONFIG_FATFS_MODULE > 0 )
extern WSN_VOID port_fatfs_init( WSN_VOID );
#endif



#if ( CONFIG_USER_HOOK > 0 )
	extern WSN_VOID wsn_tick_hook();
	extern WSN_VOID wsn_idle_task_hook();
#endif

#endif


