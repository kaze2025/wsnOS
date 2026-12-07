/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: test_eflags.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/

#include "wsn_api.h"

#if( CONFIG_EVENT_FLAGS > 0 )

#if ( GCC_EMULATE > 0 )
#define EFLAGS_TASK_STACK_SIZE	16*1024u
#else
#define EFLAGS_TASK_STACK_SIZE	128u
#endif


static PORT_STACK test_stack[4][EFLAGS_TASK_STACK_SIZE];


static WSN_EFLAGS event_flags;
static WSN_TASK_TCB test_tcb[4];

static WSN_VOID eflags_get_task( WSN_VOID )
{

	WSN_ERR_NO err;

	wsn_eflags_init( &event_flags, 0x00);

	while(1) {

		wsn_printf("flags_get_task is running.\r\n");

		wsn_printf("flags_get_task want to get the specify event flags.\r\n");

		err = wsn_eflags_get( &event_flags, (1<<0)|(1<<5)|(1<<30), EFLAGS_OPT_AND_CLEAR, WSN_BLOCK_FOREVER );

//		err = wsn_eflags_get( &event_flags, (1<<0)|(1<<5)|(1<<30), EFLAGS_OPT_AND_CLEAR, 2 );

//		err = wsn_eflags_get( &event_flags, (1<<0)|(1<<5)|(1<<30), EFLAGS_OPT_OR_CLEAR, WSN_BLOCK_FOREVER );

		if( err == WSN_ERR_NON ) {

			wsn_printf("flags_get_task get the specify event flags success.\r\n");
		}
		else if( err == WSN_ERR_BLOCK_TIMEOUT) {

			wsn_printf("flags_get_task get the specify event flags timeout.\r\n");
		}
		else if( err == WSN_ERR_OBJ_TYPE ) {
			wsn_printf("which event flags flags_get_task want to get is invalid.\r\n");
		}
		else {
			wsn_printf("flags_get_task get event flags err.\r\n");
		}

		if( event_flags.eflags == 0x00 ) {

			wsn_printf("flags had be clear.\r\n");
		}
		
		wsn_sleep( SEC2TICKS(1) );
	}
}

static WSN_VOID eflags_set1_task( WSN_VOID )
{

	while(1) {

		wsn_printf("flags_set1_task is running.\r\n");

		wsn_eflags_set( &event_flags, (1<<0), EFLAGS_OPT_OR);

		wsn_printf("flags_set1_task set the event flag success.\r\n");

		wsn_sleep( SEC2TICKS(3) );
	}
}

static WSN_VOID eflags_set2_task( WSN_VOID )
{

	while(1) {

		wsn_printf("flags_set2_task is running.\r\n");

		wsn_eflags_set( &event_flags, (1<<5), EFLAGS_OPT_OR);

		wsn_printf("flags_set2_task set the event flag success.\r\n");

		wsn_sleep( SEC2TICKS(3) );
	}
}

static WSN_VOID eflags_set3_task( WSN_VOID )
{
	CPU_SR_ALLOC();

	while(1) {

		wsn_printf("flags_set3_task is running.\r\n");

		WSN_ENTER_CRITICAL();/** 测试调度器被禁用时的表现 */

//		WSN_ENTER_INTERRUPT();/** 测试中断中的调度延迟 */

//		WSN_ENTER_INTERRUPT();/** 测试中断嵌套时的调度延迟 */



		wsn_eflags_set( &event_flags, (1<<30), EFLAGS_OPT_OR);

//		wsn_eflags_delete( &event_flags );

		wsn_printf("flags_set3_task set the event flag success.\r\n");



//		WSN_EXIT_INTERRUPT();

//		WSN_EXIT_INTERRUPT();

		WSN_EXIT_CRITICAL();

		wsn_sleep( SEC2TICKS(3) );
	}
}


 WSN_VOID wsn_eflags_test()
{
	wsn_task_create( &test_tcb[0], (WSN_U8 *)"test1", eflags_get_task,  1, test_stack[0], EFLAGS_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[1], (WSN_U8 *)"test2",  eflags_set1_task, 2, test_stack[1], EFLAGS_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[2], (WSN_U8 *)"test3", eflags_set2_task, 3, test_stack[2], EFLAGS_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[3], (WSN_U8 *)"test4",  eflags_set3_task, 4, test_stack[3], EFLAGS_TASK_STACK_SIZE, WSN_NULL );
}

#endif



