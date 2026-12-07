/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_timer.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"



#if( CONFIG_TIMER > 0 )

WSN_VOLATILE static LIST *wsn_timers_head;
WSN_VOLATILE static LIST *act_timers_head;	/** use for solving the wsn_tick_count over a period*/


static WSN_VOID timer_register( WSN_TIMER *p_timer );
static WSN_VOID timer_unregister( WSN_TIMER *p_timer );


/**********************************************************************************
 * os timer initialization
 * 	called by wsn_os_init().
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID os_timer_init( WSN_VOID )
{
	wsn_timers_head = (LIST *)WSN_NULL;

	act_timers_head = (LIST *)WSN_NULL;
}

/**********************************************************************************
 * initialize a timer
 *
 * @param p_timer	:the timer instance pointer which will be initialized
 *
 * @param func		:the function which will be called when the timer is arrival.
 *
 * @param func_arg	:the function argument
 *
 * @param ticks		:the timer ticks.
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_timer_init( WSN_TIMER *p_timer, WSN_TIMER_FUNC func, WSN_VOID *func_arg, WSN_U32 ticks )
{
	if( p_timer == WSN_NULL ||\
		func == WSN_NULL ||\
		ticks == WSN_NULL \
		)
		return WSN_ERR_PARAM;

	list_init( &p_timer->tmr_list );

	p_timer->func_arg  = func_arg;

	p_timer->ticks = ticks;


	p_timer->tmr_func = func;

	p_timer->obj_type = OBJ_TIMER;

	return WSN_ERR_NON;
}



/**********************************************************************************
 * register a timer.
 *
 * @param p_timer		:the timer instance pointer
 *
 * @param option		:the timer type
 * 						TIMER_TYPE_CYCLE	: cycle
 * 						TIMER_TYPE_ONE_OFF	: one-off
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_timer_register( WSN_TIMER *p_timer, TIMER_TYPE option )
{

	CPU_SR_ALLOC();	

	if( p_timer == WSN_NULL || ( option != TIMER_TYPE_CYCLE && option != TIMER_TYPE_ONE_OFF) )
		return WSN_ERR_PARAM;

	if( p_timer->obj_type != OBJ_TIMER )
		return WSN_ERR_OBJ_TYPE;

	CPU_ENTER_CRITICAL();

	p_timer->tmr_type = option;

	timer_register( p_timer );
	

	CPU_EXIT_CRITICAL();

	return WSN_ERR_NON;
}


/**********************************************************************************
 * unregister a signal.
 *
 * @param p_timer		:the timer instance pointer
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_timer_unregister( WSN_TIMER *p_timer )
{
	CPU_SR_ALLOC();	

	if( p_timer == WSN_NULL )
		return WSN_ERR_PARAM;

	if( p_timer->obj_type != OBJ_TIMER )
		return WSN_ERR_OBJ_TYPE;

	CPU_ENTER_CRITICAL();

	timer_unregister( p_timer );
	

	CPU_EXIT_CRITICAL();

	return WSN_ERR_NON;
}

/**********************************************************************************
 * up date the timer list
 *	never call the task scheduler, if have timer is arrival, task 0 will be start
 *	after exit interrupt.
 *	called by systick_process()
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_timer_update( WSN_VOID )
{

	WSN_TIMER *p_timer;

	CPU_SR_ALLOC();


	#if( CONFIG_INT_BOTTOM > 0 )
		if( wsn_int_nesting == 0 && wsn_int_btm_active == 0 )
			return;
	#else
		if( wsn_int_nesting == 0 )
			return;
	#endif


	CPU_ENTER_CRITICAL();

	if( wsn_timers_head == (LIST *)WSN_NULL ) {

		CPU_EXIT_CRITICAL();
		return;
	}

	for( p_timer = list_entry( wsn_timers_head, WSN_TIMER, tmr_list );\
		wsn_tick_count == p_timer->expires;\
		p_timer = list_entry( wsn_timers_head, WSN_TIMER, tmr_list )  ) {

		if( p_timer->tmr_list.next ==  &p_timer->tmr_list ) {
			wsn_timers_head = (LIST *)WSN_NULL;
		}
		else {
			wsn_timers_head = p_timer->tmr_list.next;
			list_remove( &p_timer->tmr_list );
		}
		

		if( act_timers_head == (LIST *)WSN_NULL )
			act_timers_head = &p_timer->tmr_list;
		
		list_insert( act_timers_head, &p_timer->tmr_list, 0 );
		
		wsn_task0_active |= TASK0_ACTIVE_TIMER;

		if( wsn_timers_head == (LIST *)WSN_NULL )
			break;
	}

	CPU_EXIT_CRITICAL();
	return;
		
}

/**********************************************************************************
 * timer arrival process
 * 	called by wsn_task0_task().
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_timer_process( WSN_VOID )
{
	WSN_TIMER *tmr;
	CPU_SR_ALLOC();	
	CPU_ENTER_CRITICAL();
	while( act_timers_head != (LIST *)WSN_NULL ) {
		
		tmr = list_entry( act_timers_head, WSN_TIMER, tmr_list );
		
		timer_unregister( tmr );
				
		if( tmr->tmr_type == TIMER_TYPE_CYCLE ) {

			tmr->expires = wsn_tick_count + tmr->ticks;
			timer_register( tmr );
			tmr->obj_type = OBJ_TIMER;

		} 
		
		CPU_EXIT_CRITICAL();
		tmr->tmr_func( tmr->func_arg );
		CPU_ENTER_CRITICAL();
	}
	CPU_EXIT_CRITICAL();
	
}

static WSN_VOID timer_register( WSN_TIMER *p_timer )
{
	WSN_U32 cnt = 0;
	LIST *q = WSN_NULL;
	WSN_TIMER	*tmr = WSN_NULL;

	if( wsn_timers_head == (LIST *)WSN_NULL ) {
		
		p_timer->expires = wsn_tick_count + p_timer->ticks;
		wsn_timers_head = &p_timer->tmr_list;
		return;
	}
	
	p_timer->expires = wsn_tick_count + p_timer->ticks;

	q = wsn_timers_head;
	cnt = 0;
	
	do{
		tmr = list_entry( q, WSN_TIMER, tmr_list );

		if( tmr->expires -  wsn_tick_count >= p_timer->ticks )
			break;

		q = q->next;
		cnt++;

	}while( q != wsn_timers_head );
	
	if( cnt == 0 )
		wsn_timers_head = &p_timer->tmr_list;

	list_insert( q, &p_timer->tmr_list, 0);

}

static WSN_VOID timer_unregister( WSN_TIMER *p_timer )
{

	if( wsn_timers_head == &p_timer->tmr_list ) {

		if( p_timer->tmr_list.next ==  &p_timer->tmr_list )
			wsn_timers_head = (LIST *)WSN_NULL;
		else
			wsn_timers_head = p_timer->tmr_list.next;
	}

	if( act_timers_head ==  &p_timer->tmr_list ) {

		if( p_timer->tmr_list.next ==  &p_timer->tmr_list )
			act_timers_head = (LIST *)WSN_NULL;
		else
			act_timers_head = p_timer->tmr_list.next;
	}

	list_remove( &p_timer->tmr_list );
	p_timer->obj_type = OBJ_NULL;
}

#endif


