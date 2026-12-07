/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_task.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"


/**********************************************************************************
 * create a task
 *
 * @param p_task_tcb		:the task's TCB pointer
 *
 * @param p_task_code		:the task code function
 *
 * @param task_prio			:the task priority
 *
 * @param p_task_stack_base	:the task stack base address
 *
 * @param task_stack_size	:the task stack size
 *
 * @param time_slice		:if enable the round-robin, time_slice is the task time slice
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_task_create( WSN_TASK_TCB *p_task_tcb, WSN_U8 *name, WSN_TASK_CODE p_task_code, WSN_U32 task_prio, PORT_STACK *p_task_stack_base, WSN_U16 task_stack_size, WSN_U16 time_slice )
{
	if( p_task_tcb == WSN_NULL ||\
		p_task_code == WSN_NULL ||\
		p_task_stack_base == WSN_NULL ||\
		task_prio >= CONFIG_TASK_PRIORITY_MAX ||\
		task_prio == 0 \
		)
		return WSN_ERR_PARAM;

	return task_create( p_task_tcb, name, p_task_code, task_prio, p_task_stack_base, task_stack_size, time_slice );
}

/**********************************************************************************
 * create the idle task
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_ERR_NO idle_task_create( WSN_VOID )
{
	return task_create( &wsn_idle_tcb, (WSN_U8 *)"idle", wsn_idle_task, CONFIG_TASK_PRIORITY_MAX, (WSN_VOID *)idle_stack, CONFIG_IDLE_STACK_SIZE, WSN_NULL );
}

#if ( CONFIG_TASK_MONITOR > 0 )
/**********************************************************************************
 * initialize the all-task registry
 *	must be called before the first task is created (wsn_os_init does it).
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID task_registry_init( WSN_VOID )
{
	list_init( &wsn_all_task_list );
}
#endif


#if ( CONFIG_ROUND_ROBIN > 0 )
WSN_VOID task_insert_by_slice( LIST *list_head, WSN_TASK_TCB *p_tcp )
{
	LIST *q = list_head->next;

	while( q != list_head ) {

		if( list_entry( q, WSN_TASK_TCB, tcb_list )->time_slice > p_tcp->time_slice )
			break;
		q = q->next;
	}
	list_insert( q, &p_tcp->tcb_list, 0 );
}
#endif

#if ( CONFIG_MUTEX > 0 )

WSN_ERR_NO change_task_priority_no_sched( WSN_TASK_TCB *p_tcb, WSN_U32 new_prio )
{
	switch( p_tcb->current_status ) {

		case WSN_READY:

			remove_ready_task( p_tcb );
			p_tcb->priority = new_prio;
			add_ready_task( p_tcb );

			break;
		case WSN_BLOCK:
		case WSN_BLOCK_TIMEOUT:

			p_tcb->priority = new_prio;

			break;
		case WSN_BLOCK_PEND:
		case WSN_BLOCK_TIMEOUT_PEND:

			break;
		default:
			return WSN_ERR_TASK_STATE;

	}

	return WSN_ERR_NON;
}
#endif

#if( CONFIG_TASK_PRIORITY_CHANGE > 0 )

WSN_ERR_NO change_task_priority( WSN_TASK_TCB *p_tcb, WSN_U32 new_prio )
{
	switch( p_tcb->current_status ) {

		case WSN_READY:

			remove_ready_task( p_tcb );
			p_tcb->priority = new_prio;
			add_ready_task( p_tcb );
			wsn_task_sched();

			break;
		case WSN_BLOCK:
		case WSN_BLOCK_TIMEOUT:

			p_tcb->priority = new_prio;

			break;
		case WSN_BLOCK_PEND:
		case WSN_BLOCK_TIMEOUT_PEND:

			break;
		default:
			return WSN_ERR_TASK_STATE;

	}
	return WSN_ERR_NON;
}




#endif


WSN_VOID add_ready_task( WSN_TASK_TCB *p_task_tcb )
{

	WSN_U32 prio = p_task_tcb->priority;

	LIST *list_head = &wsn_ready_queue.ready_tast_list[prio];

	list_insert( list_head, &p_task_tcb->tcb_list, 0 );

	bit_set( wsn_ready_queue.bitmap, prio );

	/** up date the highest priority */
	if( prio < wsn_ready_queue.highest_priority )
		wsn_ready_queue.highest_priority = prio;

}

