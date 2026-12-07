/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_idle.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

/**********************************************************************************
 * the idle task
 *
 * @param none
 *
 * @return none
 *
**********************************************************************************/
WSN_VOID wsn_idle_task( WSN_VOID )
{
	#if( CONFIG_MEM_MANAGE > 0 )
	wsn_mem_printf();
	#endif

	wsn_printf("wsn:idle task is begin ...\r\n");
	
	wsn_task_sched();

	
	while(1){

		#if (CONFIG_USER_HOOK > 0 )
		wsn_idle_task_hook();
		#endif

	}
}
