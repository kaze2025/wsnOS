/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_irq.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_IRQ_H_
#define WSN_IRQ_H_

#if( CONFIG_IRQ_PATTERN > 0 )

#include "irq_num_table.h"


typedef WSN_VOID (*WSN_IRQ_ENABLE)( WSN_U8 irq_num );	/** the interrupt number will be pass by interrupt core */
typedef WSN_VOID (*WSN_IRQ_DISABLE)(  WSN_U8 irq_num );

typedef WSN_VOID (*IRQ_EARLY_HANDLER)( WSN_U8 irq_num, WSN_VOID *irq_arg );
typedef WSN_VOID (*IRQ_LATER_HANDLER)( WSN_U8 irq_num, WSN_VOID *irq_arg );


typedef struct WSN_IRQ_HANDLER {

	IRQ_EARLY_HANDLER		irq_early_hdl;	/** the interrupt early handler function pointer ( interrupt upper half ) */
	IRQ_LATER_HANDLER		irq_later_hdl;	/** the interrupt later handler function pointer ( interrupt bottom half ) */
	WSN_VOID				*irq_arg;		/** data channel between irq_early_hdl and irq_later_hdl. */
	WSN_TASK_TCB			*bind_task;		/** the bind task TCB pointer */
	struct WSN_IRQ_HANDLER	*hdl_list;		/** handler list for share interrupt */

}WSN_IRQ_HANDLER, *pWSN_IRQ_HANDLER;/** interrupt handler structure */

typedef struct WSN_IRQ {
	WSN_IRQ_HANDLER		*hdl_head;		/** handlers list header */
	WSN_IRQ_ENABLE		irq_enable;
	WSN_IRQ_DISABLE		irq_disable;
	WSN_U32				active_count;	/** active interrupt happened count */
	WSN_U8				next_act_num;	/** next active interrupt number ,if the interrupt is itself indicate is end. */
	WSN_U8				irq_prio;		/** the interrupt priority ,(The smaller the value the higher the priority). */
	WSN_U8				hdl_count;		/** the handlers' count mount in this interrupt */
	WSN_OBJ_TYPE		obj_type;		/** object type ,OBJ_NULL, OBJ_UNIQUE_IRQ or OBJ_SHARE_IRQ */

}WSN_IRQ, *pWSN_IRQ;/** interrupt object structure */

typedef WSN_U8 IRQ_TYPE;
enum {
	IRQ_UNIQUE = OBJ_UNIQUE_IRQ,
	IRQ_SHARE = OBJ_SHARE_IRQ,
};//IRQ_TYPE

/*****************user API******************/
extern WSN_ERR_NO wsn_irq_register( WSN_U8 irq_num, WSN_U8 irq_prio, WSN_IRQ_ENABLE irq_enable, WSN_IRQ_DISABLE irq_disable, IRQ_TYPE irq_type );
extern WSN_VOID irq_handler_init( WSN_IRQ_HANDLER *irq_handler, IRQ_EARLY_HANDLER irq_early_hdl, IRQ_LATER_HANDLER irq_later_hdl, WSN_VOID *irq_arg );
extern WSN_ERR_NO wsn_irq_request( WSN_U8 irq_num, WSN_TASK_TCB *bind_task, WSN_IRQ_HANDLER *irq_handler );
extern WSN_ERR_NO wsn_irq_free( WSN_U8 irq_num, WSN_TASK_TCB *bind_task );
/**********************************************/


/****************Internal function******************/
extern WSN_VOID os_irq_pattern_init( WSN_VOID );
extern WSN_VOID irq_process( WSN_U8 irq_num );
/***********************************************/

#endif

#endif/*WSN_IRQ_H_*/
