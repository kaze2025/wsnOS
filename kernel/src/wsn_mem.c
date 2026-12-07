/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_mem.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"

#if( CONFIG_MEM_MANAGE > 0 )

static WSN_U8	g_block_struct_size;
static pMEM_BLOCK mem_block_head;
static pMEM_BLOCK alloced_head;
static WSN_U32	g_mem_total;

#define align8( base_addr ) ( (WSN_U8 *)((WSN_ADDR)(base_addr+7)>>3<<3) )
#define WSN_MEM_ADDR( block_ptr ) ( (WSN_U8 *)block_ptr + g_block_struct_size )
#define WSN_MEM_BLOCK( addr )	( (pMEM_BLOCK)(addr - g_block_struct_size ) )



WSN_VOID block_printf( pMEM_BLOCK block_ptr )
{
	wsn_printf("  %10d |  %8d   |  %10d\r\n", \
		(WSN_ADDR)WSN_MEM_ADDR(block_ptr), \
		block_ptr->size, \
		block_ptr->con_back_addr );
}



WSN_VOID mem_block_insert_by_size( pMEM_BLOCK block_ptr )
{
	pMEM_BLOCK q, old;


	for( q = mem_block_head, old = WSN_NULL; q != WSN_NULL; old = q, q = q->next ) {

		if( block_ptr->size < q->size )
			continue;

		block_ptr->next = q;
		if( old == WSN_NULL ){
			mem_block_head = block_ptr;
		}
		else {
			old->next = block_ptr;	
		}
		return;
	}
	if( old == WSN_NULL ) {
		mem_block_head = block_ptr;
	}
	else {
		old->next = block_ptr;
	}
	block_ptr->next = WSN_NULL;
	return;
}


WSN_VOID mem_integration( pMEM_BLOCK block_ptr )
{
	pMEM_BLOCK q, old,old_old;
	pMEM_BLOCK front = WSN_NULL, back = WSN_NULL;
	

	for( q = mem_block_head, old = WSN_NULL; q != WSN_NULL; q = q->next ) {


		if( q->con_back_addr == block_ptr ) {	//需要整合到q的尾部

			front = q;

			if( old == WSN_NULL ) {
				mem_block_head = q->next;
			}
			else {
				old->next = q->next;	
			}

			if( back != WSN_NULL )
				break;
	
			continue;
		}

		if( block_ptr->con_back_addr == q ) {	//需要整合到q的头部,摘除back。

			back = q;
			
			if( old == WSN_NULL ) {
				mem_block_head = q->next;
			}
			else {
				old->next = q->next;
			}
			
			if( front != WSN_NULL )
				break;

			continue;
		}

		old = q;
	}

	if( front != WSN_NULL && back != WSN_NULL ) {

		front->con_back_addr = back->con_back_addr;
		front->size = front->size + block_ptr->size + back->size + 2*g_block_struct_size;
		q = front;
	}
	else if( front != WSN_NULL && back == WSN_NULL ) {
		
		front->con_back_addr = block_ptr->con_back_addr;
		front->size = front->size + block_ptr->size + g_block_struct_size;
		q = front;		
	}
	else if( front == WSN_NULL && back != WSN_NULL ) {
		
		block_ptr->con_back_addr =  back->con_back_addr;
		block_ptr->size = block_ptr->size +  back->size + g_block_struct_size;
		q = block_ptr;
	}
	else {
		q = block_ptr;
	}
	mem_block_insert_by_size( q );
	return;

}



WSN_U8 *mem_split_from_head( WSN_U32 align8_size )
{
	WSN_U8 *res_addr;
	pMEM_BLOCK q, tmp;

	tmp = mem_block_head;
	mem_block_head = mem_block_head->next;
	
	res_addr = WSN_MEM_ADDR(tmp);
	q = (pMEM_BLOCK)(res_addr + align8_size);
	q->con_back_addr = tmp->con_back_addr;
	q->size = tmp->size - align8_size - g_block_struct_size;
	tmp->con_back_addr = q;
	tmp->size = align8_size;
	tmp->next = alloced_head;
	alloced_head = tmp;
	
	mem_block_insert_by_size( q );

	return res_addr;

}



/********************************************************************************
 * os initialize memory management
 *	called by internal.
 * @param mem_base		:the memory base address.
 *
 * @param mem_size		:the memory size can be alloc.
 *
 * @return non
**********************************************************************************/
WSN_VOID os_mem_init( WSN_U8 *mem_base, WSN_U32 mem_size )
{
	WSN_U32 size;
	WSN_ADDR base;
	g_block_struct_size = wsn_sizeof( MEM_BLOCK );
	g_mem_total = mem_size;
	wsn_printf("g_block_struct_size = %d\r\n", g_block_struct_size );
	mem_block_head = (pMEM_BLOCK)align8( mem_base );
	mem_block_head->con_back_addr = WSN_NULL;
	mem_block_head->next = WSN_NULL;
	mem_block_head->size = (WSN_ADDR)mem_base + mem_size - (WSN_ADDR)mem_block_head - g_block_struct_size;
}




