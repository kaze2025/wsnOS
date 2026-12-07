#include "board.h"
////////////////////////////////////////////////////////////////////////////////// 	 
//���ʹ��ucos,����������ͷ�ļ�����.
//#if SYSTEM_SUPPORT_UCOS
//#include "includes.h"					//ucos ʹ��	  
//#endif
//////////////////////////////////////////////////////////////////////////////////	 
//������ֻ��ѧϰʹ�ã�δ���������ɣ��������������κ���;
//ALIENTEK STM32������
//ʹ��SysTick����ͨ����ģʽ���ӳٽ��й���
//����delay_us,delay_ms
//����ԭ��@ALIENTEK
//������̳:www.openedv.com
//�޸�����:2012/9/2
//�汾��V1.5
//��Ȩ���У�����ؾ���
//Copyright(C) �������������ӿƼ����޹�˾ 2009-2019
//All rights reserved
//********************************************************************************
//V1.2�޸�˵��
//�������ж��е��ó�����ѭ���Ĵ���
//��ֹ��ʱ��׼ȷ,����do while�ṹ!

//V1.3�޸�˵��
//�����˶�UCOSII��ʱ��֧��.
//���ʹ��ucosII,delay_init���Զ�����SYSTICK��ֵ,ʹ֮��ucos��TICKS_PER_SEC��Ӧ.
//delay_ms��delay_usҲ���������ucos�ĸ���.
//delay_us������ucos��ʹ��,����׼ȷ�Ⱥܸ�,����Ҫ����û��ռ�ö���Ķ�ʱ��.
//delay_ms��ucos��,���Ե���OSTimeDly����,��δ����ucosʱ,������delay_usʵ��,�Ӷ�׼ȷ��ʱ
//����������ʼ������,��������ucos֮��delay_ms������ʱ�ĳ���,ѡ��OSTimeDlyʵ�ֻ���delay_usʵ��.

//V1.4�޸�˵�� 20110929
//�޸���ʹ��ucos,����ucosδ������ʱ��,delay_ms���ж��޷���Ӧ��bug.
//V1.5�޸�˵�� 20120902
//��delay_us����ucos��������ֹ����ucos���delay_us��ִ�У����ܵ��µ���ʱ��׼��
////////////////////////////////////////////////////////////////////////////////// 	 
static u8  fac_us=0;//us��ʱ������
static u16 fac_ms=0;//ms��ʱ������

//systick�жϷ�����,ʹ��ucosʱ�õ�

void SysTick_Handler(void)
{
	static unsigned int msec_cnt = OS_MSEC_PER_SYSTICK;
	static WSN_U32 		tick_count; 	

	CPU_SR_ALLOC();
	
	if( 0 == --msec_cnt ) {	

		WSN_ENTER_INTERRUPT();

		
		msec_cnt = OS_MSEC_PER_SYSTICK;

		#if( CONFIG_IRQ_PATTERN > 0 )
		port_irq_process( SYSTICK_IRQ );	
		#else
		systick_process( WSN_NULL, (WSN_VOID *)WSN_NULL);
		#endif

		WSN_EXIT_INTERRUPT();
	} 
	

}


//��ʼ���ӳٺ���
//��ʹ��ucos��ʱ��,�˺������ʼ��ucos��ʱ�ӽ���
//SYSTICK��ʱ�ӹ̶�ΪHCLKʱ�ӵ�1/8
//SYSCLK:ϵͳʱ��
void systick_init( void )	 
{

	if ( SysTick_Config ( SystemCoreClock/1000UL ) ) /* Setup SysTick for 1 msec interrupts */
		while (1);									

}								    

//��ʱnus
//nusΪҪ��ʱ��us��.		    								   
void delay_us(u32 nus)
{		
	u32 ticks;
	u32 told,tnow,tcnt=0;
	u32 reload=SysTick->LOAD;	//LOAD��ֵ	 
	
	ticks=nus*fac_us; 			//��Ҫ�Ľ�����	  		 
	tcnt=0;

	WSN_SCHED_LOCK();				//��ֹucos���ȣ���ֹ���us��ʱ
	told=SysTick->VAL;        	//�ս���ʱ�ļ�����ֵ
	while(1)
	{
		tnow=SysTick->VAL;	
		if(tnow!=told)
		{	    
			if(tnow<told)tcnt+=told-tnow;//����ע��һ��SYSTICK��һ���ݼ��ļ������Ϳ�����.
			else tcnt+=reload-tnow+told;	    
			told=tnow;
			if(tcnt>=ticks)break;//ʱ�䳬��/����Ҫ�ӳٵ�ʱ��,���˳�.
		}  
	};
	WSN_SCHED_UNLOCK();			//����ucos���� 									    
}
//��ʱnms
//nms:Ҫ��ʱ��ms��
void delay_ms(u16 nms)
{	    		  
	if(nms>=fac_ms)//��ʱ��ʱ�����ucos������ʱ������ 
	{
		
		wsn_sleep(nms/fac_ms);//ucos��ʱ
	}
	nms%=fac_ms;			//ucos�Ѿ��޷��ṩ��ôС����ʱ��,������ͨ��ʽ��ʱ    

	delay_us((u32)(nms*1000));	//��ͨ��ʽ��ʱ 
}





void delay_ms_int(u16 nms)
{	 		  	  
	volatile unsigned int a = 10000;
	while( --nms ) {
		for( a = 10000; a > 0; a--);
	}
	
} 








