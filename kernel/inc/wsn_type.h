/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_type.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#ifndef WSN_TYPE_H_
#define WSN_TYPE_H_

#include "wsn_config.h"
#include <stdint.h>

typedef	void				WSN_VOID;
typedef	unsigned char		WSN_U8;
typedef	char 				WSN_S8;
typedef	signed short int		WSN_S16;
typedef	unsigned short int		WSN_U16;
typedef	signed int 			WSN_S32;
typedef	unsigned int		WSN_U32;
typedef	signed long			WSN_S64;
typedef	unsigned long		WSN_U64;

#if( _WSN_64 > 0 )
/* Use uintptr_t so it is 8 bytes on Linux LP64 *and* Windows LLP64.
 * PORT_STACK doubles as storage for ucontext_t* (Linux) / LPVOID fiber (Win). */
typedef	uintptr_t			WSN_ADDR;
typedef 	uintptr_t		PORT_STACK;
typedef  	uintptr_t		CPU_SR;
#else
typedef	unsigned int		WSN_ADDR;
typedef 	unsigned int	PORT_STACK;
typedef  	unsigned int     CPU_SR;
#endif


typedef 	unsigned char	WSN_BOOL;
#define 	WSN_TRUE		1
#define		WSN_FALSE		0
#define 	WSN_NULL		0

#define 	WSN_SUCCESS		1
#define		WSN_FAIL		0


#define		WSN_INLINE		static
#define 	WSN_VOLATILE	volatile


typedef struct LIST
{
	struct LIST *previous;
	struct LIST *next;
} LIST;

typedef WSN_U8 WSN_OBJ_TYPE;
enum
{
	OBJ_NULL = 0,
	OBJ_SEMAPHORE,
	OBJ_EVENT_FLAGS,
	OBJ_SIGNAL_HANDLER,
	OBJ_MSG_QUEUE,
	OBJ_MUTEX,
	OBJ_TIMER,
	OBJ_UNIQUE_IRQ,
	OBJ_SHARE_IRQ,
	OBJ_BUS,
	OBJ_DEVICE,
	OBJ_DRIVER,


};//WSN_OBJ_TYPE


typedef WSN_U8 WSN_TAST_STATUS;
enum
{
	WSN_READY = 0,			/** ready state */
	WSN_SLEEP,				/** sleep state */
	WSN_BLOCK_TIMEOUT,		/** block with timeout state */
	WSN_BLOCK,				/** block without timeout state */
	WSN_PEND,				/** pend state */
	WSN_BLOCK_PEND,			/** WSN_BLOCK with WSN_PEND */
	WSN_BLOCK_TIMEOUT_PEND	/** WSN_BLOCK_TIMEOUT with WSN_PEND */
}; //WSN_TAST_STATUS

typedef WSN_U8 WSN_BLOCK_TYPE;
enum
{
	BLOCK_NON = 0,
	BLOCK_SEMAPHORE,
	BLOCK_EVENT_FLAGS,
	BLOCK_MSG_QUEUE,
	BLOCK_MUTEX,

};//WSN_BLOCK_TYPE

