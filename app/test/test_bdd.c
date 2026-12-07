#include "wsn_api.h"
#include "wsn_test.h"

/***************************************************************************
*	通过串口发送指令来控制灯设备的打开，控制，关闭
*	格式如下: 
*	SOT LED_NUM CMD             EOT
*	  a     1           o(open)         5
*	         2           1(ioctl 1)
*              3           0(ioctl 0)
*              4           c(close)
***************************************************************************/
typedef struct LED_CTL
{
	WSN_U8  *led;
	WSN_U32	cmd; 
}LED_CTL, *pLED_CTL;
static pLED_CTL led_ctl;


#if ( GCC_EMULATE > 0 )
#define BDD_TASK_STACK_SIZE	4*1024u
#else
#define BDD_TASK_STACK_SIZE	128u
#endif


static WSN_TASK_TCB 	bdd_tcb;
static PORT_STACK  		bdd_stack[BDD_TASK_STACK_SIZE];
static WSN_IRQ_HANDLER	uart_Rx_handler;		/** 两个中断处理函数，用于 IRQ_UNIQUE */
static CIRCLE_QUEUE		uart1_rx_cqueue;
static WSN_SEMAPHORE sem;



static WSN_U8 led_ctl_parser( WSN_U8 dat, pLED_CTL*led_ctl_ptr )
{
	static  WSN_U8 state = 0;

	switch( state ) {

	case 0:

		if( dat == 'a' ) {
			*led_ctl_ptr = (pLED_CTL)wsn_mem_alloc( wsn_sizeof(LED_CTL) );
		}
		state = 1;
		return 0;
		
	case 1:

		switch( dat ) {
			case '1':	(*led_ctl_ptr)->led = "led1to2-001";state = 2;break;
			case '2':	(*led_ctl_ptr)->led = "led1to2-002";state = 2;break;
			case '3':	(*led_ctl_ptr)->led = "led3";state = 2;break;
			case '4':	(*led_ctl_ptr)->led = "led4";state = 2;break;
			case 'v':	(*led_ctl_ptr)->led = "virtual_dev";state = 2;break;
			default:	wsn_mem_free( (WSN_U8 **)led_ctl_ptr );state = 0;break;
		}
		return 0;
	case 2:
		switch( dat ) {
			case 'o':(*led_ctl_ptr)->cmd = dat;state = 3;break;
			case 'c':(*led_ctl_ptr)->cmd = dat;state = 3;break;
			case '0':(*led_ctl_ptr)->cmd = dat;state = 3;break;	
			case '1':(*led_ctl_ptr)->cmd = dat;state = 3;break;	
			default:	wsn_mem_free( (WSN_U8 **)led_ctl_ptr );state = 0;break;
		}
		return 0;

	case 3:
		if( dat == '5' ) {
			state = 0;
			return 1;
		}else {
			wsn_mem_free( (WSN_U8 **)led_ctl_ptr );
			state = 0;
			return 0;
		}
	default:
		state = 0;
		return 0;
	}
}

static WSN_VOID uart1_Rx_early_process( WSN_U8 irq_num, WSN_VOID *irq_handler )
{	

	while( USART_GetFlagStatus(USART1, USART_IT_RXNE) == SET && \
			!cqueue_is_full( &uart1_rx_cqueue ) )
	{
		circle_queue_push( &uart1_rx_cqueue, USART_ReceiveData(USART1) );
	}

}

static WSN_VOID uart1_Rx_later_process( WSN_U8 irq_num, WSN_VOID *irq_handler )
{
	WSN_U8 dat;

	while( !cqueue_is_empty( &uart1_rx_cqueue ) ) 
	{	
		dat = cricle_queue_pop( &uart1_rx_cqueue );

		USART_SendData( USART1, dat );
//		while( USART_GetFlagStatus(USART1, USART_FLAG_TXE) != SET );	

		if( led_ctl_parser( dat, &led_ctl ) ) {
			
			wsn_semaphore_put( &sem, 1 );

		}
		

	}

}

