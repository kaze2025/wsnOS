/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_sem.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

#if( CONFIG_SEMAPHORE > 0 )

static WSN_ERR_NO semaphore_put( WSN_SEMAPHORE *p_semaphore, WSN_U32 number );
#if( CONFIG_OBJ_DELETE > 0 )
static WSN_ERR_NO semaphore_delete( WSN_SEMAPHORE *p_semaphore );
#endif

/**********************************************************************************
 * initialize a semaphore
 *
 * @param p_semaphore		:the semaphore instance pointer which will be initialize
 *
 * @param init_count		:the semaphore's resource count
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_semaphore_init( WSN_SEMAPHORE *p_semaphore, WSN_U32 init_count )
{
	if( p_semaphore == WSN_NULL )
		return WSN_ERR_PARAM;

	p_semaphore->obj_type = OBJ_SEMAPHORE;
	p_semaphore->count = init_count;
	list_init( &p_semaphore->block_list );

	return WSN_ERR_NON;
}


/**********************************************************************************
 * get a semaphore
 * 	if want to calling in the interrupt or the scheduler is disable,
 * 	the wait_option must be WSN_NOT_BLOCK.
 *
 * @param p_semaphore		:the semaphore instance pointer which will be get
 *
 * @param wait_option		:wait timeout value(WSN_NOT_BLOCK, WSN_BLOCK_FOREVER, or other value)
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 * 		WSN_ERR_NON_RESOURCE_SEM    ： non resource  ( use for wait_option is WSN_NOT_BLOCK )
 *		WSN_ERR_NOT_CALLED_IN_ISR	： not called in the interrupt.
 *		WSN_ERR_SCHED_DISABLE		： schedule is disable
 *		WSN_ERR_BLOCK_TIMEOUT		： wait semaphore timeout
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_semaphore_get( WSN_SEMAPHORE *p_semaphore, WSN_U32 wait_option )
{
	WSN_ERR_NO err;
	CPU_SR_ALLOC();

	if( p_semaphore == WSN_NULL )
		return WSN_ERR_PARAM;

	if( p_semaphore->obj_type != OBJ_SEMAPHORE )
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();

	if( p_semaphore->count ) {

		--p_semaphore->count;

		WSN_EXIT_CRITICAL();

		return WSN_ERR_NON;
	}

	/** the semaphore resource is run out, block the current task */

	if( wait_option == WSN_NOT_BLOCK ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON_RESOURCE_SEM;
	}

	if( wsn_int_nesting ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_NOT_CALLED_IN_ISR;
	}

	if( wsn_sched_lock >= 2 ) {

		WSN_EXIT_CRITICAL();
		return WSN_ERR_SCHED_DISABLE;
	}

	wsn_block_task( &p_semaphore->block_list, wsn_active_tcb, wait_option, BLOCK_SEMAPHORE );

	WSN_EXIT_CRITICAL_NOT_SCHED();

	err = wsn_task_sched();

	if( err != WSN_ERR_NON )
		return err;

	/** had get the resource */
	if( wsn_active_tcb->block_type == BLOCK_NON )
		return WSN_ERR_NON;

	/** get resource timeout exit */
	wsn_active_tcb->block_type = BLOCK_NON;
	return WSN_ERR_BLOCK_TIMEOUT;

}


/**********************************************************************************
 * release number semaphore resource
 * 	can be called any where.
 *
 * @param p_semaphore		:the semaphore instance pointer which will be release
 *
 * @param number			:how many resource will be release
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_semaphore_put( WSN_SEMAPHORE *p_semaphore, WSN_U32 number )
{

	if( p_semaphore == WSN_NULL || number == 0)
		return WSN_ERR_PARAM;

	if( p_semaphore->obj_type != OBJ_SEMAPHORE )
		return WSN_ERR_OBJ_TYPE;

	return semaphore_put( p_semaphore, number );


}

/**********************************************************************************
 * wake up all the task blocked in the semaphore
 * 	can be called any where.
 *
 * @param p_semaphore		:the semaphore instance pointer which will be release
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_semaphore_put_all( WSN_SEMAPHORE *p_semaphore )
{

	if( p_semaphore == WSN_NULL )
		return WSN_ERR_PARAM;

	if( p_semaphore->obj_type != OBJ_SEMAPHORE )
		return WSN_ERR_OBJ_TYPE;

	return semaphore_put( p_semaphore, 0 );
}

#if( CONFIG_OBJ_DELETE > 0 )
/**********************************************************************************
 * delete the semaphore
 * it will wake up all the task blocked in the semaphore
 * 	can be called any where.
 *
 * @param p_semaphore		:the semaphore instance pointer which will be delete
 *
 * @return the err status
 * 		WSN_ERR_PARAM 				： the parameters err
 * 		WSN_ERR_OBJ_TYPE    		： the object type err
 *		WSN_ERR_NON 				： return success
**********************************************************************************/
WSN_ERR_NO wsn_semaphore_delete( WSN_SEMAPHORE *p_semaphore )
{

	if( p_semaphore == WSN_NULL )
		return WSN_ERR_PARAM;

	if( p_semaphore->obj_type != OBJ_SEMAPHORE)
		return WSN_ERR_OBJ_TYPE;

	return semaphore_delete( p_semaphore );

}

static WSN_ERR_NO semaphore_delete( WSN_SEMAPHORE *p_semaphore )
{
	WSN_ERR_NO		err;
	CPU_SR_ALLOC();

	WSN_ENTER_CRITICAL();

	while( !is_list_empty( &p_semaphore->block_list ) ) {

		err = wsn_wakeup_task( list_entry( p_semaphore->block_list.next, WSN_TASK_TCB, tcb_list ) );

		if( err != WSN_ERR_NON ) {

			WSN_EXIT_CRITICAL();
			return err;
		}
	}

	p_semaphore->count = 0;
	p_semaphore->obj_type = OBJ_NULL;

	WSN_EXIT_CRITICAL();

	return WSN_ERR_NON;
}

#endif


static WSN_ERR_NO semaphore_put( WSN_SEMAPHORE *p_semaphore, WSN_U32 number )
{
	WSN_ERR_NO		err;
	CPU_SR_ALLOC();

	WSN_ENTER_CRITICAL();

	if( is_list_empty( &p_semaphore->block_list ) ) {

		p_semaphore->count = ( (0xffffffffL - p_semaphore->count) > number ) ? p_semaphore->count + number : 0xffffffff;

		WSN_EXIT_CRITICAL();

		return WSN_ERR_NON;
	}

	if( number == 0) {	/** wake up all the block task */

		while( !is_list_empty( &p_semaphore->block_list ) ) {

			err = wsn_wakeup_task( list_entry( p_semaphore->block_list.next, WSN_TASK_TCB, tcb_list ) );

			if( err != WSN_ERR_NON ) {

				WSN_EXIT_CRITICAL();
				return err;
			}
		}
	}
	else {

		while( number != 0 && !is_list_empty( &p_semaphore->block_list ) ) {

			err = wsn_wakeup_task( list_entry( p_semaphore->block_list.next, WSN_TASK_TCB, tcb_list ) );

			if( err != WSN_ERR_NON ) {

				WSN_EXIT_CRITICAL();
				return err;
			}
			--number;

		}

		p_semaphore->count = number;
	}


	WSN_EXIT_CRITICAL();

	return WSN_ERR_NON;

}



#endif





