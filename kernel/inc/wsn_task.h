/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_task.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_TASK_H_
#define WSN_TASK_H_


typedef	WSN_VOID (*WSN_TASK_CODE)( WSN_VOID  );

/*****************user API******************/
extern WSN_ERR_NO wsn_task_create( WSN_TASK_TCB *p_task_tcb, WSN_U8 *name, WSN_TASK_CODE p_task_code, WSN_U32 task_prio, PORT_STACK *p_task_stack_base, WSN_U16 task_stack_size, WSN_U16 time_slice );
/*******************************************/


extern WSN_TASK_TCB *get_active_tcb( WSN_VOID );
extern WSN_ERR_NO idle_task_create( WSN_VOID );

#if ( CONFIG_TASK_MONITOR > 0 )
/** initialize the all-task registry, called by wsn_os_init() before any task is created */
extern WSN_VOID task_registry_init( WSN_VOID );
#endif

extern WSN_ERR_NO task_create( WSN_TASK_TCB *p_task_tcb, WSN_U8 *name, WSN_TASK_CODE p_task_code, WSN_U32 task_prio, PORT_STACK *p_task_stack_base, WSN_U16 task_stack_size, WSN_U16 time_slice );
#if( CONFIG_MUTEX > 0 )
extern WSN_ERR_NO change_task_priority_no_sched( WSN_TASK_TCB *p_tcb, WSN_U32 new_prio );
#endif
#if( CONFIG_TASK_PRIORITY_CHANGE > 0 )
extern WSN_ERR_NO change_task_priority( WSN_TASK_TCB *p_tcb, WSN_U32 new_prio );
#endif
extern WSN_VOID task_insert_by_slice( LIST *list_head, WSN_TASK_TCB *p_tcp );
extern WSN_VOID add_ready_task( WSN_TASK_TCB *p_task_tcb );
extern WSN_VOID remove_ready_task( WSN_TASK_TCB *p_task_tcb);
extern WSN_VOID move_to_ready_list_end( WSN_TASK_TCB *p_tcb );
extern WSN_TASK_TCB *get_highest_tcb( WSN_VOID );


#endif/*WSN_TASK_H_*/

