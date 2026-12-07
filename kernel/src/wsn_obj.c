/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_obj.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"


WSN_VOLATILE WSN_RUN_QUEUE		wsn_ready_queue;			/** the ready queue           */
WSN_VOLATILE WSN_U32 			wsn_tick_count;				/** system tick count         */
WSN_VOLATILE WSN_U32			wsn_task_count;				/** the created task count    */
WSN_VOLATILE WSN_U8				wsn_int_nesting;			/** interrupt nesting count   */
WSN_VOLATILE WSN_U8				wsn_sched_lock;
WSN_VOLATILE WSN_TASK_TCB		*wsn_active_tcb;			/** the running task's TCB pointer */
WSN_VOLATILE WSN_TASK_TCB		*wsn_highest_tcb;

WSN_VOLATILE WSN_TASK_TCB		wsn_idle_tcb;
WSN_VOLATILE PORT_STACK			idle_stack[CONFIG_IDLE_STACK_SIZE];

#if ( CONFIG_TASK_MONITOR > 0 )
LIST							wsn_all_task_list;
#endif

WSN_VOLATILE WSN_U8 			wsn_os_active;				/** indicate whether the OS is running or not*/


#if ( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )		/** if the signal or timer is open ,task 0 is enable */
WSN_VOLATILE WSN_U8				wsn_task0_active;			/** indicate whether the task 0 is need to start or not */
WSN_VOLATILE WSN_TASK_TCB		wsn_task0_tcb;
WSN_VOLATILE PORT_STACK			task0_stack[CONFIG_TASK0_STACK_SIZE];
#endif

#if( CONFIG_IRQ_PATTERN > 0 )
WSN_IRQ_HANDLER				systick_handler;
#endif


#if ( CONFIG_INT_BOTTOM > 0)
WSN_VOLATILE WSN_U8				wsn_int_btm_active;			/** indicate whether the interrupt half-bottom is need to start or not */
WSN_VOLATILE WSN_TASK_TCB		wsn_int_btm_tcb;
WSN_VOLATILE PORT_STACK			int_btm_stack[CONFIG_INT_BTM_STACK_SIZE];

#endif

#if( CONFIG_MEM_MANAGE > 0 )
WSN_U8 wsn_mem_base[CONFIG_MEM_SIZE];
#endif














