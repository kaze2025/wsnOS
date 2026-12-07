#include "board.h"








WSN_BOOL hc05_sent_cmd( WSN_U8 *cmd )
{
	int i = 0;
	int len = wsn_strlen( cmd ) - 1;
	WSN_BOOL res;
	HC05_INTER_AT_MODE();
	delay_ms_int( 100 );
	while( len-- ){
		USART_SendData( USART2, cmd[i++] );
		while( USART_GetFlagStatus(USART2, USART_FLAG_TXE) != SET );			
	}
	HC05_EXIT_AT_MODE();
	delay_ms_int( 100 );

	return WSN_TRUE;
	
}





void bsp_init( void )
{
	int i = 0;
	SystemInit();

//	NVIC_Configuration();

	GPIO_Configuration();



	USART1_config(115200);


	USART2_config(9600);
	hc05_sent_cmd( "AT+UART=115200,0,0\r\n" );
	hc05_sent_cmd( "at+reset\r\n" );
	USART2_config(115200);

	

	systick_init( );	     //ϵͳ�δ��ʼ��
	
	KEY_Init();         	//��ʼ���밴�����ӵ�Ӳ���ӿ�
	EXTIX_Init();		 	//�ⲿ�жϳ�ʼ��	
	

//	LED_Init();		  	 //��ʼ����LED���ӵ�Ӳ���ӿ�
//	BEEP_Init();         	//��ʼ���������˿�


}


void cpu_systick_irq_enable( unsigned char irq_num )
{ 
	cpu_printf(" systick interrupt is enable...\r\n");
	SysTick->CTRL|=SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_TICKINT_Msk;   	//����SYSTICK 
}
void cpu_systick_irq_disable( unsigned char irq_num )
{
	SysTick->CTRL &=~SysTick_CTRL_ENABLE_Msk;
	SysTick->CTRL &=~SysTick_CTRL_TICKINT_Msk;
}

#if ( CONFIG_IRQ_PATTERN > 0 )
void irq_enable( unsigned char irq_num )
{

 	NVIC_InitTypeDef NVIC_InitStructure;
	
	switch( irq_num ) {

		case KEY_1_IRQ:
			NVIC_InitStructure.NVIC_IRQChannel = EXTI9_5_IRQn;			//ʹ�ܰ���WK_UP���ڵ��ⲿ�ж�ͨ��
			NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0x02;	//��ռ���ȼ�2�� 
			NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0x03;					//�����ȼ�3
			NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE; 							//ʹ���ⲿ�ж�ͨ��
			NVIC_Init(&NVIC_InitStructure); 

			break;
		case KEY_2_IRQ:
			NVIC_InitStructure.NVIC_IRQChannel = EXTI15_10_IRQn;			//ʹ�ܰ���KEY1���ڵ��ⲿ�ж�ͨ��
			NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0x02;	//��ռ���ȼ�2 
			NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0x01;					//�����ȼ�1 
			NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE; 							//ʹ���ⲿ�ж�ͨ��
			NVIC_Init(&NVIC_InitStructure); 

			break;
		case USART1_RX_IRQ:
			wsn_printf(" USART1_RX_IRQ irq enable.\r\n");
				
			/* Enable the USARTy Interrupt */
			NVIC_InitStructure.NVIC_IRQChannel = USART1_IRQn;
			NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 1;
			NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0;
			NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
			NVIC_Init(&NVIC_InitStructure);
			USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);

			break;
		case USART2_RX_IRQ:
			wsn_printf("USART2_RX_IRQ irq enable.\r\n");
			NVIC_InitStructure.NVIC_IRQChannel = USART2_IRQn;
			NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 1;
			NVIC_InitStructure.NVIC_IRQChannelSubPriority = 1;
			NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
			NVIC_Init(&NVIC_InitStructure);

			USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);
			break;
/*			case SPI_SD_RX_IRQ:
		wsn_printf("SPI_SD_RX_IRQ irq enable.\r\n");
			NVIC_InitStructure.NVIC_IRQChannel = SPI3_IRQn;
	        NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0;
	        NVIC_InitStructure.NVIC_IRQChannelSubPriority = 2;
	        NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE; 
       		NVIC_Init(&NVIC_InitStructure);
			SPI_I2S_ITConfig(SPI3,SPI_I2S_IT_RXNE,ENABLE);
			break;

		case SPI_SD_TX_IRQ:
			wsn_printf("SPI_SD_IRQ irq enable.\r\n");
			NVIC_InitStructure.NVIC_IRQChannel = SPI3_IRQn;
	        NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0;
	        NVIC_InitStructure.NVIC_IRQChannelSubPriority = 2;
	        NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE; 
       		NVIC_Init(&NVIC_InitStructure);
			SPI_I2S_ITConfig(SPI3,SPI_I2S_IT_TXE,ENABLE);

			break;
*/		default:
			return;
	}
	

}

void irq_disable( unsigned char irq_num )
{
 	NVIC_InitTypeDef NVIC_InitStructure;
	switch( irq_num ) {

		case KEY_1_IRQ:
			NVIC_InitStructure.NVIC_IRQChannel = EXTI9_5_IRQn;			//ʹ�ܰ���WK_UP���ڵ��ⲿ�ж�ͨ��
			NVIC_InitStructure.NVIC_IRQChannelCmd = DISABLE;								//ʹ���ⲿ�ж�ͨ��
			NVIC_Init(&NVIC_InitStructure); 

			break;
		case KEY_2_IRQ:
			NVIC_InitStructure.NVIC_IRQChannel = EXTI15_10_IRQn;			//ʹ�ܰ���KEY1���ڵ��ⲿ�ж�ͨ��
			NVIC_InitStructure.NVIC_IRQChannelCmd = DISABLE;								//ʹ���ⲿ�ж�ͨ��
			NVIC_Init(&NVIC_InitStructure); 

			break;
		case USART1_RX_IRQ:
			USART_ITConfig(USART1, USART_IT_RXNE, DISABLE);
			break;
		case USART2_RX_IRQ:
			USART_ITConfig(USART2, USART_IT_RXNE, DISABLE);
			break;
		case SPI_SD_RX_IRQ:
			SPI_I2S_ITConfig(SPI3,SPI_I2S_IT_RXNE,DISABLE);
			break;
		case SPI_SD_TX_IRQ:
			SPI_I2S_ITConfig(SPI3,SPI_I2S_IT_TXE,DISABLE);
			break;

		default:
			return;
	}
	

}
#endif



