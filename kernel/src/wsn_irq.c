/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_irq.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

#if( CONFIG_IRQ_PATTERN > 0 )

static WSN_IRQ	wsn_irqs[CONFIG_IRQ_NUM_MAX];
static WSN_VOID do_irq_early_hdls( WSN_U8 irq_num );
static WSN_VOID do_irq_later_hdls( WSN_U8 irq_num );


#if( CONFIG_INT_BOTTOM > 0 )
static WSN_U8	act_irq_num_head;
static WSN_U8	act_irq_num_end;
static WSN_VOID wsn_int_btm_task( WSN_VOID );
static WSN_VOID add_active_irq( WSN_U8 irq_num );
static WSN_U8 is_need_int_bottom( WSN_U8 irq_num );
#endif


/**********************************************************************************
 * os interrupt pattern initialization
 * 	called by wsn_os_init().
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID os_irq_pattern_init( WSN_VOID )
{
	WSN_U32 i;

	for( i = 0; i < CONFIG_IRQ_NUM_MAX ; ++i ) {

		wsn_irqs[i].obj_type = OBJ_NULL;
		wsn_irqs[i].hdl_head = (WSN_IRQ_HANDLER *)WSN_NULL;
		wsn_irqs[i].next_act_num = INVALID_IRQ_NUM;
		#if( CONFIG_INT_BOTTOM > 0 )
		wsn_irqs[i].active_count = 0;
		#endif
	}

	#if( CONFIG_INT_BOTTOM > 0 )

	act_irq_num_head = INVALID_IRQ_NUM;

	act_irq_num_end = INVALID_IRQ_NUM;

	wsn_int_btm_active = 0;

	task_create( &wsn_int_btm_tcb, (WSN_U8 *)"btm_task", wsn_int_btm_task, ~0, int_btm_stack, CONFIG_INT_BTM_STACK_SIZE, WSN_NULL );

	#endif
}

/**********************************************************************************
 * register a interrupt
 * 	before you using the interrupt, you must register the interrupt
 *
 * @param irq_num		:the number which is indicating the particular interrupt
 *
 * @param irq_prio		:the interrupt priority (The smaller the value the higher the priority),
 * 						:if more than one interrupt event need be handle in the interrupt bottom
 * 						:half, highest priority will be handle first.
 *
 * @param irq_enable	:the function pointer which is enable the interrupt.( hardware related )
 *
 * @param irq_disable	:the function pointer which is disable the interrupt.( hardware related )
 *
 * @param irq_type		:the interrupt type .
 * 						IRQ_UNIQUE	:the interrupt can only be a task occupy
 *						IRQ_SHARE	:the interrupt can be more than one task share.
 * @return the err status
 * 			WSN_ERR_IRQ_INVALID		:invalid interrupt number
 * 			WSN_ERR_IRQ_TYPE		:the interrupt type err
 * 			WSN_ERR_NON				:return success
**********************************************************************************/
WSN_ERR_NO wsn_irq_register( WSN_U8 irq_num, WSN_U8 irq_prio, WSN_IRQ_ENABLE irq_enable, WSN_IRQ_DISABLE irq_disable, IRQ_TYPE irq_type )
{
	WSN_IRQ *irq = &wsn_irqs[irq_num];
	CPU_SR_ALLOC();

	if( irq_num >= CONFIG_IRQ_NUM_MAX )
		return WSN_ERR_IRQ_INVALID;

	if( irq_type != OBJ_UNIQUE_IRQ && irq_type != OBJ_SHARE_IRQ )
		return WSN_ERR_IRQ_TYPE;

	WSN_ENTER_CRITICAL();

	irq->obj_type = irq_type;
	irq->irq_prio = irq_prio;
	irq->irq_disable = irq_disable;
	irq->irq_enable = irq_enable;
	irq->hdl_count = 0;

	WSN_EXIT_CRITICAL_NOT_SCHED();

	return WSN_ERR_NON;

}


