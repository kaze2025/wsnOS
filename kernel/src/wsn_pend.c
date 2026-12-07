/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_pend.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"


/**********************************************************************************
 * block a task \n
 * 	via call this function the task will be removed from the ready queue to the
 * 	block list by task's priority.
 *
 * @param list_head 	:the pointer of the block list header which the task will be inserted
 *
 * @param p_tcb 		:the pointer of the task's TCB which will be block
 *
 * @param timeout		: =WSN_BLOCK_FOREVER :  block until had wake up
 * 						  =value			 :	block until 'value' timeout or had wake up
 *
 * @param block_type	:indicate the type of list that the task is blocked
 *
 * @return the err status
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_block_task( LIST *list_head, WSN_TASK_TCB *p_tcb, WSN_U32 timeout, WSN_BLOCK_TYPE block_type )
{

	if( timeout == WSN_BLOCK_FOREVER ) {

		p_tcb->current_status = WSN_BLOCK;
	}
	else{

		p_tcb->current_status = WSN_BLOCK_TIMEOUT;

		tick_list_insert( p_tcb, timeout );
	}

	p_tcb->block_type = block_type;

	remove_ready_task( p_tcb );

	list_insert_priority( list_head, p_tcb );

	return WSN_ERR_NON;

}

/**********************************************************************************
 * wake up a block task
 * 	after wake up the block task , the scheduler must be called.
 *
 * @param p_tcb 	:the pointer of the task's TCB which will be wake up
 *
 * @return the err status
 * 		WSN_ERR_TASK_STATE 			： task state err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_wakeup_task( WSN_TASK_TCB *p_tcb )
{

	switch( p_tcb->current_status ) {

		case WSN_BLOCK:
		case WSN_BLOCK_TIMEOUT:

			tick_list_remove( p_tcb );
			list_remove( &p_tcb->tcb_list );
			add_ready_task( p_tcb );

			p_tcb->current_status = WSN_READY;
			p_tcb->block_type = BLOCK_NON;

			break;
		case WSN_BLOCK_PEND:
		case WSN_BLOCK_TIMEOUT_PEND:

			break;
		default:
			return WSN_ERR_TASK_STATE;
	}
	return WSN_ERR_NON;
}
