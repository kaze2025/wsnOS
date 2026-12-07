#include "board.h"


//////////////////////////////////////////////////////////////////////////////////	 
//������ֻ��ѧϰʹ�ã�δ���������ɣ��������������κ���;
//ALIENTEKս��STM32������
//�ⲿ�ж� ��������	   
//����ԭ��@ALIENTEK
//������̳:www.openedv.com
//�޸�����:2012/9/3
//�汾��V1.0
//��Ȩ���У�����ؾ���
//Copyright(C) �������������ӿƼ����޹�˾ 2009-2019
//All rights reserved									  
//////////////////////////////////////////////////////////////////////////////////   



//�ⲿ�ж�0�������
void EXTIX_Init(void)
{

 	EXTI_InitTypeDef EXTI_InitStructure;
 	NVIC_InitTypeDef NVIC_InitStructure;

  	RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO,ENABLE);	//ʹ�ܸ��ù���ʱ��

	/* Connect EXTI9 Line to PB.09 pin */
	GPIO_EXTILineConfig(GPIO_PortSourceGPIOC, GPIO_PinSource6);
	GPIO_EXTILineConfig(GPIO_PortSourceGPIOD, GPIO_PinSource13);
	/* Configure EXTI9 line */
	EXTI_InitStructure.EXTI_Line = EXTI_Line6|EXTI_Line13;
	EXTI_InitStructure.EXTI_Mode = EXTI_Mode_Interrupt;
	EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Rising;
	EXTI_InitStructure.EXTI_LineCmd = ENABLE;
	EXTI_Init(&EXTI_InitStructure);

	#if ( CONFIG_IRQ_PATTERN == 0 )
	
	NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
	/* Enable and set EXTI9_5 Interrupt to the lowest priority */
	NVIC_InitStructure.NVIC_IRQChannel = EXTI9_5_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0x02;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0x03;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	
	NVIC_Init(&NVIC_InitStructure);
	NVIC_InitStructure.NVIC_IRQChannel = EXTI15_10_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0x02;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0x03;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	
	NVIC_Init(&NVIC_InitStructure);

	#endif

}


void EXTI9_5_IRQHandler(void)
{
	CPU_SR_ALLOC();
	WSN_ENTER_INTERRUPT();

	if( EXTI_GetITStatus(EXTI_Line6) != RESET ) {
		
		EXTI_ClearITPendingBit(EXTI_Line6); //���LINE2�ϵ��жϱ�־λ  

		#if( CONFIG_IRQ_PATTERN > 0 )
			port_irq_process( KEY_1_IRQ );
		#else
			wsn_printf(" KEY_LEFT_IRQ happen.\r\n");
		#endif

		
	}
	WSN_EXIT_INTERRUPT();
 
}

void EXTI15_10_IRQHandler(void)
{
	CPU_SR_ALLOC();		 
	WSN_ENTER_INTERRUPT();
	if( EXTI_GetITStatus(EXTI_Line13) != RESET ) {

		EXTI_ClearITPendingBit(EXTI_Line13); //���LINE3�ϵ��жϱ�־λ  

		#if( CONFIG_IRQ_PATTERN > 0 )
			port_irq_process( KEY_2_IRQ );
		#else
			wsn_printf(" KEY_DOWN_IRQ happen.\r\n");
		#endif
	}
	WSN_EXIT_INTERRUPT(); 
}