/********************************************************************************
 * alloc a memory
 *
 * @param size			:the size of memory want to alloc. 
 *
 * @return the memory base address which is be alloc.
 * 		WSN_NULL 					: memory alloc fail
**********************************************************************************/
WSN_U8 *wsn_mem_alloc( WSN_U32 size )	
{
	pMEM_BLOCK q;
	WSN_U8 *res_addr = WSN_NULL;
	WSN_U32 align8_size = (WSN_U32)align8(size);
	CPU_SR_ALLOC();


	CPU_ENTER_CRITICAL();
	
	if( mem_block_head == WSN_NULL ) {
		
		CPU_EXIT_CRITICAL();
		wsn_printf("! Not enough memory to be alloc.\r\n");
		return WSN_NULL;
	}
		
	if( align8_size + g_block_struct_size <= mem_block_head->size ) {//split alloc

		res_addr = mem_split_from_head( align8_size );
	}
	else if( align8_size <= mem_block_head->size ){	//whole block alloc

		q = mem_block_head;
		res_addr =  WSN_MEM_ADDR( q );
		mem_block_head = q->next;
		q->next = alloced_head;
		alloced_head = q;
	}
	else {
		WSN_U32 free_size = mem_block_head->size;
		CPU_EXIT_CRITICAL();
		wsn_printf("! Not enough memory to be alloc, you want to alloc %d bytes memory, but free memory size is %d\r\n", align8_size + g_block_struct_size,free_size );
		return WSN_NULL;
	}
	CPU_EXIT_CRITICAL();
	
	return res_addr;
	
}

/********************************************************************************
 * free a alloced memory
 *
 * @param addr			:the address of memory which will be free.
 *
 * @return non
**********************************************************************************/
WSN_VOID wsn_mem_free( WSN_U8 **addr )
{

	pMEM_BLOCK q, old;
	pMEM_BLOCK block_ptr = (pMEM_BLOCK)WSN_MEM_BLOCK( *addr );
	CPU_SR_ALLOC();

	CPU_ENTER_CRITICAL();
	
	for( q = alloced_head, old = WSN_NULL; q != WSN_NULL; old = q, q = q->next ) {
		if( q != block_ptr )
			continue;

		if( old == WSN_NULL ) {
			alloced_head = q->next;
		}
		else {
			old->next = q->next;
		}

		mem_integration( block_ptr );
		*addr = WSN_NULL;

		CPU_EXIT_CRITICAL();
		return;
	}
	*addr = WSN_NULL;
	CPU_EXIT_CRITICAL();
	
	return;
}


/********************************************************************************
 * printf the memory alloc info.
 * @param non
 * @return non
**********************************************************************************/
WSN_VOID wsn_mem_printf( WSN_VOID )
{
	pMEM_BLOCK q;
	wsn_printf("\r\n---------------------free--------------------\r\n");
	wsn_printf("|    addr    |     size    |  con_back_addr  |\r\n");
	for( q = mem_block_head; q != WSN_NULL; q = q->next ) {
		block_printf( q );
	}
	wsn_printf("------------------alloced--------------------\r\n");
	wsn_printf("|    addr    |     size    |  con_back_addr  |\r\n");
	for( q = alloced_head; q != WSN_NULL; q = q->next ) {
		block_printf( q );
	}
	wsn_printf("---------------------------------------------\r\n");
}



/********************************************************************************
 * get a snapshot of the kernel heap.
 *	the free list is kept sorted by block size (biggest first), so its head
 *	is the largest free block - that plus the fragmentation figure tell you
 *	whether a pending allocation can still be served.
 *
 * @param p_info	:the snapshot destination
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_mem_get_info( WSN_MEM_INFO *p_info )
{
	pMEM_BLOCK q;
	CPU_SR_ALLOC();

	if( p_info == WSN_NULL )
		return;

	wsn_memset( (WSN_U8 *)p_info, 0, wsn_sizeof(WSN_MEM_INFO) );

	p_info->total = g_mem_total;

	CPU_ENTER_CRITICAL();

	for( q = alloced_head; q != WSN_NULL; q = q->next ) {
		++p_info->alloc_blocks;
		p_info->used += q->size + g_block_struct_size;
	}

	for( q = mem_block_head; q != WSN_NULL; q = q->next ) {
		++p_info->free_blocks;
		p_info->free += q->size + g_block_struct_size;
	}

	p_info->max_free = mem_block_head != WSN_NULL ? mem_block_head->size : 0;

	CPU_EXIT_CRITICAL();
}


#endif

