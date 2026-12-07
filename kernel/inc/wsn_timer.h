/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_timer.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#ifndef WSN_TIMER_H_
#define WSN_TIMER_H_



typedef WSN_VOID (*WSN_TIMER_FUNC)( WSN_VOID * );

typedef WSN_U8	TIMER_TYPE;
enum
{
	TIMER_TYPE_CYCLE,
	TIMER_TYPE_ONE_OFF,
};//TIMER_TYPE

typedef struct WSN_TIMER
{
	WSN_OBJ_TYPE	obj_type;
	WSN_U8			tmr_type;
	LIST 			tmr_list;
	WSN_VOID		*func_arg;
	WSN_TIMER_FUNC	tmr_func;
	WSN_U32			expires;	/** wsn_tick_count + ticks */
	WSN_U32			ticks;		/** ticks */
}WSN_TIMER;

/*****************user API******************/
extern WSN_ERR_NO wsn_timer_init( WSN_TIMER *p_timer, WSN_TIMER_FUNC func, WSN_VOID *func_arg, WSN_U32 ticks );
extern WSN_ERR_NO wsn_timer_register( WSN_TIMER *p_timer, TIMER_TYPE option );
extern WSN_ERR_NO wsn_timer_unregister( WSN_TIMER *p_timer );
/*******************************************/


extern WSN_VOID os_timer_init( WSN_VOID );
extern WSN_VOID wsn_timer_update( WSN_VOID );
extern WSN_VOID wsn_timer_process( WSN_VOID );


#endif /* WSN_TIMER_H_ */


