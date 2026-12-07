/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_event_flags.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

#if( CONFIG_EVENT_FLAGS > 0 )

/**********************************************************************************
 * event flags initialization
 *
 * @param p_eflags		:the event flags instance pointer which will be initialized
 *
 * @param init_eflags	:the event flags's initialize value.
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_eflags_init( WSN_EFLAGS *p_eflags, WSN_U32 init_eflags)
{
	if( p_eflags == WSN_NULL )
		return WSN_ERR_PARAM;

	p_eflags->obj_type = OBJ_EVENT_FLAGS;
	p_eflags->eflags = init_eflags;
	list_init( &p_eflags->block_list );

	return WSN_ERR_NON;
}

/**********************************************************************************
 * get the particular events
 * 	if want to calling in the interrupt or the scheduler is disable,
 * 	the wait_option must be WSN_NOT_BLOCK.
 *
 * @param p_eflags		:the event flags instance pointer which will be get.
 *
 * @param ask_eflags	:the events which user request.
 *
 * @param get_option	:get option
 * 						EFLAGS_OPT_OR	:if one of request events is happen, get events is success, not clean the request events flag.
 *						EFLAGS_OPT_AND	:if all of request events is happen, get events is success, not clean the request events flags.
 *						EFLAGS_OPT_OR_CLEAR:if one of request events is happen, get events is success, clean the request events flag.
 *						EFLAGS_OPT_AND_CLEAR:if all of request events is happen, get events is success,clean the request events flags.
 *
 * @param wait_option	:wait timeout value(WSN_NOT_BLOCK, WSN_BLOCK_FOREVER, or other value)
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 * 		WSN_ERR_EFLAGS_NOT_MATCH  	： not ask event flags is happen ( use for wait_option is WSN_NOT_BLOCK )
 *		WSN_ERR_NOT_CALLED_IN_ISR	： not called in the interrupt.
 *		WSN_ERR_SCHED_DISABLE		： schedule is disable
 *		WSN_ERR_BLOCK_TIMEOUT		： wait event flags timeout
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_eflags_get( WSN_EFLAGS *p_eflags, WSN_U32 ask_eflags, EFLAGS_OPT get_option, WSN_U32 wait_option )
{
	WSN_ERR_NO err;
	WSN_U8 status;
	CPU_SR_ALLOC();

	if( p_eflags == WSN_NULL || get_option > EFLAGS_OPT_MAX )
		return WSN_ERR_PARAM;

	if( p_eflags->obj_type != OBJ_EVENT_FLAGS )
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();

	if( get_option & EFLAGS_OPT_AND ) {//and

		status = ( ( ask_eflags & p_eflags->eflags ) == ask_eflags ) ? WSN_TRUE : WSN_FALSE ;
	}
	else {//or

		status = ( ask_eflags & p_eflags->eflags ) ? WSN_TRUE : WSN_FALSE ;
	}

	if( status ) {

		if( get_option & EFLAGS_OPT_OR_CLEAR ) {//clear

			p_eflags->eflags &= ~ask_eflags;
		}

		WSN_EXIT_CRITICAL();

		return WSN_ERR_NON;
	}

	/** the request events is not happen */

	if( wait_option == WSN_NOT_BLOCK ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_EFLAGS_NOT_MATCH;
	}

	if( wsn_int_nesting ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_NOT_CALLED_IN_ISR;
	}

	if( wsn_sched_lock >= 2 ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_SCHED_DISABLE;
	}

	wsn_active_tcb->block_eflags = ask_eflags;
	wsn_active_tcb->eflags_option = get_option;

	wsn_block_task( &p_eflags->block_list, wsn_active_tcb, wait_option, BLOCK_EVENT_FLAGS );

	WSN_EXIT_CRITICAL_NOT_SCHED();
	
	err = wsn_task_sched();

	if( err != WSN_ERR_NON )
		return err;

	WSN_ENTER_CRITICAL();

	if( get_option & EFLAGS_OPT_OR_CLEAR ) {//clear

		p_eflags->eflags &= ~ask_eflags;
	}

	if( wsn_active_tcb->block_type == BLOCK_NON ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}
	else {

		wsn_active_tcb->block_type = BLOCK_NON;
		WSN_EXIT_CRITICAL();
		return WSN_ERR_BLOCK_TIMEOUT;
	}
}


