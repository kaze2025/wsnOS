/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_sem.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_SEM_H_
#define WSN_SEM_H_



typedef struct WSN_SEMAPHORE{

	LIST			block_list;
	WSN_U32			count;
	WSN_OBJ_TYPE	obj_type;

}WSN_SEMAPHORE;

/*****************user API******************/
extern WSN_ERR_NO wsn_semaphore_init( WSN_SEMAPHORE *p_semaphore, WSN_U32 init_count );
extern WSN_ERR_NO wsn_semaphore_get( WSN_SEMAPHORE *p_semaphore, WSN_U32 wait_option );
extern WSN_ERR_NO wsn_semaphore_put( WSN_SEMAPHORE *p_semaphore, WSN_U32 number );
extern WSN_ERR_NO wsn_semaphore_put_all( WSN_SEMAPHORE *p_semaphore );
#if( CONFIG_OBJ_DELETE > 0 )
extern WSN_ERR_NO wsn_semaphore_delete( WSN_SEMAPHORE *p_semaphore );
#endif
/*******************************************/



#endif/*WSN_SEM_H_*/
