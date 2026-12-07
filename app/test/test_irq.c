/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: test_irq.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/
#include "wsn_api.h"

#if ( CONFIG_IRQ_PATTERN > 0 )

#if ( GCC_EMULATE > 0 )
#define TASK_STACK_SIZE	4*1024u
#else
#define TASK_STACK_SIZE	128u
#endif


static WSN_TASK_TCB test_tcb[5];
static PORT_STACK  test_stack[5][TASK_STACK_SIZE];


static WSN_IRQ_HANDLER	irq_unique_handler[2];		/** 两个中断处理程序用于 IRQ_UNIQUE */
static WSN_IRQ_HANDLER	irq_share_handler[2][4];	/** 两个 IRQ_SHARE 中断互相各挂载 3 个处理程序 */


static WSN_VOID irq_early_process( WSN_U8 irq_num, WSN_VOID *irq_handler )
{	
	WSN_IRQ_HANDLER *handler = (WSN_IRQ_HANDLER *)irq_handler;
	WSN_TASK_TCB	*p_tcp = handler->bind_task;
	wsn_printf(" early process for irq_num : %d, binding task id : %d , priority : %d .\r\n", irq_num, p_tcp->task_id, p_tcp->priority );
#if 0
	switch( irq_num )
	{
		case KEY_UP_IRQ:
			BEEP=!BEEP;
			break;
		case KEY_DOWN_IRQ:
			LED1=!LED1;
			break;
		case KEY_LEFT_IRQ:
			LED0=!LED0;
			break;
		case KEY_RIGHT_IRQ:
			LED0=!LED0;
			LED1=!LED1;
			break;
		default:
			break;
	}	
#endif
}
static WSN_VOID irq_later_process( WSN_U8 irq_num, WSN_VOID *irq_handler )
{
	WSN_IRQ_HANDLER *handler = (WSN_IRQ_HANDLER *)irq_handler;
	WSN_TASK_TCB	*p_tcp = handler->bind_task;
	wsn_printf(" later process for irq_num : %d, binding task id : %d , priority : %d .\r\n", irq_num, p_tcp->task_id, p_tcp->priority );


}


static WSN_VOID irq1_task( WSN_VOID )
{
	irq_handler_init( &irq_unique_handler[0],irq_early_process,irq_later_process, (WSN_VOID *)&irq_unique_handler[0] );
	wsn_irq_request( KEY_1_IRQ, wsn_active_tcb, &irq_unique_handler[0]);


	while(1) {
		wsn_sleep( MSEC2TICKS(3000) );
		wsn_printf( "task %s is running.\r\n", __func__ );
	}
}

static WSN_VOID irq2_task( WSN_VOID )
{
	irq_handler_init( &irq_share_handler[0][0],irq_early_process,irq_later_process, (WSN_VOID *)&irq_share_handler[0][0] );
	wsn_irq_request( KEY_2_IRQ, wsn_active_tcb, &irq_share_handler[0][0]);

	while(1) {
		wsn_sleep( MSEC2TICKS(2000) );
		wsn_printf( "task %s is running.\r\n", __func__ );
	}
}


static WSN_VOID irq3_task( WSN_VOID )
{
	irq_handler_init( &irq_share_handler[0][1],(IRQ_EARLY_HANDLER)WSN_NULL,irq_later_process, (WSN_VOID *)&irq_share_handler[0][1] );
	wsn_irq_request( KEY_2_IRQ, wsn_active_tcb, &irq_share_handler[0][1]);


	while(1) {
		wsn_sleep( MSEC2TICKS(1000) );
		wsn_printf( "task %s is running.\r\n", __func__ );
	}
}


static WSN_VOID irq4_task( WSN_VOID )
{
	irq_handler_init( &irq_share_handler[0][2],(IRQ_EARLY_HANDLER)WSN_NULL,irq_later_process, (WSN_VOID *)&irq_share_handler[0][2] );
	wsn_irq_request( KEY_2_IRQ, wsn_active_tcb, &irq_share_handler[0][2]);


	while(1) {
		wsn_sleep( MSEC2TICKS(5000) );
		wsn_printf( "task %s is running.\r\n", __func__ );
	}
}


WSN_VOID wsn_irq_test()
{
	wsn_task_create( &test_tcb[1],(WSN_U8 *)"test1",  irq1_task, 1, test_stack[1], TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[2],(WSN_U8 *)"test1",  irq2_task, 3, test_stack[2], TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[3],(WSN_U8 *)"test1",  irq3_task, 4, test_stack[3], TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[4],(WSN_U8 *)"test1",  irq4_task, 2, test_stack[4], TASK_STACK_SIZE, WSN_NULL );

	wsn_irq_register( KEY_1_IRQ, KEY_1_IRQ, irq_enable, irq_disable, IRQ_UNIQUE );

	wsn_irq_register( KEY_2_IRQ, KEY_2_IRQ, irq_enable, irq_disable, IRQ_SHARE );
}

#endif

