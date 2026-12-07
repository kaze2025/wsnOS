/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_list.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

/**********************************************************************************
 * init the list
 *
 * @param p_list_head	:the pointer of the list header
 *
 * @return none
**********************************************************************************/
WSN_VOID list_init( LIST *p_list_head )
{
		p_list_head->next = p_list_head;
		p_list_head->previous = p_list_head;
}


/**********************************************************************************
 * insert a node to the head or tail of the list
 *
 * @param list_head 	:the pointer of the list
 *
 * @param node 			:the node which want to insert to the list
 *
 * @param is_first		:indicate the node is insert to the head or tail of the list
 * 						1	:	insert to the head
 * 						0	:	insert to the tail
 *
 * @return none
**********************************************************************************/
WSN_VOID list_insert( LIST *list_head, LIST *node, WSN_U8 is_first )
{
	
	if( is_first ){

		node->previous = list_head;
		node->next = list_head->next;
		list_head->next->previous = node;
		list_head->next = node;
	}
	else{

		node->next = list_head;
		node->previous = list_head->previous;			
		list_head->previous->next = node;		
		list_head->previous = node;
	}
	
	
}

/**********************************************************************************
 * insert a task TCB to a list
 *
 * @param list_head		:the pointer of the list
 *
 * @param p_task_tcb	:the task TCB which will be inserted to the list
 *
 * @return none
 **********************************************************************************/
WSN_VOID list_insert_priority( LIST *list_head, WSN_TASK_TCB *p_task_tcb )
{

	WSN_U32 prio = p_task_tcb->priority;
	LIST *q = list_head->next;

	while( q != list_head ) {

		if( list_entry( q, WSN_TASK_TCB, tcb_list )->priority >= prio )
			break;
		q = q->next;
	}
	list_insert( q, &p_task_tcb->tcb_list, 0 );
}


/**********************************************************************************
 * remove a node from the list
 *
 * @param p_node	:the node which want be removed
 *
 * @return p_node
 **********************************************************************************/
LIST *list_remove( LIST *p_node )
{
	if( p_node->next != p_node ) {

		p_node->previous->next = p_node->next;
		p_node->next->previous = p_node->previous;
		p_node->next = p_node;
		p_node->previous = p_node;
	}
	return p_node;
}