/**********************************************************************************
 * set the particular events
 * 	can be called any where.
 *
 * @param p_eflags		:the event flags instance pointer which will be set.
 *
 * @param ask_eflags	:the events which will be set.
 *
 * @param set_option	:set_option
 * 						EFLAGS_OPT_OR	:set ask_eflags by or.
 *						EFLAGS_OPT_AND	:set ask_eflags by and.
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_eflags_set( WSN_EFLAGS *p_eflags, WSN_U32 set_eflags, EFLAGS_OPT set_option )
{
	WSN_ERR_NO err;

	WSN_U8 status;
	WSN_U8 need_sched = 0;
	LIST *q;
	WSN_TASK_TCB *p_tcb;
	LIST *event_flags_head = &p_eflags->block_list;
	CPU_SR_ALLOC();


	if( p_eflags == WSN_NULL || ( set_option != EFLAGS_OPT_OR && set_option != EFLAGS_OPT_AND ) )
		return WSN_ERR_PARAM;

	if( p_eflags->obj_type != OBJ_EVENT_FLAGS )
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();

	if( set_option == EFLAGS_OPT_AND ) {

		p_eflags->eflags &= set_eflags;
		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}

	//set_option == FLAGS_OPT_OR
	p_eflags->eflags |= set_eflags;

	q = event_flags_head->next;

	while( q != event_flags_head ) {

		p_tcb = list_entry( q, WSN_TASK_TCB, tcb_list );
		q = q->next;

		if( p_tcb->eflags_option & EFLAGS_OPT_AND ) //and
			status = ( ( p_eflags->eflags & p_tcb->block_eflags ) == p_tcb->block_eflags ) ? WSN_TRUE : WSN_FALSE;
		else //or
			status = ( p_eflags->eflags & p_tcb->block_eflags ) ? WSN_TRUE : WSN_FALSE;

		if( status ) {

			err = wsn_wakeup_task( p_tcb );
			if( err != WSN_ERR_NON ) {

				WSN_EXIT_CRITICAL();
				return err;
			}

		}
	}

	WSN_EXIT_CRITICAL();
	return WSN_ERR_NON;

}

#if( CONFIG_OBJ_DELETE > 0 )
/**********************************************************************************
 * delete a event flags
 *
 * @param p_eflags		:the event flags instance pointer which will be delete.
 *
 * @return the err status
 * 		WSN_ERR_PARAM 			: the parameters err
 * 		WSN_ERR_OBJ_TYPE    		: the object type err
 *		WSN_ERR_NON 			: return success
**********************************************************************************/
WSN_ERR_NO wsn_eflags_delete( WSN_EFLAGS *p_eflags )
{

	WSN_ERR_NO err;
	CPU_SR_ALLOC();

	if( p_eflags == WSN_NULL )
		return WSN_ERR_PARAM;

	if( p_eflags->obj_type != OBJ_EVENT_FLAGS )
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();

	while( !is_list_empty( &p_eflags->block_list ) ) {

		err = wsn_wakeup_task( list_entry( p_eflags->block_list.next, WSN_TASK_TCB, tcb_list ) );

		if( err != WSN_ERR_NON ) {

			WSN_EXIT_CRITICAL();
			return err;
		}
	}

	p_eflags->eflags = 0;

	p_eflags->obj_type = OBJ_NULL;

	WSN_EXIT_CRITICAL();

	return WSN_ERR_NON;

}
#endif

#endif




