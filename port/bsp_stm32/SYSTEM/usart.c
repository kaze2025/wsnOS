#include "board.h"
////////////////////////////////////////////////////////////////////////////////// 	 
//���ʹ��ucos,����������ͷ�ļ�����.
//#if SYSTEM_SUPPORT_UCOS
//#include "includes.h"					//ucos ʹ��	  
//#endif
//////////////////////////////////////////////////////////////////////////////////	 
//������ֻ��ѧϰʹ�ã�δ���������ɣ��������������κ���;
//ALIENTEK STM32������
//����1��ʼ��		   
//����ԭ��@ALIENTEK
//������̳:www.openedv.com
//�޸�����:2012/8/18
//�汾��V1.5
//��Ȩ���У�����ؾ���
//Copyright(C) �������������ӿƼ����޹�˾ 2009-2019
//All rights reserved
//********************************************************************************
//V1.3�޸�˵�� 
//֧����Ӧ��ͬƵ���µĴ��ڲ���������.
//�����˶�printf��֧��
//�����˴��ڽ��������.
//������printf��һ���ַ���ʧ��bug
//V1.4�޸�˵��
//1,�޸Ĵ��ڳ�ʼ��IO��bug
//2,�޸���USART_RX_STA,ʹ�ô����������ֽ���Ϊ2��14�η�
//3,������USART_REC_LEN,���ڶ��崮������������յ��ֽ���(������2��14�η�)
//4,�޸���EN_USART1_RX��ʹ�ܷ�ʽ
//V1.5�޸�˵��
//1,�����˶�UCOSII��֧��
////////////////////////////////////////////////////////////////////////////////// 	  
 

//////////////////////////////////////////////////////////////////
//�������´���,֧��printf����,������Ҫѡ��use MicroLIB	  
#if 1
#pragma import(__use_no_semihosting)             
//��׼����Ҫ��֧�ֺ���                 
struct __FILE 
{ 
	int handle; 

}; 

FILE __stdout;       
//����_sys_exit()�Ա���ʹ�ð�����ģʽ    
_sys_exit(int x) 
{ 
	x = x; 
} 
//�ض���fputc���� 
int fputc(int ch, FILE *f)
{  

	while((USART1->SR&0X40)==0);//ѭ������,ֱ���������   
    USART1->DR = (u8) ch; 
	while((USART1->SR&0X40)==0);//ѭ������,ֱ���������   	
	return ch;

}
#endif 

void USART1_config( u32 bound ) 
{
	USART_InitTypeDef USART_InitStructure;

	USART_InitStructure.USART_BaudRate = bound;
	USART_InitStructure.USART_WordLength = USART_WordLength_8b;
	USART_InitStructure.USART_StopBits = USART_StopBits_1;
	USART_InitStructure.USART_Parity = USART_Parity_No;
	USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
	USART_InitStructure.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;

	USART_Init(USART1, &USART_InitStructure);
	USART_Cmd(USART1, ENABLE);
	  


} 

void USART2_config( u32 bound ) 
{
	USART_InitTypeDef USART_InitStructure;

	USART_InitStructure.USART_BaudRate = bound;
	USART_InitStructure.USART_WordLength = USART_WordLength_8b;
	USART_InitStructure.USART_StopBits = USART_StopBits_1;
	USART_InitStructure.USART_Parity = USART_Parity_No;
	USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
	USART_InitStructure.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;

	USART_Init(USART2, &USART_InitStructure);
	USART_Cmd(USART2, ENABLE);

} 


/**
  * @brief  This function handles USARTy global interrupt request.
  * @param  None
  * @retval None
  */
void USART1_IRQHandler(void)
{

	CPU_SR_ALLOC();
	WSN_ENTER_INTERRUPT();
	if(USART_GetITStatus(USART1, USART_IT_RXNE) != RESET) {
		
		
		
		#if( CONFIG_IRQ_PATTERN > 0 )
			port_irq_process( USART1_RX_IRQ );

		#else
			wsn_printf("usart1 irq interrupt is happen...\r\n");
			//---------------------------------------- //
			//here do your interrupt handler                          //
			//----------------------------------------//
		#endif
		USART_ClearITPendingBit(USART1, USART_IT_RXNE); 

	}	
	WSN_EXIT_INTERRUPT();
}
	

		
/**
  * @brief	This function handles USARTy global interrupt request.
  * @param	None
  * @retval None
  */

void USART2_IRQHandler(void)
{
	CPU_SR_ALLOC();
	
	WSN_ENTER_INTERRUPT();
	
	if(USART_GetITStatus(USART2, USART_IT_RXNE) != RESET) {

		

		#if( CONFIG_IRQ_PATTERN > 0 )
			port_irq_process( USART2_RX_IRQ );
		
		#else
			wsn_printf(" UART2_RX_IRQ happen.\r\n");
			//---------------------------------------- //
			//here do your interrupt handler                          //
			//----------------------------------------//
		#endif
		USART_ClearITPendingBit(USART2, USART_IT_RXNE); 
	}	
	WSN_EXIT_INTERRUPT(); 
	
}



