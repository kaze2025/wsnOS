/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_task_0.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

#if( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )


/**********************************************************************************
 * os task 0 initialization
 * 	called by wsn_os_init().
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID os_task0_init( WSN_VOID )
{
	wsn_task0_active = 0;
	task_create( &wsn_task0_tcb, (WSN_U8 *)"task0", wsn_task0_task, 0, task0_stack, CONFIG_TASK0_STACK_SIZE, WSN_NULL );
}


/**********************************************************************************
 * os task 0 task
 * 	called by os_task0_init().
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_task0_task( WSN_VOID )
{
	WSN_TASK_TCB *p_tcb;

	CPU_SR_ALLOC();

	while(1) {

//		wsn_printf("task0 is running.\r\n");

		CPU_ENTER_CRITICAL();

		while( wsn_task0_active  ) {
			
			#if( CONFIG_ASYNC_SIGNAL > 0 )

			if( wsn_task0_active & TASK0_ACTIVE_SIGNAL ) {

				CPU_EXIT_CRITICAL();

				wsn_signal_process();
				
				CPU_ENTER_CRITICAL();
				wsn_task0_active &= ~TASK0_ACTIVE_SIGNAL;
			}

			#endif

			#if( CONFIG_TIMER > 0 )

			if( wsn_task0_active & TASK0_ACTIVE_TIMER ) {
				
				CPU_EXIT_CRITICAL();

				wsn_timer_process();
				
				CPU_ENTER_CRITICAL();
				wsn_task0_active &= ~TASK0_ACTIVE_TIMER;
			}

			#endif
		}

		p_tcb = get_highest_tcb();

		#if( CONFIG_INT_BOTTOM > 0 )

		if( wsn_int_btm_active ) {
			p_tcb = ( WSN_TASK_TCB * )&wsn_int_btm_tcb;
		}
		#endif

		#if ( CONFIG_TASK_MONITOR > 0 )
		task_runtime_switch( p_tcb );
		#endif

		wsn_highest_tcb  = wsn_active_tcb;
		wsn_active_tcb = p_tcb;
		port_context_switch();

		CPU_EXIT_CRITICAL();	
		
	}
}

#endif


