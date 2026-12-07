/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_msg_queue.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_MSG_H_
#define WSN_MSG_H_

typedef WSN_U8	MQUEUE_PLACE_POLICY;
enum
{
	MQUEUE_PLACE_BY_FIFO,
	MQUEUE_PLACE_BY_LIFO,
	MQUEUE_PLACE_BY_PRI_FIFO,
	MQUEUE_PLACE_BY_PRI_LIFO,

};//MQUEUE_PLACE_POLICY

typedef WSN_U8	WAKE_OPTION;
enum
{
	WAKE_ONE = 0,
	WAKE_ALL,
};//WAKE_OPTION

typedef struct WSN_MSG
{
	LIST 			msg_list;
	WSN_U32			msg_size;
	WSN_U32			msg_prio;
	WSN_VOID		*msg;

}WSN_MSG;

typedef struct WSN_MSG_QUEUE
{
	LIST						msg_list;
	LIST						block_list;
	MQUEUE_PLACE_POLICY			place_policy;		/** place policy */
	WSN_OBJ_TYPE				obj_type;

}WSN_MSG_QUEUE, *pWSN_MSG_QUEUE;

/*****************user API******************/
extern WSN_ERR_NO wsn_mqueue_init( WSN_MSG_QUEUE *mqueue, MQUEUE_PLACE_POLICY place_policy );
extern WSN_ERR_NO wsn_mqueue_get( WSN_MSG_QUEUE *mqueue, WSN_VOID **get_msg, WSN_U32 *msg_size, WSN_U32 wait_option );
extern WSN_ERR_NO wsn_mqueue_delete( WSN_MSG_QUEUE *mqueue );
extern WSN_ERR_NO wsn_mqueue_put( WSN_MSG_QUEUE *mqueue, WSN_VOID *put_msg, WSN_U32 msg_size, WSN_U32 prio, WAKE_OPTION is_wake_all);

/*******************************************/

extern WSN_VOID os_mquque_init( WSN_VOID );

#endif /* WSN_MSG_H_ */