static WSN_VOID task1( WSN_VOID )
{
	DEV_OPEN_ID led1_fid = ~0;
	DEV_OPEN_ID led2_fid = ~0;
	DEV_OPEN_ID led3_fid = ~0;
	DEV_OPEN_ID led4_fid = ~0;
	DEV_OPEN_ID vdev_fid = ~0;
	DEV_OPEN_ID *fid;


	WSN_U8 led_dev_path[50];
	WSN_U8 v_dev_path[50];

	CPU_SR_ALLOC();
	CPU_ENTER_CRITICAL();
	irq_handler_init( &uart_Rx_handler,uart1_Rx_early_process, uart1_Rx_later_process, WSN_NULL );
	wsn_irq_request( USART1_RX_IRQ, wsn_active_tcb, &uart_Rx_handler);
	wsn_semaphore_init( &sem, 0 );
	circle_queue_init( &uart1_rx_cqueue );
	wsn_strcpy("/vbus/ledbus-001/",led_dev_path , 17);
	wsn_strcpy("/vbus/",v_dev_path , 6);	
	wsn_printf("task1 is start...\r\n");
	CPU_EXIT_CRITICAL();

	while( 1 ) {
		wsn_semaphore_get( &sem, WSN_BLOCK_FOREVER );
	

		switch( led_ctl->cmd ) {
			case 'o': 
				wsn_printf(" led open.\r\n");
				
				if( wsn_strcmp( led_ctl->led,"virtual_dev") == 0 ){
					wsn_strcpy( led_ctl->led, &v_dev_path[6], wsn_strlen(led_ctl->led) );
					dev_open(v_dev_path,O_RDWR, &vdev_fid );
				}
				else if( wsn_strcmp( led_ctl->led,"led1to2-001") == 0 ) {
					wsn_strcpy( led_ctl->led, &led_dev_path[17], wsn_strlen(led_ctl->led) );
					dev_open(led_dev_path,O_RDWR, &led1_fid );
				
				}
				else if( wsn_strcmp( led_ctl->led,"led1to2-002") == 0 ) {
					wsn_strcpy( led_ctl->led, &led_dev_path[17], wsn_strlen(led_ctl->led) );
					dev_open(led_dev_path,O_RDWR, &led2_fid );
				
				}
				else if( wsn_strcmp( led_ctl->led,"led3") == 0 ) {
					wsn_strcpy( led_ctl->led, &led_dev_path[17], wsn_strlen(led_ctl->led) );
					dev_open(led_dev_path,O_RDWR, &led3_fid );
				
				}
				else if( wsn_strcmp( led_ctl->led,"led4") == 0 ) {
					wsn_strcpy( led_ctl->led, &led_dev_path[17], wsn_strlen(led_ctl->led) );
					dev_open(led_dev_path,O_RDWR, &led4_fid );
				
				}
				break;

				
			case 'c':
				wsn_printf(" led close.\r\n");
				if( wsn_strcmp( led_ctl->led,"virtual_dev") == 0 ){
					
					dev_close(vdev_fid );
				}
				else if( wsn_strcmp( led_ctl->led,"led1to2-001") == 0 ) {
					
					dev_close(led1_fid );
				
				}
				else if( wsn_strcmp( led_ctl->led,"led1to2-002") == 0 ) {
					
					dev_close(led2_fid );
				
				}
				else if( wsn_strcmp( led_ctl->led,"led3") == 0 ) {
					
					dev_close(led3_fid );
				
				}
				else if( wsn_strcmp( led_ctl->led,"led4") == 0 ) {
					
					dev_close(led4_fid );
				
				}
				break;

			case '0':
			case '1':
				wsn_printf(" led ioctl.\r\n");
				if( wsn_strcmp( led_ctl->led,"virtual_dev") == 0 ){
					
					dev_ioctl( vdev_fid, led_ctl->cmd - '0' , WSN_NULL );
				}
				else if( wsn_strcmp( led_ctl->led,"led1to2-001") == 0 ) {
					
					dev_ioctl( led1_fid, led_ctl->cmd - '0' , WSN_NULL );
				
				}
				else if( wsn_strcmp( led_ctl->led,"led1to2-002") == 0 ) {
					
					dev_ioctl( led2_fid, led_ctl->cmd - '0' , WSN_NULL );
				
				}
				else if( wsn_strcmp( led_ctl->led,"led3") == 0 ) {
					
					dev_ioctl( led3_fid, led_ctl->cmd - '0' , WSN_NULL );
				
				}
				else if( wsn_strcmp( led_ctl->led,"led4") == 0 ) {
					
					dev_ioctl( led4_fid, led_ctl->cmd - '0' , WSN_NULL );
				
				}
				break;

			default :
				break;
		}

		wsn_mem_free( (WSN_U8 **)(&led_ctl) );
	}
}


WSN_VOID test_bdd()
{
	wsn_led_bdd_init();
	
	wsn_task_create( &bdd_tcb,(WSN_U8 *)"test1",  task1, 1, bdd_stack, BDD_TASK_STACK_SIZE, WSN_NULL );
	wsn_irq_register( USART1_RX_IRQ, USART1_RX_IRQ, irq_enable, irq_disable, IRQ_UNIQUE );	
}










