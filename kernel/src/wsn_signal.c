/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_signal.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

#if( CONFIG_ASYNC_SIGNAL > 0 )


static LIST wsn_signal_queue[CONFIG_SIGNAL_MAX];
static WSN_SIGNAL_SET signal_set;

/**********************************************************************************
 * os asynchronous signal initialization
 * 	called by wsn_os_init().
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID os_signal_init( WSN_VOID )
{
	int i;

	for( i = 0; i < CONFIG_SIGNAL_MAX; i++ )
		list_init( &wsn_signal_queue[i]);

	signal_set.active_num = 0;
	signal_set.signal_get = signal_set.signal;
	signal_set.signal_put = signal_set.signal;

}

/**********************************************************************************
 * asynchronous signal process
 * 	called by wsn_task0_task().
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_signal_process( WSN_VOID )
{
	LIST *p_signal_head, *q;
	WSN_SIGNAL_HANDLER *handler;
	CPU_SR_ALLOC();	

	CPU_ENTER_CRITICAL();
	for( ; signal_set.active_num > 0; signal_set.active_num-- ) {
		
		p_signal_head = &wsn_signal_queue[*signal_set.signal_get];

		if( signal_set.signal_get == &signal_set.signal[CONFIG_ACTIVE_SIGNAL_MAX-1] )
			signal_set.signal_get =  signal_set.signal;
		else
			++signal_set.signal_get;

		q = p_signal_head->next;
 
		while( q != p_signal_head ) {
			
			handler = list_entry( q, WSN_SIGNAL_HANDLER, hdl_list );
			q = q->next;
			list_remove( &handler->hdl_list );
			CPU_EXIT_CRITICAL();
			handler->sig_func( handler->bind_tcb, handler->func_arg );
			handler->obj_type = OBJ_NULL;
			CPU_ENTER_CRITICAL();
		}
	}
	CPU_EXIT_CRITICAL();
}


/**********************************************************************************
 * initialize the signal handler structure
 *
 * @param handler		:the signal handler instance pointer
 *
 * @param func			:the function which will be called when the signal is happen.
 *
 * @param arg			:the func's argument pointer.
 *
 * @param bind_task		:the binding task.
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO signal_handler_init(WSN_SIGNAL_HANDLER *handler,WSN_SIGNAL_FUNC func, WSN_VOID *arg, WSN_TASK_TCB *bind_task )
{
	if( handler == WSN_NULL ||\
		func == WSN_NULL ||\
		bind_task == WSN_NULL \
		)
		return WSN_ERR_PARAM;

	list_init( &handler->hdl_list );
	handler->func_arg = arg;
	handler->bind_tcb = bind_task;
	handler->sig_func = func;
	handler->obj_type = OBJ_SIGNAL_HANDLER;

	return WSN_ERR_NON;
}

/**********************************************************************************
 * register a signal, binding the signal and handler.
 * 	it's one-off, you can register again on the signal function.
 *
 * @param signal		:the signal value.  ( must < CONFIG_SIGNAL_MAX )
 *
 * @param handler		:the handler which will be binding whit signal.
 *
 * @return the err status
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 * 		WSN_ERR_SIGNAL_INVALID    	： the signal number is invalid
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_signal_register( WSN_U8 signal, WSN_SIGNAL_HANDLER *handler )
{

	LIST *list_head = &wsn_signal_queue[signal];
	LIST *q = list_head->next;
	WSN_TASK_TCB *p_tcb;
	
	WSN_U32 prio = handler->bind_tcb->priority;
	WSN_U32	id =  handler->bind_tcb->task_id;
	CPU_SR_ALLOC();

	if( signal >= CONFIG_SIGNAL_MAX )
		return WSN_ERR_SIGNAL_INVALID;

	if( handler->obj_type != OBJ_SIGNAL_HANDLER )
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();

	while( q != list_head ) {

		p_tcb =  list_entry( q, WSN_SIGNAL_HANDLER, hdl_list )->bind_tcb;

		if( p_tcb->task_id != id ) {

			if(  p_tcb->priority >= prio )
				break;
			q = q->next;
		}
		else {

			list_head = q;
			q = q->next;
			list_remove( list_head );
			break;
		}
	}

	list_insert( q, &handler->hdl_list, 0 );
	WSN_EXIT_CRITICAL();

	return WSN_ERR_NON;
}

/**********************************************************************************
 * unregister a signal.
 *
 * @param signal		:the signal value.  ( must < CONFIG_SIGNAL_MAX )
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_signal_unregister(  WSN_U8 signal )
{
	WSN_SIGNAL_HANDLER *handler;

	LIST *list_head = &wsn_signal_queue[signal];

	LIST *q = list_head->next;
	CPU_SR_ALLOC();

	WSN_ENTER_CRITICAL();

	while( q != list_head ) {

		handler = list_entry( q, WSN_SIGNAL_HANDLER, hdl_list );

		if( handler->bind_tcb == wsn_active_tcb )
			break;
	}

	if( q != list_head ) {

		handler->obj_type = OBJ_NULL;
		list_remove( &handler->hdl_list );
	}

	WSN_EXIT_CRITICAL();

	return;
}

/**********************************************************************************
 * sent a signal.
 *
 * @param signal		:the signal value.  ( must < CONFIG_SIGNAL_MAX )
 *
 * @return the err status
 * 		WSN_ERR_SIGNAL_INVALID    	： the signal number is invalid
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_signal_sent( WSN_U8 signal )
{
	CPU_SR_ALLOC();

	if( signal >= CONFIG_SIGNAL_MAX )
		return WSN_ERR_SIGNAL_INVALID;
	
	
	CPU_ENTER_CRITICAL();

	if( signal_set.active_num >= CONFIG_ACTIVE_SIGNAL_MAX )
		wsn_task0_active |= TASK0_ACTIVE_SIGNAL;
	

	WSN_ENTER_CPU_EXIT_CRITICAL();

	++signal_set.active_num;

	*(signal_set.signal_put) = signal;

	if( signal_set.signal_put == &signal_set.signal[CONFIG_ACTIVE_SIGNAL_MAX-1] )
		signal_set.signal_put =  signal_set.signal;
	else
		++signal_set.signal_put;

	wsn_task0_active |= TASK0_ACTIVE_SIGNAL;
	

	WSN_EXIT_CRITICAL();
	return WSN_ERR_NON;
}

#endif





