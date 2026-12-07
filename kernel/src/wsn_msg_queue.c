/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_msg_queue.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

#if( CONFIG_MSG_QUEUE > 0 )


static WSN_MSG	msg_queue[CONFIG_MSG_MAX];
static LIST free_msg_head;

static WSN_MSG *get_free_msg();
static WSN_VOID free_msg( WSN_MSG *msg);

/**********************************************************************************
 * os message queues initialization
 * 	called by wsn_os_init().
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID os_mquque_init( WSN_VOID )
{
	int i;
	LIST *list_head;

	list_head = &free_msg_head;
	list_init( list_head );

	for( i = 0; i < CONFIG_MSG_MAX; i++ )
		list_insert( list_head, &msg_queue[i].msg_list, 0);
}

/********************************************************************************
 * initialize a message queue
 *
 * @param mqueue		:the message queue instance pointer which will be initialized.
 *
 * @param place_policy	:message place policy.
 * 						MQUEUE_PLACE_BY_FIFO:	FIFO ( default )
 * 						MQUEUE_PLACE_BY_LIFO:	LIFO
 * 						MQUEUE_PLACE_BY_PRIORITY: by priority
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/

WSN_ERR_NO wsn_mqueue_init( WSN_MSG_QUEUE *mqueue, MQUEUE_PLACE_POLICY place_policy )
{

	if( mqueue == WSN_NULL )
		return WSN_ERR_PARAM;

	if( place_policy != MQUEUE_PLACE_BY_LIFO && \
		place_policy != MQUEUE_PLACE_BY_PRI_FIFO && \
		place_policy != MQUEUE_PLACE_BY_PRI_LIFO ) {

		mqueue->place_policy = MQUEUE_PLACE_BY_FIFO;
	}
	else {

		mqueue->place_policy = place_policy;
	}
	list_init( &mqueue->block_list );
	list_init( &mqueue->msg_list );
	mqueue->obj_type = OBJ_MSG_QUEUE;

	return WSN_ERR_NON;
}


/**********************************************************************************
 * get a message
 * 	if want to calling in the interrupt or the scheduler is disable,
 * 	the wait_option must be WSN_NOT_BLOCK.
 *
 * @param[in] mqueue		:the message queue instance pointer.
 *
 * @param[out] get_msg		:if have message, the message pointer will be put in here.
 *
 * @param[out] msg_size		:if have message, the message size will be put in here.
 *
 * @param wait_option		:wait timeout value(WSN_NOT_BLOCK, WSN_BLOCK_FOREVER, or other value)
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 * 		WSN_ERR_NON_MSG    			： non message is invalid ( use for wait_option is WSN_NOT_BLOCK )
 *		WSN_ERR_NOT_CALLED_IN_ISR	： not called in the interrupt.
 *		WSN_ERR_SCHED_DISABLE		： schedule is disable
 *		WSN_ERR_BLOCK_TIMEOUT		： wait event flags timeout
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_mqueue_get( WSN_MSG_QUEUE *mqueue, WSN_VOID **get_msg, WSN_U32 *msg_size, WSN_U32 wait_option )
{

	WSN_ERR_NO err;
	LIST *msg_list_head = &mqueue->msg_list;
	LIST *q = msg_list_head->next;
	WSN_MSG	*msg;
	CPU_SR_ALLOC();

	if( mqueue == WSN_NULL ||\
		get_msg == WSN_NULL )
		return WSN_ERR_PARAM;

	if( mqueue->obj_type != OBJ_MSG_QUEUE )
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();

	if( q != msg_list_head ) {	/** have messages in the messages queue */

		msg = list_entry( q, WSN_MSG, msg_list );
		*get_msg = msg->msg;
		*msg_size = msg->msg_size;
		free_msg( msg );

		WSN_EXIT_CRITICAL();

		return WSN_ERR_NON;
	}

	*get_msg = WSN_NULL;
	
	if( msg_size != WSN_NULL )
		*msg_size = 0;

	if( wait_option == WSN_NOT_BLOCK ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON_MSG;
	}

	if( wsn_int_nesting ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_NOT_CALLED_IN_ISR;
	}

	if( wsn_sched_lock >= 2 ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_SCHED_DISABLE;
	}

	wsn_block_task( &mqueue->block_list, wsn_active_tcb, wait_option, BLOCK_MSG_QUEUE );

	WSN_EXIT_CRITICAL_NOT_SCHED();

	err = wsn_task_sched();

	if( err != WSN_ERR_NON )
		return err;

	WSN_ENTER_CRITICAL();

	if( wsn_active_tcb->block_type == BLOCK_NON ) {
		*get_msg = wsn_active_tcb->msg;
		*msg_size = wsn_active_tcb->msg_size;

		WSN_EXIT_CRITICAL();

		return ( *get_msg == (WSN_VOID *)WSN_NULL ) ? WSN_ERR_MQUEUE_DELETE : WSN_ERR_NON ;

	}
	wsn_active_tcb->block_type = BLOCK_NON;

	WSN_EXIT_CRITICAL();
	return WSN_ERR_BLOCK_TIMEOUT;
}




