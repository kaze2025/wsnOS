#include "wsn_api.h"
#include "ff.h"



#define TASK_STACK_SIZE	128u

static WSN_TASK_TCB 	tcb[1];
static PORT_STACK  		stack[1][TASK_STACK_SIZE];

static FATFS g_fatfs;
static FIL g_fp;
static WSN_U32 wr_len;





static WSN_VOID task1( WSN_VOID )
{

	WSN_U8 state = 0;

	while( 1 ) {
		switch( state ) {

			case 0:
				if( f_mkdir("/mkdir") != FR_OK ) {
					wsn_printf( "! f_mkdir mkdir fail...\r\n" );
					state = 3;

				}else {
					state = 1;
				}			
				break;
			case 1:

				if( f_open( &g_fp, "/mkdir/b.txt", FA_CREATE_ALWAYS | FA_WRITE ) != FR_OK ) {
					wsn_printf( "! f_open /mkdir/b.txt fail...\r\n" );
					state = 10;
				}else {
					state = 2;

				}
				break;
			case 2:
				if( f_write( &g_fp, "我的天", wsn_strlen("我的天"), &wr_len ) != FR_OK ){
					wsn_printf( "! f_write mkdir/b.txt fail...\r\n" );
					f_close( &g_fp );
					state = 10;
				}else {
					if( wr_len !=  wsn_strlen("我的天") ){
						wsn_printf( "! f_write /wsn_mkdir/b.txt len not all...\r\n" );
						state = 3;
					}
					f_mkdir("/mkdir/test1");
					f_close( &g_fp );
					state = 3;
				}
				break;
				
			default:
				wsn_sleep( SEC2TICKS( 1 ) );
				wsn_printf( "task1 running...\r\n" );
				break;

		}
	}
}






WSN_VOID wsn_fatfs_test( WSN_VOID )
{

	wsn_task_create( &tcb[0],(WSN_U8 *)"test1",  task1, 1, stack[0], TASK_STACK_SIZE, WSN_NULL );

	
}









