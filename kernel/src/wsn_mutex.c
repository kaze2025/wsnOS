/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_mutex.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

#if( CONFIG_MUTEX > 0 )

static WSN_VOID mutex_put( WSN_TASK_TCB *p_tcb, WSN_MUTEX *p_mutex );
#if( CONFIG_OBJ_DELETE > 0 )
static WSN_ERR_NO mutex_delete( WSN_MUTEX *p_mutex );
#endif


/**********************************************************************************
 * initialize a mutex
 *
 * @param p_mutex		:the mutex instance pointer which will be initialize
 *
 * @param policy		:the mutex policy.
 * 						MUTEX_INHERIT_POLICY	:priority inheritance ( default )
 * 						MUTEX_CEILING_POLICY	:priority ceiling
 * 						MUTEX_NONE_POLICY		:not use any policy
 *
 * @param ceiling_prio	:if policy is MUTEX_CEILING_POLICY, this is the ceiling priority.
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_mutex_init( WSN_MUTEX *p_mutex, MUTEX_POLICY policy, WSN_U32 ceiling_prio )
{
	if( p_mutex == WSN_NULL )
		return WSN_ERR_PARAM;

	if( policy != MUTEX_NONE_POLICY && policy != MUTEX_CEILING_POLICY )
		p_mutex->policy = MUTEX_INHERIT_POLICY;
	else
		p_mutex->policy = policy;

	p_mutex->obj_type = OBJ_MUTEX;
	p_mutex->ceiling_prio = ceiling_prio;
	p_mutex->hold_task = (WSN_TASK_TCB *)WSN_NULL;
	p_mutex->mtx_list = (WSN_MUTEX *)WSN_NULL;
	list_init( &p_mutex->block_list );

	return WSN_ERR_NON;
}


/**********************************************************************************
 * get the mutex
 *
 * @param p_mutex		:the mutex instance pointer
 *
 * @param wait_option	:wait timeout value(WSN_NOT_BLOCK, WSN_BLOCK_FOREVER, or other value)
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 * 		WSN_ERR_MUTEX_OCCUPY    	： the mutex is bccupy by other task ( use for wait_option is WSN_NOT_BLOCK )
 *		WSN_ERR_NOT_CALLED_IN_ISR	： not called in the interrupt.
 * 		WSN_ERR_MUTEX_DEADLOCK    	： current task had already own this mutex
 *		WSN_ERR_SCHED_DISABLE		： schedule is disable
 *		WSN_ERR_BLOCK_TIMEOUT		： wait event flags timeout
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_mutex_get( WSN_MUTEX *p_mutex, WSN_U32 wait_option )
{

	WSN_ERR_NO err;
	CPU_SR_ALLOC();

	if( p_mutex == WSN_NULL )
		return WSN_ERR_PARAM;

	if( p_mutex->obj_type != OBJ_MUTEX )
		return WSN_ERR_OBJ_TYPE;

	if( wsn_int_nesting )
		return WSN_ERR_NOT_CALLED_IN_ISR;

	WSN_ENTER_CRITICAL();

	if( p_mutex->hold_task == WSN_NULL ) {

		p_mutex->hold_task = wsn_active_tcb;
		p_mutex->mtx_list = wsn_active_tcb->mtx_list;
		wsn_active_tcb->mtx_list = p_mutex;

		if( p_mutex->policy == MUTEX_CEILING_POLICY ) {

			if( wsn_active_tcb->priority < p_mutex->ceiling_prio ) {

				WSN_EXIT_CRITICAL();
				return WSN_ERR_EXCEED_CEILING_PRIORITY;
			}
			if( wsn_active_tcb->priority > p_mutex->ceiling_prio )
				change_task_priority_no_sched( wsn_active_tcb, p_mutex->ceiling_prio );
		}

		WSN_EXIT_CRITICAL();

		return WSN_ERR_NON;
	}
	else if( p_mutex->hold_task == wsn_active_tcb ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_MUTEX_DEADLOCK;
	}
	else {

		if( wait_option == WSN_NOT_BLOCK ) {

			WSN_EXIT_CRITICAL();
			return WSN_ERR_MUTEX_OCCUPY;
		}

		if( wsn_sched_lock >= 2 ) {

			WSN_EXIT_CRITICAL();
			return WSN_ERR_SCHED_DISABLE;
		}

		if( p_mutex->policy == MUTEX_INHERIT_POLICY ) {

			if( wsn_active_tcb->priority < p_mutex->hold_task->priority )
				change_task_priority_no_sched( p_mutex->hold_task, wsn_active_tcb->priority );
		}

		wsn_block_task( &p_mutex->block_list, wsn_active_tcb, wait_option, BLOCK_MUTEX );

		WSN_EXIT_CRITICAL_NOT_SCHED();
		err = wsn_task_sched();

		if( err != WSN_ERR_NON )
			return err;

		if( wsn_active_tcb->block_type == BLOCK_NON )
			return WSN_ERR_NON;

		wsn_active_tcb->block_type = BLOCK_NON;
		return WSN_ERR_BLOCK_TIMEOUT;

	}
}


/**********************************************************************************
 * put the mutex
 *
 * @param p_mutex		:the mutex instance pointer
 *
 * @return the err status
 * 		WSN_ERR_PARAM 						： the parameters err
 * 		WSN_ERR_OBJ_TYPE    				： the object type err
 *		WSN_ERR_NOT_CALLED_IN_ISR			： not called in the interrupt.
 *		WSN_ERR_MUTEX_CALLED_BY_OTHER		： must called by the task which occupy it.
 *		WSN_ERR_NON 						： return success
**********************************************************************************/
WSN_ERR_NO wsn_mutex_put( WSN_MUTEX *p_mutex )
{
	WSN_ERR_NO err;
	WSN_TASK_TCB *p_tcb;
	LIST *block_list_head = &p_mutex->block_list;
	CPU_SR_ALLOC();

	if( p_mutex == WSN_NULL )
		return WSN_ERR_PARAM;

	if( wsn_int_nesting )
		return WSN_ERR_NOT_CALLED_IN_ISR;

	if( p_mutex->obj_type != OBJ_MUTEX )
		return WSN_ERR_OBJ_TYPE;

	if( p_mutex->hold_task != wsn_active_tcb )
		return WSN_ERR_MUTEX_CALLED_BY_OTHER;

	WSN_ENTER_CRITICAL();

	mutex_put( wsn_active_tcb, p_mutex );

	if( is_list_empty( block_list_head ) ) {

		p_mutex->hold_task = WSN_NULL;
	}
	else {

		p_tcb = list_entry( block_list_head->next, WSN_TASK_TCB, tcb_list );
		err = wsn_wakeup_task( p_tcb );

		if( err != WSN_ERR_NON ) {

			WSN_EXIT_CRITICAL();
			return err;
		}

		p_mutex->hold_task = p_tcb;
		p_mutex->mtx_list = p_tcb->mtx_list;
		p_tcb->mtx_list = p_mutex;

		if( p_mutex->policy == MUTEX_CEILING_POLICY && 	p_tcb->priority > p_mutex->ceiling_prio )
			change_task_priority_no_sched( p_tcb, p_mutex->ceiling_prio );
	}

	WSN_EXIT_CRITICAL();
	
	return WSN_ERR_NON;
}