/**********************************************************************************
 * put a message
 * 	can be called any where.
 *
 * @param mqueue		:the message queue instance pointer.
 *
 * @param put_msg		:the pointer of message which will be put in the message queue.
 *
 * @param msg_size		:the message size.
 *
 * @param prio			:message priority.
 *
 * @param is_wake_all	:wake up option
 * 						WAKE_ONE	:wake up only one block task.
 * 						WAKE_ALL	:wake up all block task.
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 * 		WSN_ERR_GET_MSG    			： get the free MSG structure err ( free MSG instance is out run )
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_mqueue_put( WSN_MSG_QUEUE *mqueue, WSN_VOID *put_msg, WSN_U32 msg_size, WSN_U32 prio, WAKE_OPTION is_wake_all )
{

	WSN_ERR_NO		err;
	LIST 			*q;
	WSN_TASK_TCB	*p_tcb;
	WSN_MSG *p_msg;
	CPU_SR_ALLOC();

	if( mqueue == WSN_NULL || put_msg == WSN_NULL || msg_size == 0 )
		return WSN_ERR_PARAM;

	if( mqueue->obj_type != OBJ_MSG_QUEUE )
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();

	if( !is_list_empty( &mqueue->block_list ) ) {	/** if block list isn't empty, put the message pointer and size to the block task. */

		do {

			p_tcb = list_entry( mqueue->block_list.next, WSN_TASK_TCB, tcb_list );
			p_tcb->msg =put_msg;
			p_tcb->msg_size = msg_size;
			err = wsn_wakeup_task( p_tcb );

			if( err != WSN_ERR_NON ) {

				WSN_EXIT_CRITICAL();
				return err;
			}

		}while( is_wake_all == WAKE_ALL && !is_list_empty( &mqueue->block_list ) );

		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}

	p_msg = get_free_msg();
	if( p_msg == WSN_NULL ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_GET_MSG;
	}

	p_msg->msg = put_msg;
	p_msg->msg_size = msg_size;
	p_msg->msg_prio = prio;

	switch ( mqueue->place_policy ) {

		case MQUEUE_PLACE_BY_FIFO :

			list_insert( &mqueue->msg_list, &p_msg->msg_list, 0 );
			break;
		case MQUEUE_PLACE_BY_LIFO :

			list_insert( &mqueue->msg_list, &p_msg->msg_list, 1 );
			break;
		case MQUEUE_PLACE_BY_PRI_FIFO :
			
			q = mqueue->msg_list.next;
			while( q != &mqueue->msg_list ) {

				if( list_entry( q, WSN_MSG, msg_list )->msg_prio > p_msg->msg_prio )
					break;

				q = q->next;
			}
			
			list_insert( q, &p_msg->msg_list, 0 );

			break;
		case MQUEUE_PLACE_BY_PRI_LIFO :
			
			q = mqueue->msg_list.next;
			while( q != &mqueue->msg_list ) {

				if( list_entry( q, WSN_MSG, msg_list )->msg_prio >= p_msg->msg_prio )
					break;

				q = q->next;
			}
			
			list_insert( q, &p_msg->msg_list, 0 );

			break;
		default:
			break;
	}

	WSN_EXIT_CRITICAL();
	return WSN_ERR_NON;

}

#if( CONFIG_OBJ_DELETE > 0 )
/**********************************************************************************
 * delete a message queue
 *
 * @param mqueue		:the message queue instance pointer.
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_mqueue_delete( WSN_MSG_QUEUE *mqueue )
{
	WSN_ERR_NO err;
	WSN_TASK_TCB *p_tcb;
	CPU_SR_ALLOC();

	if( mqueue == WSN_NULL )
		return WSN_ERR_PARAM;

	if( mqueue->obj_type != OBJ_MSG_QUEUE)
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();

	while( !is_list_empty( &mqueue->msg_list ) )
		free_msg( list_entry( mqueue->msg_list.next, WSN_MSG, msg_list ) );

	while( !is_list_empty( &mqueue->block_list ) ) {

		p_tcb = list_entry( mqueue->block_list.next, WSN_TASK_TCB, tcb_list );
		err = wsn_wakeup_task( p_tcb );

		if( err != WSN_ERR_NON ) {

			WSN_EXIT_CRITICAL();
			return err;
		}
		p_tcb->msg = (WSN_VOID *)WSN_NULL;
		p_tcb->msg_size = 0;
	}
	mqueue->obj_type = OBJ_NULL;

	WSN_EXIT_CRITICAL();
	
	return WSN_ERR_NON;
}
#endif

static WSN_MSG *get_free_msg()
{
	if( is_list_empty( &free_msg_head) )
		return (WSN_MSG *)WSN_NULL;

	return list_entry( list_remove( free_msg_head.next ), WSN_MSG, msg_list );

}

static WSN_VOID free_msg( WSN_MSG *msg)
{
	CPU_SR_ALLOC();
	WSN_ENTER_CRITICAL();

	if( msg->msg_list.next != &msg->msg_list )
		 list_remove( &msg->msg_list );

	list_insert( &free_msg_head, &msg->msg_list, 0);

	WSN_EXIT_CRITICAL_NOT_SCHED();
}


#endif



