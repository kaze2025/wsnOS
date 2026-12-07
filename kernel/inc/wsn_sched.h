/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_sched.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_SCHED_H_
#define WSN_SCHED_H_

extern WSN_ERR_NO wsn_task_sched( WSN_VOID );
/** the scheduler proper: the caller must already have interrupts masked
 *  (used by the critical-section macros, which keep them masked for the
 *  whole body and therefore cannot afford a second save/restore pair) */
extern WSN_ERR_NO wsn_task_sched_locked( WSN_VOID );
extern WSN_VOID wsn_int_exit( WSN_VOID );

#if ( CONFIG_TASK_MONITOR > 0 )
/** account the running time of the current task and start the next one's clock */
extern WSN_VOID task_runtime_switch( WSN_TASK_TCB *p_next );
#endif

#endif /*WSN_SCHED_H_*/
