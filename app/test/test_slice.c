/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: test_slice.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/
#include "wsn_api.h"


#if ( CONFIG_ROUND_ROBIN > 0 )

#if ( GCC_EMULATE > 0 )
#define SLICE_TASK_STACK_SIZE	16*1024u
#else
#define SLICE_TASK_STACK_SIZE	128u
#endif


static WSN_TASK_TCB test_tcb[4];
static PORT_STACK test_stack[4][SLICE_TASK_STACK_SIZE];

static WSN_VOID slice_task1( WSN_VOID )
{
	while(1) {
		//wsn_printf("%s is running.\r\n", __func__);
		wsn_printf("1");
	}
}

static WSN_VOID slice_task2( WSN_VOID )
{
	while(1) {

		//wsn_printf("%s is running.\r\n", __func__);
		wsn_printf("2");

	}
}

static WSN_VOID slice_task3( WSN_VOID )
{
	while(1) {

		//wsn_printf("%s is running.\r\n", __func__);
		wsn_printf("3");

	}
}

static WSN_VOID slice_task4( WSN_VOID )
{
	while(1) {

		//wsn_printf("%s is running.\r\n", __func__);
		wsn_printf("4");
	}
}


WSN_VOID wsn_slice_test()
{
	wsn_task_create( &test_tcb[0],(WSN_U8 *)"test1",  slice_task1, 5, test_stack[0], SLICE_TASK_STACK_SIZE, 200 );
	wsn_task_create( &test_tcb[1],(WSN_U8 *)"test1",  slice_task2, 5, test_stack[1], SLICE_TASK_STACK_SIZE, 200 );
	wsn_task_create( &test_tcb[2],(WSN_U8 *)"test1",  slice_task3, 5, test_stack[2], SLICE_TASK_STACK_SIZE, 200 );
	wsn_task_create( &test_tcb[3],(WSN_U8 *)"test1",  slice_task4, 5, test_stack[3], SLICE_TASK_STACK_SIZE, 200 );
}

#endif


