/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_list.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_LIST_H_
#define WSN_LIST_H_

#include "wsn_type.h"

/**********************************************************************************
 * is the list is empty?
 * @param p_list_head	:the pointer of the list header
 * @return	WSN_TRUE	:is empty
 * 			WSN_FALSE	:is not empty
**********************************************************************************/
#define is_list_empty( p_list_head ) \
	((p_list_head)->next == (p_list_head) ? WSN_TRUE : WSN_FALSE)

/**********************************************************************************
 * get a particular structure pointer
 *
 * @param node	:the address of the element in the particular structure
 * @param type	:the type of the particular structure
 * @param number:the name of param node in the particular structure
 * @return	a particular structure pointer
**********************************************************************************/
#define	list_entry(node, type, number) \
	( (type *)((WSN_ADDR)(node) - (WSN_ADDR)(&(((type *)0)->number))) )

extern WSN_VOID 	list_init( LIST *p_list_head );
extern WSN_VOID 	list_insert( LIST *list_head, LIST *node, WSN_U8 is_first );
extern WSN_VOID 	list_insert_priority( LIST *list_head, WSN_TASK_TCB *p_task_tcb );
extern LIST 		*list_remove( LIST *p_node );


#endif /* WSN_LIST_H_ */
