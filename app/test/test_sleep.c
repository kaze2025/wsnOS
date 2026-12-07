/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: test_sleep.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/
#include "wsn_api.h"

#if ( GCC_EMULATE > 0 )
#define SLEEP_TASK_STACK_SIZE	16*1024u
#else
#define SLEEP_TASK_STACK_SIZE	128u
#endif

static WSN_TASK_TCB test_tcb[4];
static PORT_STACK test_stack[4][SLEEP_TASK_STACK_SIZE];



static WSN_VOID sleep2_task( WSN_VOID )
{
	while(1) {

	
		wsn_printf("%s begin sleeping.\r\n", __func__ );

		wsn_sleep( SEC2TICKS(2) );

		wsn_printf("%s sleeping finish.\r\n", __func__);
	}
}

static WSN_VOID sleep4_task( WSN_VOID )
{
	while(1) {

		wsn_printf("%s begin sleeping.\r\n", __func__);

		wsn_sleep( SEC2TICKS(4) );
		
		wsn_printf("%s sleeping finish.\r\n", __func__);
	}
}

static WSN_VOID sleep6_task( WSN_VOID )
{
	while(1) {

		wsn_printf("%s begin sleeping.\r\n", __func__);
		
		wsn_sleep( SEC2TICKS(6) );

		wsn_printf("%s sleeping finish.\r\n", __func__);
	}
}

static WSN_VOID sleep8_task( WSN_VOID )
{
	while(1) {

		wsn_printf("%s begin sleeping.\r\n", __func__);

		wsn_sleep( SEC2TICKS(8) );

		wsn_printf("%s sleeping finish.\r\n", __func__);
	}
}


 WSN_VOID wsn_sleep_test()
{
	wsn_task_create( &test_tcb[0],(WSN_U8 *)"test1",  sleep2_task, 4, test_stack[0], SLEEP_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[1],(WSN_U8 *)"test1",  sleep4_task, 3, test_stack[1], SLEEP_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[2],(WSN_U8 *)"test1",  sleep6_task, 2, test_stack[2], SLEEP_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[3],(WSN_U8 *)"test1",  sleep8_task, 1, test_stack[3], SLEEP_TASK_STACK_SIZE, WSN_NULL );
}

