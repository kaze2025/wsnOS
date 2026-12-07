/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: test_mqueue.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/
#include "wsn_api.h"

#include <string.h>

#if ( CONFIG_MSG_QUEUE > 0 )

#if ( GCC_EMULATE > 0 )
#define MQUEUE_TASK_STACK_SIZE	16*1024u
#else
#define MQUEUE_TASK_STACK_SIZE	128u
#endif

static WSN_MSG_QUEUE test_mqueue;
static WSN_TASK_TCB test_tcb[4];
static PORT_STACK test_stack[3][MQUEUE_TASK_STACK_SIZE];


 WSN_U8 *msg  = "I'm the message which sent form msg_put_task1!!";

WSN_U8 *msg1  = "I'm the message which sent form msg_put_task2, the priority is 1!!";

WSN_U8 *msg2  = "I'm the message which sent form msg_put_task2, the priority is 2!!";

WSN_U8 *msg3  = "I'm the message which sent form msg_put_task2, the priority is 3!!";

WSN_VOID printf_msg( const WSN_U8 *get_msg )
{
	wsn_printf("%s\r\n", get_msg );
	return;
}




static WSN_VOID msg_get_task1( WSN_VOID )
{

	WSN_ERR_NO err = WSN_ERR_NON;
	WSN_VOID *get_msg  = WSN_NULL;
	WSN_U32 msg_size = 0;

	wsn_mqueue_init( &test_mqueue, MQUEUE_PLACE_BY_PRI_FIFO );

	while(1) {

		wsn_printf("msg_get_task1 is running.\r\n");

		wsn_printf("msg_get_task1 want to get message.\r\n");

		err = wsn_mqueue_get( &test_mqueue, &get_msg, &msg_size, WSN_BLOCK_FOREVER );

		switch( err ) {

			case WSN_ERR_NON:

				wsn_printf("msg_get_task1 get the message success.\r\n");

				printf_msg( get_msg );

				break;
			case WSN_ERR_BLOCK_TIMEOUT:
				wsn_printf("msg_get_task1 get the message timeout.\r\n");
				break;
			case WSN_ERR_OBJ_TYPE:

				wsn_printf("the message queue which msg_get_task1 get is invalid.\r\n");
				wsn_sleep( SEC2TICKS(5) );
				break;
			case WSN_ERR_MQUEUE_DELETE:

				wsn_printf("the message queue which sem_get_task1 get is deleted.\r\n");
				wsn_sleep( SEC2TICKS(5) );
				break;
			default:
				wsn_printf("sem_get_task1 get message err.\r\n");
				break;
		}
	}
}



static WSN_VOID msg_get_task2( WSN_VOID )
{

	WSN_ERR_NO err = WSN_ERR_NON;
	WSN_VOID *get_msg = WSN_NULL;
	WSN_U32 msg_size = 0;

	while(1) {

		wsn_printf("msg_get_task2 is running.\r\n");

		wsn_printf("msg_get_task2 want to get message.\r\n");

		err = wsn_mqueue_get( &test_mqueue, &get_msg, &msg_size, WSN_BLOCK_FOREVER );

		switch( err ) {

			case WSN_ERR_NON:

				wsn_printf("msg_get_task2 get the message success.\r\n");

				printf_msg( get_msg );
				break;

			case WSN_ERR_BLOCK_TIMEOUT:
				wsn_printf("msg_get_task2 get the message timeout.\r\n");
				wsn_sleep( SEC2TICKS(2) );
				break;
			case WSN_ERR_OBJ_TYPE:

				wsn_printf("the message queue which msg_get_task2 get is invalid.\r\n");
				wsn_sleep( SEC2TICKS(5) );
				break;
			case WSN_ERR_MQUEUE_DELETE:

				wsn_printf("the message queue which sem_get_task2 get is deleted.\r\n");
				wsn_sleep( SEC2TICKS(5) );
				break;
			default:
				wsn_printf("sem_get_task2 get message err.\r\n");
				break;
		}
	}
}

static WSN_VOID msg_put_task1( WSN_VOID )
{

	WSN_ERR_NO err = WSN_ERR_NON;

	while(1) {

		wsn_printf("msg_put_task1 is running.\r\n");

		err = wsn_mqueue_put( &test_mqueue, msg, strlen(msg), 0, WAKE_ALL );

		wsn_printf("msg_put_task1 is runing.\r\n");
		wsn_sleep( SEC2TICKS(2) );
	}
}


static WSN_VOID msg_put_task2( WSN_VOID )
{
	WSN_ERR_NO err = WSN_ERR_NON;
	CPU_SR_ALLOC();

	while(1) {


		wsn_printf("msg_put_task2 is running.\r\n");


//		WSN_ENTER_INTERRUPT();/** 测试中断调度延迟 */

//		WSN_ENTER_INTERRUPT();/** 测试中断嵌套调度延迟 */

		WSN_ENTER_CRITICAL();/** 测试调度器被禁用的情况 */



		wsn_printf("msg_put_task2 send the msg3,the first message will be get for the block task, if not block task ,message will be sort by priority.\r\n");
		wsn_mqueue_put( &test_mqueue, msg3, strlen(msg3), 3, WAKE_ONE);
		wsn_printf("msg_put_task2 send the msg2\r\n");
		wsn_mqueue_put( &test_mqueue, msg2, strlen(msg2), 2, WAKE_ONE );
		wsn_printf("msg_put_task2 send the msg1\r\n");
		wsn_mqueue_put( &test_mqueue, msg1, strlen(msg1), 1, WAKE_ONE );


//		wsn_printf("msg_put_task2 send the msg3,wake up all block task.\n");
//		wsn_mqueue_put( &test_mqueue,msg3, wsn_strlen(msg3), 3, WAKE_ALL );
//		wsn_mqueue_delete( &test_mqueue );

		WSN_EXIT_CRITICAL();

//		WSN_EXIT_INTERRUPT();

//		WSN_EXIT_INTERRUPT();

		wsn_sleep( SEC2TICKS(2) );
	}
}


WSN_VOID wsn_mqueue_test()
{
	wsn_task_create( &test_tcb[0],(WSN_U8 *)"test1",  msg_get_task1, 1, test_stack[0], MQUEUE_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[1],(WSN_U8 *)"test1",  msg_get_task2, 2, test_stack[1], MQUEUE_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[2],(WSN_U8 *)"test1",  msg_put_task1, 3, test_stack[2], MQUEUE_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[3],(WSN_U8 *)"test1",  msg_put_task2, 4, test_stack[3], MQUEUE_TASK_STACK_SIZE, WSN_NULL );
}


#endif


