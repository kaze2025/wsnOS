
#ifndef WSN_CIRCLE_QUEUE_H_
#define WSN_CIRCLE_QUEUE_H_

#if ( CONFIG_CIRCLE_QUEUE > 0  && CONFIG_MEM_MANAGE > 0 )

#define CIRCLE_QUEUE_MAX	4096


typedef struct CIRCLE_QUEUE
{
	WSN_U32 	head;
	WSN_U32		rear;
	WSN_U8		*msg;				//队列元素容器首地址。
	WSN_U32		queue_size;			//队列里能存在有效元素的最大值。
	WSN_U32 	valid_size;			//队列里存在多少有效的元素。
	WSN_U32		type_size;		//队列里面每一个msg元素的大小(单位: byte)

	
}CIRCLE_QUEUE, *pCIRCLE_QUEUE;

extern WSN_U8 circle_queue_init( pCIRCLE_QUEUE queue_ptr , WSN_U16 queue_size, WSN_U32 type_size );
extern WSN_VOID circle_queue_push( pCIRCLE_QUEUE queue_ptr, WSN_U8 *msg );
extern WSN_VOID circle_queue_pop( pCIRCLE_QUEUE queue_ptr, WSN_U8 *msg );
extern WSN_BOOL cqueue_is_full( pCIRCLE_QUEUE queue_ptr );
extern WSN_BOOL cqueue_is_empty( pCIRCLE_QUEUE queue_ptr );
extern WSN_U8 circle_queue_delete( pCIRCLE_QUEUE queue_ptr );

#endif

#endif