#if( CONFIG_OBJ_DELETE > 0 )
/**********************************************************************************
 * delete the mutex
 *
 * @param p_mutex		:the mutex instance pointer
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_mutex_delete( WSN_MUTEX *p_mutex )
{

	if( p_mutex == WSN_NULL )
		return WSN_ERR_PARAM;

	if( p_mutex->obj_type != OBJ_MUTEX )
		return WSN_ERR_OBJ_TYPE;

	return mutex_delete( p_mutex );
}


static WSN_ERR_NO mutex_delete( WSN_MUTEX *p_mutex )
{
	WSN_ERR_NO err;
	LIST *block_list_head;
	WSN_TASK_TCB *p_tcb;
	CPU_SR_ALLOC();

	block_list_head = &p_mutex->block_list;

	WSN_ENTER_CRITICAL();

	if( p_mutex->hold_task ) {

		mutex_put( p_mutex->hold_task, p_mutex );
	}

	while( !is_list_empty( block_list_head ) ) {

		p_tcb = list_entry( block_list_head->next, WSN_TASK_TCB, tcb_list );

		err = wsn_wakeup_task( p_tcb );

		if( err != WSN_ERR_NON ) {

			WSN_EXIT_CRITICAL();
			return err;
		}
	}

	p_mutex->obj_type = OBJ_NULL;

	WSN_EXIT_CRITICAL();

	return WSN_ERR_NON;
}


#endif


static WSN_VOID mutex_put( WSN_TASK_TCB *p_tcb, WSN_MUTEX *p_mutex )
{

	WSN_MUTEX **mtx,*next_mtx;
	WSN_U32 prio,highest_prio;
	highest_prio = p_tcb->bpriority;

	mtx = &(p_tcb->mtx_list);

	while( *mtx != WSN_NULL ) {

		next_mtx = *mtx;

		if( next_mtx == p_mutex ) {

			*mtx = p_mutex->mtx_list;
			continue;
		}

		switch( next_mtx->policy ) {

			case MUTEX_INHERIT_POLICY:

				if( !is_list_empty( &(next_mtx->block_list) ) )
					prio = list_entry( next_mtx->block_list.next, WSN_TASK_TCB, tcb_list)->priority;

				break;
			case MUTEX_CEILING_POLICY:

				prio = next_mtx->ceiling_prio;

				break;
			default:
				break;
		}

		if( highest_prio > prio )
			highest_prio = prio;

		mtx = &(next_mtx->mtx_list);
	}

	if( highest_prio != p_tcb->priority )
		change_task_priority_no_sched( p_tcb, highest_prio );
}


#endif



