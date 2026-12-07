/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_sched.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"


#if ( CONFIG_TASK_MONITOR > 0 )
/**********************************************************************************
 * CPU time accounting for the runtime monitor
 *	called just before wsn_active_tcb changes, with the task that is about
 *	to run (WSN_NULL when the caller does not know it).
 *
 *	wsn_get_msec() is the wall clock on the simulator and the tick-derived
 *	time on an MCU, so the accounting works on every port.
 *
 * @param p_next	:the TCB which is going to run
 *
 * @return none
**********************************************************************************/
WSN_VOID task_runtime_switch( WSN_TASK_TCB *p_next )
{
	WSN_TASK_TCB *p_cur = (WSN_TASK_TCB *)wsn_active_tcb;
	WSN_U32 now = wsn_get_msec();

	if( p_cur != WSN_NULL ) {
		p_cur->run_ms += now - p_cur->switch_ms;
		p_cur->switch_ms = now;
	}
	if( p_next != WSN_NULL )
		p_next->switch_ms = now;
}
#endif


/**********************************************************************************
 * the task scheduler
 * 	never called in the interrupt or the schedule is lock
 *
 * @param none
 *
 * @return the err status
 *		WSN_ERR_SCHED_DISABLE		： schedule is disable
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_task_sched( WSN_VOID )
{
	WSN_ERR_NO err;
	CPU_SR_ALLOC();

	CPU_ENTER_CRITICAL();
	err = wsn_task_sched_locked();
	CPU_EXIT_CRITICAL();

	return err;
}


/**********************************************************************************
 * the scheduler proper
 *	the caller must already have interrupts masked: WSN_EXIT_CRITICAL() and
 *	WSN_SCHED_UNLOCK() call this from inside a masked window, so the usual
 *	save/restore pair would only be a redundant second mask/unmask.
 *
 * @param none
 *
 * @return the err status
 *		WSN_ERR_SCHED_DISABLE		： schedule is disable
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_task_sched_locked( WSN_VOID )
{
	WSN_TASK_TCB *p_tcb;

	if( wsn_os_active != WSN_OS_RUNNING ||  wsn_int_nesting || wsn_sched_lock  )
		return WSN_ERR_SCHED_DISABLE;

	#if( CONFIG_INT_BOTTOM > 0 )
		if( wsn_int_btm_active ) {
			p_tcb = &wsn_int_btm_tcb;
		}else
	#endif
	#if( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )
		if( wsn_task0_active ) {
			p_tcb = &wsn_task0_tcb;
		}else
	#endif
		{
			p_tcb = get_highest_tcb();
		}


	if( p_tcb == wsn_active_tcb )
		return WSN_ERR_NON;

	#if ( CONFIG_TASK_MONITOR > 0 )
	task_runtime_switch( p_tcb );
	#endif

	wsn_highest_tcb = wsn_active_tcb;
	wsn_active_tcb = p_tcb;
	port_context_switch();

	return WSN_ERR_NON;

}


#if ( WSN_DEBUG_CRITICAL > 0 )
/**********************************************************************************
 * report an unbalanced critical section (only built when WSN_DEBUG_CRITICAL > 0)
 *
 * @param what	:what went wrong
 * @param file	:source file of the offending macro
 * @param line	:source line of the offending macro
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_critical_assert( const char *what, const char *file, WSN_U32 line )
{
	wsn_printf( "! wsnOS critical: %s (%s:%d)\r\n", what, file, (int)line );
}
#endif

WSN_VOID wsn_int_exit( WSN_VOID )
{
	WSN_TASK_TCB *p_tcb;

	if( wsn_os_active != WSN_OS_RUNNING || wsn_int_nesting || wsn_sched_lock )
		return;
	
	#if( CONFIG_INT_BOTTOM > 0 )
		if( wsn_int_btm_active ) {
			p_tcb = &wsn_int_btm_tcb;
		}else 
	#endif
	#if( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )	
		if( wsn_task0_active ) {
			p_tcb = &wsn_task0_tcb;
		}else
	#endif
		{
			p_tcb = get_highest_tcb();
		}

	if( p_tcb == wsn_active_tcb )
		return;
	
	#if ( CONFIG_TASK_MONITOR > 0 )
	task_runtime_switch( p_tcb );
	#endif

	wsn_highest_tcb = wsn_active_tcb;
	wsn_active_tcb = p_tcb;
	port_int_exit_switch();

}





