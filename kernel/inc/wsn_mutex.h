/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_mutex.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_MUTEX_H_
#define WSN_MUTEX_H_

typedef WSN_U8	MUTEX_POLICY;
enum
{
	MUTEX_INHERIT_POLICY,	/**< default */
	MUTEX_CEILING_POLICY,
	MUTEX_NONE_POLICY,
};//MUTEX_POLICY


typedef struct WSN_MUTEX{

	WSN_TASK_TCB		*hold_task;
	struct WSN_MUTEX	*mtx_list;
	LIST				block_list;
	WSN_U32				ceiling_prio;
	MUTEX_POLICY		policy;
	WSN_OBJ_TYPE		obj_type;

}WSN_MUTEX;



/*****************user API******************/
extern WSN_ERR_NO wsn_mutex_init( WSN_MUTEX *p_mutex, MUTEX_POLICY policy, WSN_U32 ceiling_prio );
extern WSN_ERR_NO wsn_mutex_get( WSN_MUTEX *p_mutex, WSN_U32 wait_option );
extern WSN_ERR_NO wsn_mutex_put( WSN_MUTEX *p_mutex );
extern WSN_ERR_NO wsn_mutex_delete( WSN_MUTEX *p_mutex );
/*******************************************/



#endif/*WSN_MUTEX_H_*/
