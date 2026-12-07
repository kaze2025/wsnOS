/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_pend.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#ifndef WSN_PEND_H_
#define WSN_PEND_H_


extern WSN_ERR_NO wsn_block_task( LIST *list_head, WSN_TASK_TCB *p_tcb, WSN_U32 timeout, WSN_BLOCK_TYPE block_type );
extern WSN_ERR_NO wsn_wakeup_task( WSN_TASK_TCB *p_tcb );


#endif /* WSN_PEND_H_ */