WSN_VOID remove_ready_task( WSN_TASK_TCB *p_task_tcb)
{

	WSN_U32 prio = p_task_tcb->priority;
	LIST *list_head = &wsn_ready_queue.ready_tast_list[prio];

	list_remove( &p_task_tcb->tcb_list );

	if( !is_list_empty(list_head) )
		return;

	bit_clr( wsn_ready_queue.bitmap, prio );

	if( prio != wsn_ready_queue.highest_priority )
		return;

	wsn_ready_queue.highest_priority = prio + bit_search_first_one( wsn_ready_queue.bitmap, prio, CONFIG_TASK_PRIORITY_MAX - prio + 1 );

}

WSN_VOID move_to_ready_list_end( WSN_TASK_TCB *p_tcb )
{
	LIST *head = &wsn_ready_queue.ready_tast_list[p_tcb->priority];

	list_remove( &p_tcb->tcb_list );
	list_insert( head, &p_tcb->tcb_list, 0 );
}

WSN_TASK_TCB *get_active_tcb( WSN_VOID )
{
	return wsn_active_tcb;
}


WSN_TASK_TCB *get_highest_tcb( WSN_VOID )
{
	LIST *node = wsn_ready_queue.ready_tast_list[wsn_ready_queue.highest_priority].next;
	return list_entry( node, WSN_TASK_TCB, tcb_list );
}


WSN_ERR_NO task_create( WSN_TASK_TCB *p_task_tcb, WSN_U8 *name, WSN_TASK_CODE p_task_code, WSN_U32 task_prio, PORT_STACK *p_task_stack_base, WSN_U16 task_stack_size, WSN_U16 time_slice )
{
	CPU_SR_ALLOC();

	WSN_ENTER_CRITICAL();

	wsn_memset( (WSN_U8 *)p_task_tcb, 0 , wsn_sizeof(WSN_TASK_TCB) );

	p_task_tcb->p_task_stack = port_stack_init(p_task_stack_base, task_stack_size, p_task_code, p_task_tcb );

	p_task_tcb->task_id = wsn_task_count++;

	p_task_tcb->name = name;

	#if ( CONFIG_TASK_MONITOR > 0 )
	/** hook the TCB into the all-task registry the monitor walks */
	if( wsn_all_task_list.next == WSN_NULL )
		list_init( &wsn_all_task_list );
	list_init( &p_task_tcb->task_list );
	list_insert( &wsn_all_task_list, &p_task_tcb->task_list, 0 );
	#endif

	p_task_tcb->priority = task_prio;

	p_task_tcb->current_status = WSN_READY;

	p_task_tcb->block_type = BLOCK_NON;

	p_task_tcb->tick_list.next = &p_task_tcb->tick_list;

	p_task_tcb->tick_list.previous = &p_task_tcb->tick_list;

	if( task_prio == ~0 || task_prio == 0 ) {	// if the task is the interrupt bottom half or task 0, don't add to any list 
		
		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}

	#if ( CONFIG_ROUND_ROBIN > 0 )
	p_task_tcb->time_slice = time_slice == WSN_NULL ? CONFIG_SLICE_TIMES_DEF : time_slice;
	p_task_tcb->time_init = p_task_tcb->time_slice;
	#endif

	#if ( CONFIG_EVENT_FLAGS > 0 )
	p_task_tcb->eflags_option = 0;
	p_task_tcb->block_eflags = 0;
	#endif

	#if ( CONFIG_MSG_QUEUE > 0 )
	p_task_tcb->msg = WSN_NULL;
	p_task_tcb->msg_size = 0;
	#endif

	#if ( CONFIG_MUTEX > 0 )
	p_task_tcb->mtx_list = WSN_NULL;
	p_task_tcb->bpriority = task_prio;
	#endif

	add_ready_task( p_task_tcb );
	
	WSN_EXIT_CRITICAL();

	return WSN_ERR_NON;
}


