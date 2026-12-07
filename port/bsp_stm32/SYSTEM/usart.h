#ifndef __USART_H
#define __USART_H
#include "stdio.h"	
#include "system.h" 
//////////////////////////////////////////////////////////////////////////////////	 
//本程序只供学习使用，未经作者许可，不得用于其它任何用途
//Mini STM32开发板
//串口1初始化		   
//正点原子@ALIENTEK
//技术论坛:www.openedv.csom
//修改日期:2011/6/14
//版本：V1.4
//版权所有，盗版必究。
//Copyright(C) 正点原子 2009-2019
//All rights reserved
//********************************************************************************

//如果想串口中断接收，请不要注释以下宏定义
extern void USART1_config( u32 bound );
extern void USART2_config( u32 bound );


extern void USART1_IRQHandler(void);
extern void USART2_IRQHandler(void);


#endif


