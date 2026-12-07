/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_tick.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_TICK_H_
#define	WSN_TICK_H_

#include "wsn_platform.h"      /* WSN_PLATFORM_* ：内核不自己判 _WIN32 */

#define wsn_get_ticks()		wsn_tick_count

#if WSN_PLATFORM_WINDOWS
/*
 * Windows simulator: the scheduler is cooperative, so wsn_tick_count only
 * moves when the idle task drains pending ticks.  A task that never blocks
 * (e.g. a JavaScript script in a busy loop) would see the clock standing
 * still.  The Windows BSP therefore derives this from the high-resolution
 * wall clock; every other port keeps the tick-count definition below.
 */
extern WSN_U32 wsn_get_msec( WSN_VOID );
#else
#define wsn_get_msec()		TICKS2MSEC( wsn_tick_count )
#endif

extern WSN_ERR_NO wsn_sleep( WSN_U32 dly );


extern WSN_VOID tick_list_init( WSN_VOID );
extern WSN_VOID tick_list_remove( WSN_TASK_TCB *p_tcb );
extern WSN_VOID tick_list_insert( WSN_TASK_TCB *p_tcb, WSN_U32 time );
extern WSN_VOID systick_process( WSN_U8 irq_num, WSN_VOID *arg );

#endif/*WSN_TICK_H_*/
