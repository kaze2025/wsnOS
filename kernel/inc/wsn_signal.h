/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_signal.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_SIGNAL_H_
#define WSN_SIGNAL_H_


typedef WSN_VOID (*WSN_SIGNAL_FUNC)( WSN_TASK_TCB *, WSN_VOID * );

typedef struct WSN_SIGNAL_HANDLER
{
	LIST 			hdl_list;
	WSN_TASK_TCB	*bind_tcb;
	WSN_VOID		*func_arg;
	WSN_SIGNAL_FUNC sig_func;
	WSN_OBJ_TYPE	obj_type;
}WSN_SIGNAL_HANDLER;

typedef struct WSN_SIGNAL_SET
{
	WSN_U32		signal[CONFIG_ACTIVE_SIGNAL_MAX];
	WSN_U32		*signal_get;
	WSN_U32		*signal_put;
	WSN_U8		active_num;

}WSN_SIGNAL_SET;


/*****************user API******************/
extern WSN_ERR_NO signal_handler_init(WSN_SIGNAL_HANDLER *handler_struct,WSN_SIGNAL_FUNC handler, WSN_VOID *func_arg ,WSN_TASK_TCB *bind_task );
extern WSN_ERR_NO wsn_signal_register( WSN_U8 signal, WSN_SIGNAL_HANDLER *handler );
extern WSN_VOID wsn_signal_unregister(  WSN_U8 signal );
extern WSN_ERR_NO wsn_signal_sent( WSN_U8 signal );
/*******************************************/

extern WSN_VOID os_signal_init( WSN_VOID );
extern WSN_VOID wsn_signal_process( WSN_VOID );


#endif /* WSN_SIGNAL_H_ */


