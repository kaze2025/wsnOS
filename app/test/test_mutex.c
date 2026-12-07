/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: test_mutex.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/
#include "wsn_api.h"



#if ( CONFIG_MUTEX > 0 && CONFIG_SEMAPHORE > 0 )

#if ( GCC_EMULATE > 0 )
#define MUTEX_TASK_STACK_SIZE	16*1024u
#else
#define MUTEX_TASK_STACK_SIZE	128u
#endif


static WSN_MUTEX test_mutex[2];
static WSN_SEMAPHORE	test_sem;
static WSN_TASK_TCB test_tcb[3];
static PORT_STACK test_stack[3][MUTEX_TASK_STACK_SIZE];



static WSN_VOID mutex_get_task1( WSN_VOID )
{

	WSN_ERR_NO err;

	wsn_mutex_init( &test_mutex[0], MUTEX_INHERIT_POLICY, 1 );
	wsn_mutex_init( &test_mutex[1], MUTEX_CEILING_POLICY, 5 );
	wsn_semaphore_init( &test_sem, 0 );

	while(1) {
		
		wsn_printf("mutex_get_task1 is running.\r\n");

		wsn_printf("mutex_get_task1 want to get the specify semaphore.\r\n");
		
		err = wsn_semaphore_get( &test_sem,  WSN_BLOCK_FOREVER );
		wsn_printf("mutex_get_task1 get the specify semaphore success.\r\n");

		wsn_printf("mutex_get_task1 want to get the MUTEX_INHERIT_POLICY mutex.\r\n");
		err = wsn_mutex_get( &test_mutex[0],  WSN_BLOCK_FOREVER );
		wsn_printf("mutex_get_task1 get the MUTEX_INHERIT_POLICY mutex success.\r\n");

		wsn_mutex_put( &test_mutex[0] );
	
	}
}

static WSN_VOID mutex_task2( WSN_VOID )
{

	while(1) {

		wsn_printf("mutex_task2 is running.\r\n");

		wsn_printf("mutex_task2 want to get the specify semaphore.\r\n");
		wsn_semaphore_get( &test_sem, WSN_BLOCK_FOREVER );
		wsn_printf("mutex_task2 get the specify semaphore success.\r\n");

		wsn_printf("mutex_get_task2 want to get the MUTEX_CEILING_POLICY mutex.\r\n");
		wsn_mutex_get( &test_mutex[1],  WSN_BLOCK_FOREVER );
		wsn_printf("mutex_get_task2 get the MUTEX_CEILING_POLICY mutex success.\r\n");

		wsn_mutex_put( &test_mutex[1] );
		
	}
}


static WSN_VOID mutex_get_task2( WSN_VOID )
{

	WSN_ERR_NO err;
	
	wsn_sleep( SEC2TICKS(1) );
	while(1) {

		
		
		wsn_printf("mutex_get_task2 is running.\r\n");

		wsn_printf("mutex_get_task2 want to get the MUTEX_INHERIT_POLICY mutex.\r\n");
		err = wsn_mutex_get( &test_mutex[0],  WSN_BLOCK_FOREVER );
		wsn_printf("mutex_get_task2 get the MUTEX_INHERIT_POLICY mutex success.\r\n");

		
		
		wsn_printf("mutex_get_task2 release the semaphore.\r\n");
		wsn_semaphore_put( &test_sem, 2 );
		
		wsn_printf("mutex_get_task2 want to get the MUTEX_CEILING_POLICY mutex.\r\n");
		err = wsn_mutex_get( &test_mutex[1],  WSN_BLOCK_FOREVER );
		wsn_printf("mutex_get_task2 get the MUTEX_CEILING_POLICY mutex success.\r\n");

		wsn_printf("mutex_get_task2 put the MUTEX_CEILING_POLICY mutex.\r\n");
		wsn_mutex_put( &test_mutex[1] );

		wsn_printf("mutex_get_task2 put the MUTEX_INHERIT_POLICY mutex.\r\n");
		wsn_mutex_put( &test_mutex[0] );
		
		
	}
}

WSN_VOID wsn_mutex_test()
{
	wsn_task_create( &test_tcb[0],(WSN_U8 *)"test1",  mutex_get_task1, 6, test_stack[0], MUTEX_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[1],(WSN_U8 *)"test1",  mutex_task2, 	7, test_stack[1], MUTEX_TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &test_tcb[2],(WSN_U8 *)"test1",  mutex_get_task2, 8, test_stack[2], MUTEX_TASK_STACK_SIZE, WSN_NULL );
}

#endif