/**********************************************************************************
 * initialize a interrupt handler structure
 *
 * @param irq_handler		:the handler instance pointer
 *
 * @param irq_early_hdl		:the function which will be called in the interrupt
 * 							:don't called any function can block or sleeping,
 * 							:the faster, the better.it can't be interrupt by any
 * 							:other interrupter.
 *
 * @param irq_later_hdl		:the function which will be called in the interrupt bottom
 * 							:half,can be interrupt by other highest priority interrupter.
 *
 * @param irq_arg			:the argument instance pointer for share between
 * 							:irq_early_hdl's and irq_later_hdl's formal parameter,
 * 							:data channel between irq_early_hdl and irq_later_hdl.
 *
 * @return none
**********************************************************************************/
WSN_VOID irq_handler_init( WSN_IRQ_HANDLER *irq_handler, IRQ_EARLY_HANDLER irq_early_hdl, IRQ_LATER_HANDLER irq_later_hdl, WSN_VOID *irq_arg )
{
	CPU_SR_ALLOC();

	WSN_ENTER_CRITICAL();

	irq_handler->irq_early_hdl = irq_early_hdl;
	irq_handler->irq_later_hdl = irq_later_hdl;
	irq_handler->irq_arg = irq_arg;
	irq_handler->hdl_list = (WSN_IRQ_HANDLER *)WSN_NULL;

	WSN_EXIT_CRITICAL_NOT_SCHED();
}

/**********************************************************************************
 * request the specify interrupter for the specify task.
 *
 * @param irq_num			:the interrupter's number
 *
 * @param bind_task			:the binding task's TCB pointer
 *
 * @param irq_arg			:the handler instance which the interrupter binding.
 *
 * @return the err status
 * 		WSN_ERR_IRQ_INVALID 		： invalid interrupt number
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 * 		WSN_ERR_IRQ_OCCUPY  		： the unique interrupter is already occupy
 *		WSN_ERR_IRQ_HDL_OVERFLOW	： share this interrupter's tasks count is overflow
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_irq_request( WSN_U8 irq_num, WSN_TASK_TCB *bind_task, WSN_IRQ_HANDLER *irq_handler )
{
	WSN_IRQ_HANDLER **q;
	WSN_IRQ *irq = &wsn_irqs[irq_num];
	CPU_SR_ALLOC();

	if( irq_num >= CONFIG_IRQ_NUM_MAX )
		return WSN_ERR_IRQ_INVALID;

	if( irq->obj_type != OBJ_UNIQUE_IRQ &&  irq->obj_type != OBJ_SHARE_IRQ  )
		return WSN_ERR_OBJ_TYPE;

	if( irq->hdl_count >= 0xff )
		return WSN_ERR_IRQ_HDL_OVERFLOW;

	if( irq->obj_type == OBJ_UNIQUE_IRQ && irq->hdl_count != 0 )
		return WSN_ERR_IRQ_OCCUPY;

	WSN_ENTER_CRITICAL();

	irq_handler->bind_task = bind_task;
	irq_handler->hdl_list = (WSN_IRQ_HANDLER *)WSN_NULL;
	q = &irq->hdl_head;
	irq->hdl_count++;

	if( *q == (WSN_IRQ_HANDLER *)WSN_NULL ) {

		irq->hdl_count = 1;
		*q = irq_handler;
		irq->irq_enable( irq_num );

		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}

	do {
		
		if( (*q)->bind_task->priority > bind_task->priority ){
			irq_handler->hdl_list = (*q)->hdl_list;
			break;
		}
		q = &(*q)->hdl_list;

	}while( *q != (WSN_IRQ_HANDLER *)WSN_NULL );

	*q = irq_handler;

	WSN_EXIT_CRITICAL_NOT_SCHED();
	return WSN_ERR_NON;
}

/**********************************************************************************
 * specify task free  the specify interrupter
 *
 * @param irq_num			:the interrupter's number
 *
 * @param bind_task			:the binding task's TCB pointer
 *
 * @return the err status
 * 		WSN_ERR_IRQ_INVALID 		： invalid interrupt number
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_irq_free( WSN_U8 irq_num, WSN_TASK_TCB *bind_task )
{
	WSN_IRQ *irq = &wsn_irqs[irq_num];
	WSN_IRQ_HANDLER **q;
	CPU_SR_ALLOC();

	if( irq_num >= CONFIG_IRQ_NUM_MAX )
		return WSN_ERR_IRQ_INVALID;

	if( irq->obj_type != OBJ_UNIQUE_IRQ && irq->obj_type != OBJ_SHARE_IRQ  )
		return WSN_ERR_OBJ_TYPE;

	if( irq->hdl_count == 0 )
		return WSN_ERR_NON;

	WSN_ENTER_CRITICAL();

	q = &irq->hdl_head;

	while( *q != (WSN_IRQ_HANDLER *)WSN_NULL ){

		if( (*q)->bind_task == bind_task ) {

			*q = (*q)->hdl_list;
			if ( irq->hdl_count-- == 1 )
				irq->irq_disable( irq_num );
			break;
		}
		q = &(*q)->hdl_list;
	}

	WSN_EXIT_CRITICAL_NOT_SCHED();
	return WSN_ERR_NON;
}

/**********************************************************************************
 * process the specify interrupt event.
 * 	called by port_irqs_process();
 *
 * @param irq_num			:the specify interrupter's number
 *
 * @return none
**********************************************************************************/
WSN_VOID irq_process( WSN_U8 irq_num )
{
	
	do_irq_early_hdls( irq_num );
	#if( CONFIG_INT_BOTTOM > 0 )
	if ( is_need_int_bottom( irq_num ) ){
		add_active_irq( irq_num );
		wsn_int_btm_active = 1;
	}
	#else
		do_irq_later_hdls( irq_num );
	#endif
}


