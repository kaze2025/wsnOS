#include "wsn_api.h"


#if ( CONFIG_CIRCLE_QUEUE > 0  && CONFIG_MEM_MANAGE > 0 )

#define TEST_STRUCT		1

#if ( GCC_EMULATE > 0 )
#define TASK_STACK_SIZE	16*1024u
#else
#define TASK_STACK_SIZE	128u
#endif


static WSN_TASK_TCB 	tcb[2];
static PORT_STACK  		stack[2][TASK_STACK_SIZE];
static CIRCLE_QUEUE		uart1_rx_cqueue;

struct TEST
{
	int a;
	char b;
	char c;
	int d;
}test_struct_1, test_struct_2;

static WSN_VOID task1( WSN_VOID )
{

	static WSN_U8 cnt = 0;

	while(1) {

		if( !cqueue_is_full( &uart1_rx_cqueue ) ) {
		#if( TEST_STRUCT > 0 )
				test_struct_1.a = 1111;
				test_struct_1.b = 2;		
				test_struct_1.c = 3;
				test_struct_1.d = 2222;
				circle_queue_push( &uart1_rx_cqueue, (WSN_U8 *)&test_struct_1 );
		#else
				cnt++;
				circle_queue_push( &uart1_rx_cqueue, &cnt );
		#endif
			
		}
		else {
			wsn_sleep( MSEC2TICKS(1000));
		}
	}
}


static WSN_VOID task2( WSN_VOID )
{

		static WSN_U8 dat;
		static WSN_U8 first = 1;
		while(1) {

			if( !cqueue_is_empty( &uart1_rx_cqueue ) ) {

					if( first == 1 ) {
						wsn_printf("circle pop dat :\n");	
						first = 0;
					}
			#if( TEST_STRUCT > 0 )
					circle_queue_pop( &uart1_rx_cqueue, (WSN_U8 *)&test_struct_2 );
					wsn_printf("[%d,%d,%d,%d]",test_struct_2.a,test_struct_2.b,test_struct_2.c,test_struct_2.d);
					test_struct_2.a = 0;
					test_struct_2.b = 0;
					test_struct_2.c = 0;
					test_struct_2.d = 0;
			#else
					circle_queue_pop( &uart1_rx_cqueue, &dat );
					wsn_printf("%d ", dat);	
			#endif
			}
			else {
				wsn_printf("\n------------------------------------------\n");
				first = 1;
				wsn_sleep( MSEC2TICKS(1000) );
				
			}

		}

}


WSN_VOID wsn_cqueue_test()
{

	wsn_task_create( &tcb[0],(WSN_U8 *)"test1",  task1, 1, stack[0], TASK_STACK_SIZE, WSN_NULL );
	wsn_task_create( &tcb[1],(WSN_U8 *)"test2",  task2, 2, stack[1], TASK_STACK_SIZE, WSN_NULL );

#if( TEST_STRUCT > 0 )
		circle_queue_init( &uart1_rx_cqueue, 100, wsn_sizeof( struct TEST  )	);
#else
		circle_queue_init( &uart1_rx_cqueue, 100, wsn_sizeof( WSN_U8 )  );
#endif

}


#endif






