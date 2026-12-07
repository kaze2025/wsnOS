/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: test_timer.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/
#include "wsn_api.h"

/*
 * 用于测试多个系统滴答轮回后是否正确处理，
 * 需要修改wsn_timer.c的wsn_timer_process()函数，
 * 还要修改wsn_tick.c的systick_event_handler函数
 * */

#if ( CONFIG_TIMER > 0 )

#if ( GCC_EMULATE > 0 )
#define TIMER_TASK_STACK_SIZE	16*1024u
#else
#define TIMER_TASK_STACK_SIZE	128u
#endif


static WSN_TIMER test_timer[4];
static WSN_TASK_TCB test_tcb[2];
static PORT_STACK test_stack[2][TIMER_TASK_STACK_SIZE];



static WSN_VOID handler7( WSN_VOID *data )
{
	static int i = 0;
	wsn_printf("7 seconds count timer is arrival handler.\r\n");

	if( ++i > 4 ){

		wsn_printf("unregister 4 seconds count timer.\r\n");
		wsn_timer_unregister( &test_timer[2] );

	}
	
}

static WSN_VOID handler4( WSN_VOID *data )
{
	wsn_printf("4 seconds count timer is arrival handler.\r\n");
}
static WSN_VOID handler2( WSN_VOID *data )
{
	wsn_printf("2 seconds count timer is arrival handler.\r\n");

}

static WSN_VOID handler5( WSN_VOID *data )
{

	wsn_printf("5 seconds count timer is arrival handler.\r\n");

}


static WSN_VOID timer_task1( WSN_VOID )
{
	wsn_printf("timer_task1 is running.\n");

	wsn_timer_init( &test_timer[0], handler7, (WSN_VOID *)WSN_NULL, SEC2TICKS(7) );
	wsn_timer_init( &test_timer[2], handler4, (WSN_VOID *)WSN_NULL, SEC2TICKS(4) );

//	wsn_timer_register( &test_timer[0], TIMER_TYPE_ONE_OFF);
//	wsn_timer_register( &test_timer[2], TIMER_TYPE_ONE_OFF);
	wsn_timer_register( &test_timer[0], TIMER_TYPE_CYCLE);
	wsn_timer_register( &test_timer[2], TIMER_TYPE_CYCLE);

	while(1) {
		wsn_sleep( SEC2TICKS(1) );

//		wsn_printf("timer_task1 is running.\r\n");
	}
}



static WSN_VOID timer_task2( WSN_VOID )
{
	wsn_printf("timer_task2 is running.\r\n");

	wsn_timer_init( &test_timer[1], handler2, (WSN_VOID *)WSN_NULL, SEC2TICKS(2) );
	wsn_timer_init( &test_timer[3], handler5, (WSN_VOID *)WSN_NULL, SEC2TICKS(5) );

	wsn_timer_register( &test_timer[1], TIMER_TYPE_CYCLE);
//	wsn_timer_register( &test_timer[3], TIMER_TYPE_CYCLE);
//	wsn_timer_register( &test_timer[1], TIMER_TYPE_ONE_OFF);
	wsn_timer_register( &test_timer[3], TIMER_TYPE_ONE_OFF);

	while(1) {

		wsn_sleep( SEC2TICKS(1) );

//		wsn_printf("timer_task2 is running.\r\n");
	}
}


WSN_VOID wsn_timer_test()
{
	wsn_task_create( &test_tcb[0],(WSN_U8 *)"test1",  timer_task1, 1, test_stack[0], TIMER_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[1],(WSN_U8 *)"test1",  timer_task2, 2, test_stack[1], TIMER_TASK_STACK_SIZE, WSN_NULL );

//	wsn_tick_count = 0xfffffffd;	//用于测试系统滴答跨过一个周期
}

#endif