static WSN_VOID do_irq_early_hdls( WSN_U8 irq_num )
{
	WSN_IRQ_HANDLER *hdl_head = wsn_irqs[irq_num].hdl_head;

	while( hdl_head != (WSN_IRQ_HANDLER *)WSN_NULL ) {

		if( hdl_head->irq_early_hdl != (IRQ_EARLY_HANDLER)WSN_NULL )
			hdl_head->irq_early_hdl( irq_num, hdl_head->irq_arg );

		hdl_head = hdl_head->hdl_list;
	}
}

static WSN_VOID do_irq_later_hdls( WSN_U8 irq_num)
{
	WSN_IRQ_HANDLER *hdl_head = wsn_irqs[irq_num].hdl_head;

	while( hdl_head != (WSN_IRQ_HANDLER *)WSN_NULL ) {

		if( hdl_head->irq_later_hdl != (IRQ_LATER_HANDLER)WSN_NULL )
			hdl_head->irq_later_hdl( irq_num, hdl_head->irq_arg );

		hdl_head = hdl_head->hdl_list;
	}
}


#if( CONFIG_INT_BOTTOM > 0 )

/**********************************************************************************
 * os interrupt bottom half handler task
 * 	called by os_irq_pattern_init().
 *
 * @param none
 *
 * @return none
**********************************************************************************/
static WSN_VOID wsn_int_btm_task( WSN_VOID )
{

	WSN_U8	irq_num = 0;
	CPU_SR_ALLOC();

	wsn_printf("start wsn_int_btm_task...\r\n");

	while(1) {

		CPU_ENTER_CRITICAL();

		while( act_irq_num_head != INVALID_IRQ_NUM ) {

			irq_num = act_irq_num_head;

			if( --wsn_irqs[irq_num].active_count == 0 ){

				if( act_irq_num_head == act_irq_num_end ) {
					act_irq_num_head = INVALID_IRQ_NUM;
					act_irq_num_end = INVALID_IRQ_NUM;
				} 
				else {
					act_irq_num_head = wsn_irqs[irq_num].next_act_num;
					wsn_irqs[act_irq_num_end].next_act_num = act_irq_num_head;
				}
			}

			WSN_ENTER_CPU_EXIT_CRITICAL();
			do_irq_later_hdls( irq_num );
			WSN_EXIT_CPU_ENTER_CRITICAL_NOT_SCHED();
			
		}

		wsn_int_btm_active = 0;

		#if ( CONFIG_TASK_MONITOR > 0 )
		{
			WSN_TASK_TCB *p_next = (WSN_TASK_TCB *)get_highest_tcb();

			#if( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )
			if( wsn_task0_active )
				p_next = (WSN_TASK_TCB *)&wsn_task0_tcb;
			#endif

			/* This path changes wsn_active_tcb directly, so it must also
			 * settle the running-time split - otherwise the task we are
			 * returning to keeps a stale switch_ms and the whole time spent
			 * in the bottom half is charged to it at its next switch. */
			task_runtime_switch( p_next );

			wsn_highest_tcb = wsn_active_tcb;
			wsn_active_tcb  = p_next;
		}
		#else
		wsn_highest_tcb  = wsn_active_tcb;
		wsn_active_tcb = get_highest_tcb();

		#if( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )

		if( wsn_task0_active ) {
			wsn_active_tcb = &wsn_task0_tcb;
		}
		#endif
		#endif

		port_context_switch();
		CPU_EXIT_CRITICAL();

	}
}


