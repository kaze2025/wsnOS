/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: test_signal.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/
#include "wsn_api.h"

#if ( CONFIG_ASYNC_SIGNAL > 0  && CONFIG_SEMAPHORE > 0 )

#if ( GCC_EMULATE > 0 )
#define SIG_TASK_STACK_SIZE	16*1024u
#else
#define SIG_TASK_STACK_SIZE	128u
#endif


#define 	MYSIGUSR1	4
#define		MYSIGUSR2	8

static WSN_SIGNAL_HANDLER test_handler[4];
static WSN_SEMAPHORE test_sem;
static WSN_TASK_TCB test_tcb[4];
static PORT_STACK test_stack[4][SIG_TASK_STACK_SIZE];

static	WSN_U32	signal_get_task1_id;
static	WSN_U32	signal_get_task2_id;



static WSN_VOID handler1( WSN_TASK_TCB *bind_task, WSN_VOID *data )
{
	
	signal_handler_init( &test_handler[0], handler1, data, bind_task );
	wsn_signal_register( MYSIGUSR1, &test_handler[0] );

	if( bind_task->task_id == signal_get_task1_id ) {

		wsn_printf( "signal_get_task1 get the signal:SIGUSR1\r\n" );
	}
}

static WSN_VOID handler2( WSN_TASK_TCB *bind_task, WSN_VOID *data )
{
	signal_handler_init( &test_handler[1], handler2, data, bind_task );
	wsn_signal_register( MYSIGUSR2, &test_handler[1] );

	if( bind_task->task_id == signal_get_task1_id ) {

		wsn_printf( "signal_get_task1 get the signal:SIGUSR2\r\n" );
	}
}




static WSN_VOID signal_get_task1( WSN_VOID )
{

	signal_handler_init( &test_handler[0], handler1, WSN_NULL, get_active_tcb() );
	wsn_signal_register( MYSIGUSR1, &test_handler[0] );

	signal_handler_init( &test_handler[1], handler2, WSN_NULL , get_active_tcb());
	wsn_signal_register( MYSIGUSR2, &test_handler[1] );

	signal_get_task1_id = get_active_tcb()->task_id;


	while(1) {
		wsn_printf("signal_get_task1 is running.\r\n");
		wsn_sleep( SEC2TICKS(2) );
	}

}

/** 测试由信号处理函数发送信号。 */
static WSN_VOID handler3( WSN_TASK_TCB *bind_task, WSN_VOID *data )
{
	signal_handler_init( &test_handler[2], handler3, data, bind_task );
	wsn_signal_register( MYSIGUSR1, &test_handler[2] );

	wsn_signal_sent( MYSIGUSR2 );

	if( bind_task->task_id == signal_get_task2_id ) {

		wsn_printf( "signal_get_task2 get the signal:SIGUSR1\r\n" );
	}
}

static WSN_VOID handler4( WSN_TASK_TCB *bind_task, WSN_VOID *data )
{
	signal_handler_init( &test_handler[3], handler4, data, bind_task );
	wsn_signal_register( MYSIGUSR2, &test_handler[3] );

	wsn_printf("singal_get_task2 put the semaphore.\r\n");
	wsn_semaphore_put( &test_sem, 1 );

	if( bind_task->task_id == signal_get_task2_id ) {

		wsn_printf( "signal_get_task2 get the signal:SIGUSR2\r\n" );
	}
}

static WSN_VOID signal_get_task2( WSN_VOID )
{

	signal_handler_init( &test_handler[2], handler3, WSN_NULL, get_active_tcb() );
	wsn_signal_register( MYSIGUSR1, &test_handler[2] );

	signal_handler_init( &test_handler[3], handler4, WSN_NULL, get_active_tcb() );
	wsn_signal_register( MYSIGUSR2, &test_handler[3] );

	signal_get_task2_id = get_active_tcb()->task_id;

	while(1) {
		
		wsn_printf("signal_get_task2 is running.\r\n");
		wsn_sleep( SEC2TICKS(2) );
	}

}

static WSN_VOID signal_sent_task( WSN_VOID )
{
	CPU_SR_ALLOC();

	wsn_printf("signal_sent_task is running.\r\n");
	while(1) {


		wsn_sleep( SEC2TICKS(2) );
		
		WSN_ENTER_CRITICAL();/** 测试调度器被禁用的情况 */

//		WSN_ENTER_INTERRUPT();/** 测试中断调度延迟 */

///		WSN_ENTER_INTERRUPT();/** 测试中断嵌套调度延迟 */

		wsn_signal_sent( MYSIGUSR1 );


//		WSN_EXIT_INTERRUPT();

//		WSN_EXIT_INTERRUPT();

		WSN_EXIT_CRITICAL();

		wsn_printf("signal_sent_task is running.\r\n");
		
	}
}


static WSN_VOID sem_get_task( WSN_VOID )
{

	WSN_ERR_NO err;

	wsn_semaphore_init( &test_sem, 0 );

	while(1) {

		wsn_printf("sem_get_task want to get the semaphore.\r\n");

		err = wsn_semaphore_get( &test_sem,  WSN_BLOCK_FOREVER );

		switch( err ) {

			case WSN_ERR_NON:
				wsn_printf("sem_get_task get the semaphore success.\r\n");
				break;
			case WSN_ERR_BLOCK_TIMEOUT:
				wsn_printf("sem_get_task get the semaphore timeout.\r\n");
				break;
			case WSN_ERR_OBJ_TYPE:
				wsn_printf("the semaphore which sem_get_task get is invalid.\r\n");
				break;
			default:
				wsn_printf("sem_get_task get semaphore err.\r\n");
				break;
		}
	}
}



WSN_VOID wsn_signal_test()
{
	wsn_task_create( &test_tcb[0],(WSN_U8 *)"test1",  signal_get_task1, 1, test_stack[0], SIG_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[1],(WSN_U8 *)"test1",  signal_get_task2, 2, test_stack[1], SIG_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[2],(WSN_U8 *)"test1",  sem_get_task,     3, test_stack[2], SIG_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[3],(WSN_U8 *)"test1",  signal_sent_task, 4, test_stack[3], SIG_TASK_STACK_SIZE, WSN_NULL );

}

#endif




