/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_task_0.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_TASK_0_H_
#define WSN_TASK_0_H_

#define	TASK0_ACTIVE_SIGNAL		( 1 << 0 )
#define	TASK0_ACTIVE_TIMER		( 1 << 1 )


extern WSN_VOID os_task0_init( WSN_VOID );
extern WSN_VOID wsn_task0_task( WSN_VOID );



#endif /* WSN_TASK_0_H_ */


