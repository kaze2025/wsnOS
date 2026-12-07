/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: test_sem.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/
#include "wsn_api.h"

#if ( CONFIG_SEMAPHORE > 0 )

#if ( GCC_EMULATE > 0 )
#define SEM_TASK_STACK_SIZE	16*1024u
#else
#define SEM_TASK_STACK_SIZE	128u
#endif


static WSN_SEMAPHORE test_sem[2];
static WSN_TASK_TCB test_tcb[3];
static PORT_STACK test_stack[3][SEM_TASK_STACK_SIZE];



static WSN_VOID sem_get_task1( WSN_VOID )
{

	WSN_ERR_NO err;

	wsn_semaphore_init( &test_sem[0], 0 );

	while(1) {

		wsn_printf("sem_get_task1 is running.\r\n");

		wsn_printf("sem_get_task1 want to get the semaphore.\r\n");

		err = wsn_semaphore_get( &test_sem[0],  WSN_BLOCK_FOREVER );

		switch( err ) {

			case WSN_ERR_NON:
				wsn_printf("sem_get_task1 get the semaphore success.\r\n");
				break;
			case WSN_ERR_BLOCK_TIMEOUT:
				wsn_printf("sem_get_task1 get the semaphore timeout.\r\n");
				break;
			case WSN_ERR_OBJ_TYPE:

				wsn_printf("the semaphore which sem_get_task1 get is invalid.\r\n");
				wsn_sleep( SEC2TICKS(5) );
				break;
			default:
				wsn_printf("sem_get_task1 get semaphore err.\r\n");
				break;
		}
	}
}

static WSN_VOID sem_get_task2( WSN_VOID )
{

	WSN_ERR_NO err;

	while(1) {

		wsn_printf("sem_get_task2 is running.\r\n");

		wsn_printf("sem_get_task2 want to get the semaphore.\r\n");

		err = wsn_semaphore_get( &test_sem[0],  WSN_BLOCK_FOREVER );

		switch( err ) {

			case WSN_ERR_NON:
				wsn_printf("sem_get_task2 get the semaphore success.\r\n");
				break;
			case WSN_ERR_BLOCK_TIMEOUT:
				wsn_printf("sem_get_task2 get the semaphore timeout.\r\n");
				break;
			case WSN_ERR_OBJ_TYPE:

				wsn_printf("the semaphore which sem_get_task2 get is invalid.\r\n");
				wsn_sleep( SEC2TICKS(5) );
				break;
			default:
				wsn_printf("sem_get_task2 get semaphore err.\r\n");
				break;
		}
	}
}


static WSN_VOID sem_put_task1( WSN_VOID )
{
	CPU_SR_ALLOC();
	wsn_sleep( SEC2TICKS(1) );	
	
	while(1) {

		wsn_printf("sem_put_task1 is running.\r\n");


		WSN_ENTER_CRITICAL();//测试调度器被禁用时的表现

		wsn_printf("sem_put_task1 put the semaphore.\r\n");
		wsn_semaphore_put( &test_sem[0], 1 );

		wsn_printf("sem_put_task1 put the semaphore again.\r\n");
		wsn_semaphore_put( &test_sem[0], 1 );

//		wsn_semaphore_put_all( &test_sem[0]);
//		wsn_semaphore_delete( &test_sem[0] );

		WSN_EXIT_CRITICAL();


		wsn_sleep( SEC2TICKS(3) );
	}
}


WSN_VOID wsn_sem_test()
{
	wsn_task_create( &test_tcb[0],(WSN_U8 *)"test1",  sem_get_task1, 4, test_stack[0], SEM_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[1],(WSN_U8 *)"test1",  sem_get_task2, 5, test_stack[1], SEM_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[2],(WSN_U8 *)"test1",  sem_put_task1, 6, test_stack[2], SEM_TASK_STACK_SIZE, WSN_NULL );
}

#endif


