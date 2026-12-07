#include "wsn_internal.h"

#if ( CONFIG_CIRCLE_QUEUE > 0 && CONFIG_MEM_MANAGE > 0 )

WSN_U8 circle_queue_init( pCIRCLE_QUEUE queue_ptr , WSN_U16 queue_size, WSN_U32 type_size  )
{
	queue_ptr->head = 0;
	queue_ptr->rear = 0;
	
	queue_ptr->msg = wsn_mem_alloc( queue_size * type_size );

	if( queue_ptr->msg == WSN_NULL ) {
		wsn_printf("! circle_queue_init: alloc queue msg fail\r\n");
		return WSN_FAIL;
	}
	else {
		queue_ptr->queue_size = queue_size;
		queue_ptr->valid_size = 0;
		queue_ptr->type_size = type_size;
		return WSN_SUCCESS;
	}
}


WSN_U8 circle_queue_delete( pCIRCLE_QUEUE queue_ptr )
{

	if( cqueue_is_empty( queue_ptr ) == WSN_TRUE ) {
		queue_ptr->head = 0;
		queue_ptr->rear = 0;		
		wsn_mem_free( (WSN_U8 **)&(queue_ptr->msg) );
		return WSN_SUCCESS;
	}
	else {
		return WSN_FAIL; 
	}
	
}




WSN_VOID circle_queue_push( pCIRCLE_QUEUE queue_ptr, WSN_U8 *msg )
{
	WSN_U8 * dec = &queue_ptr->msg[queue_ptr->rear];
	WSN_U32 len = queue_ptr->type_size;
	while( len-- )
		*dec++ = *msg++;

	queue_ptr->valid_size++;
	queue_ptr->rear = (queue_ptr->rear+queue_ptr->type_size ) % ( queue_ptr->queue_size*queue_ptr->type_size );

	return;
}




WSN_VOID circle_queue_pop( pCIRCLE_QUEUE queue_ptr, WSN_U8 *msg )
{
	WSN_U8 * dec = &queue_ptr->msg[queue_ptr->head];
	WSN_U32 len = queue_ptr->type_size;
	
	while( len-- )
		*msg++ = *dec++;

	queue_ptr->valid_size--;
	queue_ptr->head = (queue_ptr->head+queue_ptr->type_size ) % ( queue_ptr->queue_size*queue_ptr->type_size );

	return;
}




WSN_BOOL cqueue_is_full( pCIRCLE_QUEUE queue_ptr )
{
	CPU_SR_ALLOC();
	
	CPU_ENTER_CRITICAL();
	if( (queue_ptr->rear+queue_ptr->type_size) %( queue_ptr->queue_size*queue_ptr->type_size ) == queue_ptr->head ) {
		CPU_EXIT_CRITICAL();
		return WSN_TRUE;
	} 
	CPU_EXIT_CRITICAL();
	return WSN_FALSE;
	

}


WSN_BOOL cqueue_is_empty( pCIRCLE_QUEUE queue_ptr )
{
	CPU_SR_ALLOC();

	CPU_ENTER_CRITICAL();
	if( queue_ptr->rear == queue_ptr->head ) {
		CPU_EXIT_CRITICAL();
		return WSN_TRUE;
	}
	CPU_EXIT_CRITICAL();
	return WSN_FALSE;	
}



#endif

