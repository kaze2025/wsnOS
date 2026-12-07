/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_tick.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

static LIST wsn_tick_queue[CONFIG_TICK_LIST_NUM];


/**********************************************************************************
 * the tick list initialization
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID tick_list_init( WSN_VOID )
{
	int i = 0;

	wsn_tick_count = 0;

	for( i = 0; i < CONFIG_TICK_LIST_NUM; i++ ){
		list_init( &wsn_tick_queue[i] );
	}

}


/**********************************************************************************
 * remove a task's TCB from the tick list
 *
 * @param p_tcb		:the TCB pointer which will be remove
 *
 * @return none
**********************************************************************************/
WSN_VOID tick_list_remove( WSN_TASK_TCB *p_tcb )
{
	list_remove( &p_tcb->tick_list );
}


/**********************************************************************************
 * insert a task's TCB to the tick list
 *
 * @param p_tcb		:the TCB pointer which will be inserted
 *
 * @param time		:the system tick count
 *
 * @return none
**********************************************************************************/
WSN_VOID tick_list_insert( WSN_TASK_TCB *p_tcb, WSN_U32 time )
{
	LIST *list_head, *q;

	WSN_U32 tmr;

	if( time == 0 || time == ~0 )
		return;

	p_tcb->tick_match = wsn_tick_count + time;

	tmr = p_tcb->tick_match;

	list_head = &wsn_tick_queue[ tmr % CONFIG_TICK_LIST_NUM ];

	q = list_head->next;

	while( q != list_head ) {

		if( list_entry( q, WSN_TASK_TCB, tick_list )->tick_match >= tmr )
			break;

		q = q->next;
	}

	list_insert( q, &p_tcb->tick_list, 0 );
}


/**********************************************************************************
 * up date the tick list
 *	never call the task scheduler, it will wake up all the timeout tasks,
 *	but it isn't change the block_type because it will indicate whether
 *	the task is time out when task is running again.
 *	called by systick_process()
 *
 * @param none
 *
 * @return the err status
 * 		WSN_ERR_NEED_IN_BTM 		： need called in interrupt bottom half
 * 		WSN_ERR_NEED_IN_ISR    		： need called in interrupt upper half
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
static WSN_ERR_NO tick_list_update( WSN_VOID )
{
	LIST *list_head, *q;
	WSN_TASK_TCB *p_tcb;
	CPU_SR_ALLOC();
	
	#if( CONFIG_INT_BOTTOM > 0 )
		if( wsn_int_nesting == 0 && wsn_int_btm_active == 0 )
			return WSN_ERR_NEED_IN_BTM;
	#else
		if( wsn_int_nesting == 0 )
			return WSN_ERR_NEED_IN_ISR;
	#endif

	CPU_ENTER_CRITICAL();

	++wsn_tick_count;

	list_head = &wsn_tick_queue[ wsn_tick_count % CONFIG_TICK_LIST_NUM ];


	q = list_head->next;

	while( q != list_head ) {

		p_tcb = list_entry( q, WSN_TASK_TCB, tick_list );

		if( p_tcb->tick_match == wsn_tick_count ) {
			q = q->next;
			p_tcb->current_status = WSN_READY;
			tick_list_remove( p_tcb );
			list_remove( &p_tcb->tcb_list );
			add_ready_task( p_tcb );
			continue;
		}
		else if ( p_tcb->tick_match > wsn_tick_count ) {

			break;
		}
		q = q->next;
	}


	CPU_EXIT_CRITICAL();

	return WSN_ERR_NON;
}

/**********************************************************************************
 * the sleep function
 *
 * @param dly	: sleep time ( system tick )
 *
 * @return the err status
 *		WSN_ERR_NOT_CALLED_IN_ISR	： not called in the interrupt.
 *		WSN_ERR_SCHED_DISABLE		： schedule is disable
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_sleep( WSN_U32 dly )
{
	CPU_SR_ALLOC();

	if( wsn_sched_lock )
		return WSN_ERR_SCHED_DISABLE;

	if( wsn_int_nesting )
		return WSN_ERR_NOT_CALLED_IN_ISR;
	
	CPU_ENTER_CRITICAL();

	if( dly ) {
		wsn_active_tcb->current_status = WSN_SLEEP;
		remove_ready_task( wsn_active_tcb );
		tick_list_insert( wsn_active_tcb, dly );
	}
	else {		/** if dly=0, task will be move to current list's tail */
		move_to_ready_list_end( wsn_active_tcb );
	}


	CPU_EXIT_CRITICAL();

	return  wsn_task_sched();



}

#if ( CONFIG_ROUND_ROBIN > 0 )
/**********************************************************************************
 * update the time slice
 *	 called by systick_process()
 *
 * @param none
 *
 * @return none
**********************************************************************************/
static WSN_VOID time_slice_update( WSN_VOID )
{
	WSN_TASK_TCB *p_tcb;

	CPU_SR_ALLOC();

	#if( CONFIG_INT_BOTTOM > 0 )
		if( wsn_int_nesting == 0 && wsn_int_btm_active == 0 )
			return;
	#else
		if( wsn_int_nesting == 0 )
			return;
	#endif

	CPU_ENTER_CRITICAL();


	p_tcb = get_highest_tcb();

	/** if only one task in the same priority, don't update time slice */
	if( p_tcb->tcb_list.next->next ==  &p_tcb->tcb_list ) {
		
		CPU_EXIT_CRITICAL();
		return;
	}
		
	if( --p_tcb->time_slice == 0 ) {

		p_tcb->time_slice = p_tcb->time_init;
		list_remove( &p_tcb->tcb_list );
		add_ready_task( p_tcb );
	}

	CPU_EXIT_CRITICAL();
	return;

}
#endif

/**********************************************************************************
 * system tick process
 *	 if enable interrupt bottom half , called by system tick interrupt bottom half,
 *	 otherwise called by system tick interrupt.
 *
 * @param irq_num	:interrupt number ( use in interrupt pattern )
 *
 * @param arg		:user argument pointer
 *
 * @return none
**********************************************************************************/
WSN_VOID systick_process( WSN_U8 irq_num, WSN_VOID *arg )
{

	#if( CONFIG_USER_HOOK > 0 )
	wsn_tick_hook();
	#endif

	tick_list_update();

	#if( CONFIG_ROUND_ROBIN > 0 )
	time_slice_update();
	#endif

	#if( CONFIG_TIMER > 0 )
	wsn_timer_update();
	#endif
}