/** add a active interrupt, the wsn_int_btm_active will be set '1',called by irq_process() */
WSN_VOID add_active_irq( WSN_U8 irq_num )
{
	WSN_IRQ *p_irq = &wsn_irqs[irq_num];
	WSN_U8	prio = p_irq->irq_prio;
	WSN_U8 i = 0;
	WSN_U8 tmp_num = 0;
	WSN_U8 old_num = 0;

	CPU_SR_ALLOC();

	CPU_ENTER_CRITICAL();
	
	/*-----------------------------------------------------------------*/
	
	if( act_irq_num_head == INVALID_IRQ_NUM ) {	

		act_irq_num_head = irq_num;
		act_irq_num_end = irq_num;
		p_irq->next_act_num = irq_num;
		p_irq->active_count = 1;
		CPU_EXIT_CRITICAL();
		return;
	}

	/*-----------------------------------------------------------------*/

	for( i = act_irq_num_head, old_num = act_irq_num_end,tmp_num = 0; \
		;old_num = i, i = wsn_irqs[i].next_act_num ) {

		if( i == irq_num ){
			++wsn_irqs[i].active_count;
			CPU_EXIT_CRITICAL();
			return;
		}	

		if( prio <= wsn_irqs[i].irq_prio ) 
			tmp_num = old_num;			

		if( i  == act_irq_num_end ) break;
	}

	if( tmp_num == act_irq_num_end ) {
		act_irq_num_head = irq_num;
	}else if( tmp_num == 0 ){
		tmp_num = act_irq_num_end;
		act_irq_num_end = irq_num;
	}

	p_irq->next_act_num = wsn_irqs[tmp_num].next_act_num;
	wsn_irqs[tmp_num].next_act_num = irq_num;	
	p_irq->active_count = 1;
	
	CPU_EXIT_CRITICAL();
}


/** is need start the interrupt bottom half to handle the task */
static WSN_U8 is_need_int_bottom( WSN_U8 irq_num )
{
	WSN_IRQ_HANDLER *hdl_head = wsn_irqs[irq_num].hdl_head;

	 while( hdl_head != (WSN_IRQ_HANDLER *)WSN_NULL ) {

		 if( hdl_head->irq_later_hdl != (IRQ_LATER_HANDLER)WSN_NULL )
			 return 1;

		 hdl_head = hdl_head->hdl_list;
	 }
	 return 0;
}

#endif


#endif








