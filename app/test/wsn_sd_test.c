#include "wsn_api.h"



#define TASK_STACK_SIZE	128u

static WSN_TASK_TCB 	tcb[1];
static PORT_STACK  		stack[1][TASK_STACK_SIZE];

static WSN_U8 buf[512];


static WSN_VOID task1( WSN_VOID )
{
	DEV_OPEN_ID	dev_fid;
	int i = 0;

	dev_open("/vbus/spi_sd", O_RDWR, &dev_fid );

	dev_ioctl( dev_fid, 0, (WSN_VOID *)8192 );

	dev_read( dev_fid, buf, 512 );

	dev_close( dev_fid );

	wsn_printf("sector 8192 data:\r\n");
	for( i = 0; i < 512; i++){
		wsn_printf("%x ", buf[i] );
	}
	wsn_printf("\r\nEND\r\n");

	while( 1 ) {

	}
}






WSN_VOID wsn_sd_test( WSN_VOID )
{
	wsn_task_create( &tcb[0],(WSN_U8 *)"test1",  task1, 1, stack[0], TASK_STACK_SIZE, WSN_NULL );

	
}









