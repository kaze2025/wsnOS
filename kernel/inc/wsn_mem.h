
/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_mem.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_MEM_H_
#define WSN_MEM_H_


typedef struct MEM_BLOCK
{
	WSN_U32	nop;						//1.address align in 8 bytes.  2.To tolerate 4 bytes bounds
	WSN_U32	size;
	struct MEM_BLOCK * con_back_addr;	// MEM_BLOCK address, not mem address;
	struct MEM_BLOCK * next;

}MEM_BLOCK, *pMEM_BLOCK;

/** heap snapshot returned by wsn_mem_get_info(), all sizes in bytes */
typedef struct WSN_MEM_INFO
{
	WSN_U32	total;			/**< bytes handed to os_mem_init()                    */
	WSN_U32	used;			/**< bytes in allocated blocks, block headers incl.   */
	WSN_U32	free;			/**< bytes in free blocks, block headers incl.        */
	WSN_U32	max_free;		/**< biggest free block, payload only                 */
	WSN_U32	alloc_blocks;	/**< number of live allocations                       */
	WSN_U32	free_blocks;	/**< number of free blocks                            */
} WSN_MEM_INFO;

extern WSN_VOID os_mem_init( WSN_U8 *mem_base, WSN_U32 mem_size );
extern WSN_U8 *wsn_mem_alloc( WSN_U32 size );
extern WSN_VOID wsn_mem_free( WSN_U8 **addr );
extern WSN_VOID wsn_mem_printf( WSN_VOID );
extern WSN_VOID wsn_mem_get_info( WSN_MEM_INFO *p_info );





#endif //WSN_MEM_H_

