/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_obj.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#ifndef WSN_OBJ_H_
#define WSN_OBJ_H_

#include "wsn_type.h"
#include "wsn_irq.h"




extern WSN_VOLATILE WSN_RUN_QUEUE		wsn_ready_queue;
extern WSN_VOLATILE WSN_U32 			wsn_tick_count;
extern WSN_VOLATILE WSN_U32				wsn_task_count;
extern WSN_VOLATILE WSN_U8				wsn_int_nesting;
extern WSN_VOLATILE WSN_U8				wsn_sched_lock;
extern WSN_VOLATILE WSN_TASK_TCB		*wsn_active_tcb;
extern WSN_VOLATILE WSN_TASK_TCB		*wsn_highest_tcb;

extern WSN_VOLATILE WSN_TASK_TCB		wsn_idle_tcb;
extern WSN_VOLATILE PORT_STACK			idle_stack[CONFIG_IDLE_STACK_SIZE];

#if ( CONFIG_TASK_MONITOR > 0 )
/** every TCB ever created, hooked together through WSN_TASK_TCB.task_list */
extern LIST								wsn_all_task_list;
#endif

extern WSN_VOLATILE WSN_U8 				wsn_os_active;


#if( CONFIG_IRQ_PATTERN > 0 )
extern WSN_IRQ_HANDLER					systick_handler;
#endif


#if ( CONFIG_INT_BOTTOM > 0)
extern WSN_VOLATILE WSN_TASK_TCB		wsn_int_btm_tcb;
extern WSN_VOLATILE PORT_STACK			int_btm_stack[CONFIG_INT_BTM_STACK_SIZE];
extern WSN_VOLATILE WSN_U8				wsn_int_btm_active;
#endif

#if ( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )
extern WSN_VOLATILE WSN_U8				wsn_task0_active;
extern WSN_VOLATILE WSN_TASK_TCB		wsn_task0_tcb;
extern WSN_VOLATILE  PORT_STACK			task0_stack[CONFIG_TASK0_STACK_SIZE];
#endif


#if( CONFIG_MEM_MANAGE > 0 )
extern WSN_U8 wsn_mem_base[CONFIG_MEM_SIZE];
#endif


#endif /* WSN_OBJ_H_ */