typedef struct WSN_TASK_TCB
{
	PORT_STACK				*p_task_stack;			/** task stack base address */
	LIST					tcb_list;				/** tcb list (can be mount to ready list, pend list, or tick list )*/
	LIST					tick_list;
	WSN_U32					tick_match;
	WSN_U32 				task_id;				/** task ID */
	WSN_U8					*name;
	WSN_U32					priority;				/** task priority */

	#if ( CONFIG_TASK_MONITOR > 0 )
	LIST					task_list;				/** all-task registry node (monitor) */
	WSN_ADDR				stack_low;				/** lowest painted stack address (0 = unknown) */
	WSN_ADDR				stack_high;				/** stack top, exclusive */
	WSN_U32					stack_size;				/** stack size in bytes */
	WSN_U32					run_ms;					/** accumulated running time, milliseconds */
	WSN_U32					run_ms_prev;			/** run_ms at the previous monitor report */
	WSN_U32					switch_ms;				/** timestamp this task last started running */
	#endif

	#if ( CONFIG_MUTEX > 0 )
	struct WSN_MUTEX		*mtx_list;
	WSN_U32					bpriority;
	#endif

	#if ( CONFIG_MSG_QUEUE > 0 )
	WSN_VOID	*msg;
	WSN_U32		msg_size;
	#endif

	#if ( CONFIG_ROUND_ROBIN > 0 )
	WSN_U16					time_init;
	WSN_U16					time_slice;
	#endif

	#if ( CONFIG_EVENT_FLAGS > 0 )
	WSN_U32		block_eflags;
	WSN_U8		eflags_option;
	#endif

	WSN_BLOCK_TYPE			block_type;
	WSN_TAST_STATUS 		current_status;

}WSN_TASK_TCB;


typedef struct WSN_RUN_QUEUE
{
	WSN_U32	highest_priority;
	LIST	ready_tast_list[CONFIG_TASK_PRIORITY_MAX+1];
	WSN_U32	bitmap[CONFIG_TASK_PRIORITY_MAX/32 + 1];
} WSN_RUN_QUEUE;

typedef WSN_U8 WSN_ERR_NO;
enum
{
	WSN_ERR_NON = 0,
	WSN_ERR_PARAM,
	WSN_ERR_NULL_PTR,

	WSN_ERR_SEM_OVERFLOW,

	WSN_ERR_TASK_STATE,
	WSN_ERR_NOT_CALLED_IN_ISR,
	WSN_ERR_NEED_IN_ISR,
	WSN_ERR_NON_RESOURCE_SEM,
	WSN_ERR_SCHED_DISABLE,
	WSN_ERR_EFLAGS_NOT_MATCH,
	WSN_ERR_OBJ_TYPE,

	WSN_ERR_NEED_IN_BTM,
	WSN_ERR_BLOCK_TIMEOUT,

	WSN_ERR_SIGNAL_INVALID,
	WSN_ERR_SIGNAL_OVERFLOW,

	WSN_ERR_NON_MSG,
	WSN_ERR_GET_MSG,
	WSN_ERR_MQUEUE_DELETE,

	WSN_ERR_MUTEX_DEADLOCK,
	WSN_ERR_EXCEED_CEILING_PRIORITY,
	WSN_ERR_MUTEX_CALLED_BY_OTHER,
	WSN_ERR_MUTEX_OCCUPY,

	WSN_ERR_IRQ_INVALID,
	WSN_ERR_IRQ_OCCUPY,
	WSN_ERR_IRQ_HDL_OVERFLOW,
	WSN_ERR_IRQ_TYPE,

	WSN_ERR_BIND_BUS_PATH,
	WSN_ERR_BIND_TYPE,
	WSN_ERR_EXISTS,
	WSN_ERR_BUS_BUSY,
	WSN_ERR_PATH_INVALID,
	WSN_ERR_OPS_NULL,
	WSN_ERR_DEV_OCCUPY,
	WSN_ERR_DEV_OPEN,
	WSN_ERR_DEV_IOCTL,
	WSN_ERR_DEV_WRITE,
	WSN_ERR_DEV_READ,
	WSN_ERR_DEV_CLOSE,
	WSN_ERR_DEV_FID_NULL,

	WSN_ERR_DEV_NOT_OPEN,

	WSN_ERR_QUEUE_FULL,
	
	WSN_ERR_MEM_SIZE,
	WSN_ERR_NOT_FREE_MEM,


};//WSN_ERR_NO

enum{
	WSN_OS_STOP = 0,
	WSN_OS_RUNNING,
};

enum{
	WSN_NOT_BLOCK = 0,	/**< not block */
	WSN_BLOCK_FOREVER = ~0,	/**< block forever */
};


#endif /* WSN_TYPE_H_ */
