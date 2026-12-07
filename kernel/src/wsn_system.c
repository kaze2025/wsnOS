/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_system.c
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#include "wsn_internal.h"


WSN_VOID ready_queue_init();

/**********************************************************************************
 * wsnOS initialization function
 * 	must be called before OS start
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_os_init( WSN_VOID )
{

	wsn_os_active = WSN_OS_STOP;	/** indicate the OS is stop */

	wsn_printf("wsn:-----------------begin initialize the wsnOS--------------------\r\n");

#if( CONFIG_MEM_MANAGE > 0 )
	os_mem_init( wsn_mem_base, CONFIG_MEM_SIZE );
#endif


	ready_queue_init();				/** ready queue's initialization */
	tick_list_init();

	#if ( CONFIG_TASK_MONITOR > 0 )
	task_registry_init();			/** all-task registry, must precede any task_create() */
	#endif

	idle_task_create();				/** create the idle task */


	#if( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )
	os_task0_init();

	#if( CONFIG_ASYNC_SIGNAL > 0 )
	os_signal_init();
	#endif

	#if( CONFIG_TIMER > 0 )
	os_timer_init();
	#endif	
	
	#endif

	#if( CONFIG_MSG_QUEUE > 0 )
	os_mquque_init();
	#endif


	#if( CONFIG_IRQ_PATTERN > 0 )
	os_irq_pattern_init();
	wsn_irq_register( SYSTICK_IRQ, 0, port_systick_irq_enable, port_systick_irq_disable, IRQ_UNIQUE );
	#endif

	#if( CONFIG_BDD_PATTERN > 0 )
	port_bdd_init();
	#endif
	
	#if( CONFIG_FATFS_MODULE > 0 )
	port_fatfs_init();
	#endif

	#if ( CONFIG_TASK_MONITOR > 0 )
	wsn_monitor_init();				/** create the runtime health monitor task */
	#endif

}

/**********************************************************************************
 * start wsnOS running
 * 	must be called after OS initialization
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_os_start( WSN_VOID )
{

	#if( CONFIG_IRQ_PATTERN > 0 )
		irq_handler_init( &systick_handler, WSN_NULL, systick_process,	(WSN_VOID *)WSN_NULL );
		wsn_irq_request( 0,  WSN_NULL, &systick_handler );	
	#else
		port_systick_irq_enable( 0 );
	#endif

	wsn_sched_lock = 0;
	wsn_int_nesting = 0;
	wsn_tick_count = 0;
	wsn_printf("wsn:-----------------wsnOS is switch on--------------------\r\n");
	wsn_active_tcb = &wsn_idle_tcb;
	wsn_os_active = WSN_OS_RUNNING;
	port_first_switch();

}



WSN_VOID ready_queue_init()
{
	WSN_U32 i = 0;
	wsn_ready_queue.highest_priority = CONFIG_TASK_PRIORITY_MAX;

	for( i = 0; i < CONFIG_TASK_PRIORITY_MAX/32 + 1; i++ )
		wsn_ready_queue.bitmap[i] = 0;

	for( i = 0; i < CONFIG_TASK_PRIORITY_MAX + 1; i++ )
		list_init( &wsn_ready_queue.ready_tast_list[i] );
}


WSN_U8 *wsn_memset( WSN_U8 *p_src, WSN_U8 byte, WSN_U32 count )
{
	WSN_U8 *src = p_src;

	while( count-- )
		*src++ = byte;

	return p_src;
}


/** len is not include the end character '\0',but after called this the dec will default add '\0' in the end*/
WSN_VOID wsn_strcpy( WSN_U8 *src, WSN_U8 *dec ,WSN_U32 len )
{
	while( len-- )
		*dec++ = *src++;
}


WSN_S8 wsn_strcmp( WSN_U8 *src, WSN_U8 *dst )
{
	WSN_S32 ret = 0 ;

    WSN_S16 len = wsn_strlen( src );
    
    if( len > wsn_strlen( dst ) ) {
        
        return 1;
    }
    else if( len < wsn_strlen( dst ) ){
        return -1;
    }
    
    while( len-- ) {
        ret = *(WSN_U8 *)src - *(WSN_U8 *)dst;
        if( ret == 0 ) {
            ++src;
            ++dst;
            continue;
        }
        if ( ret < 0 )
            return -1 ;

        if ( ret > 0 )
            return 1 ;
    
    }
    return 0;
}


WSN_S8 wsn_strcmplen( WSN_U8 *src, WSN_U8 *dst, WSN_U32 len )
{
	WSN_S32 ret = 0 ;
	ret = *(WSN_U8 *)src - *(WSN_U8 *)dst;
	
    while( ret==0 && --len )
    {
    	++src;
    	++dst;
    }

    if ( ret < 0 )
    	return -1 ;

    if ( ret > 0 )
    	return 1 ;

    return 0;
}

/** include the end character '\0' */
WSN_U32 wsn_strlen( WSN_U8 *s )
{
	WSN_U32 cnt = 0;

	while( *s++ != '\0' )
		++cnt;

	++cnt;
	return cnt;
}

WSN_BOOL wsn_str2int( WSN_U8 *int_str, WSN_U32 *int_ptr )
{
	WSN_U32 int_dat = 0, i = 0, tmp = 0, tmp1 = 0;
	WSN_U32 len = wsn_strlen( int_str );

	if( len > 10 )
		return WSN_FALSE;
	
	for( i = 0; len; i++, len-- ){

		if( int_str[i] < '0' || int_str[i] > '9' )
			return WSN_FALSE;

		tmp = int_str[i] - '0' ;
		tmp1 = len;

		while( --tmp1 ){
			tmp *= 10;
		}
		int_dat += tmp;
	}
	
	*int_ptr = int_dat;
	
	return WSN_TRUE;
	
}


WSN_VOID bit_set( WSN_U32 *bitmap, WSN_U32 prio )
{
	WSN_U32 index = prio >> 5;
	WSN_U32 bit_offset = prio & 0x1f;
	bitmap[index] |= ( 1 << bit_offset );
}

WSN_VOID bit_clr( WSN_U32 *bitmap, WSN_U32 prio )
{
	WSN_U32 index = prio >> 5;
	WSN_U32 bit_offset = prio & 0x1f;
	bitmap[index] &= ~( 1 << bit_offset );
}


/**********************************************************************************
 * get the bit offset of the first bit which is '1' from the offset
 * between base address's bit offset[offset, offset+width)
 *
 * @param base		:the base address
 *
 * @param offset	:the beginning of search bit area
 *
 * @param width		:the width of serach bit area from offset
 *
 * @return the bit offset of the first bit which is '1' from the offset
**********************************************************************************/
WSN_S32 bit_search_first_one( WSN_VOID *base , WSN_U32 offset , WSN_U32 width)
{
	register WSN_U32 *cp, v;
	register WSN_S32 position;

	cp = base;
	/*caculate word position to bitmap*/
	cp += offset >> 5;
	
	/* clear all bit before offset(not include offset bit), do not need do this if offset is 32, 64, 96, etc......*/
	if (offset & 31) {
		
		#if (CONFIG_LITTLE_ENDIAN > 0)
		v = *cp & ~(((WSN_U32)1 << (offset & 31)) - 1);
		#else
		v = *cp & (((WSN_U32)1 << (32 - (offset & 31))) - 1);
		#endif
	} 

	else {
		
		v = *cp;
	}

	position = 0;
	while (position < width) {
		if (v){

			 /*Set right position first time*/
			if (!position) { 
				
				position -= (offset & 31);
			}
					
			#if  (CONFIG_LITTLE_ENDIAN > 0)

			if (!(v & 0xffff)) {
				v >>= 16;
				position += 16;
			}
			if (!(v & 0xff)) {
				v >>= 8;
				position += 8;
			}
			if (!(v & 0xf)) {
				v >>= 4;
				position += 4;
			}
			if (!(v & 0x3)) {
				v >>= 2;
				position += 2;
			}
			if (!(v & 0x1)) {
				++position;
			}

			#else

			if (!(v & 0xffff0000)) {
				v <<= 16;
				position += 16;
			}

			if (!(v & 0xff000000)) {
				v <<= 8;
				position += 8;
			}

			if (!(v & 0xf0000000)) {
				v <<= 4;
				position += 4;
			}

			if (!(v & 0xc0000000)) {
				v <<= 2;
				position += 2;
			}

			if (!(v & 0x80000000)) {
				++position;
			}
					
			#endif
		
			if (position < width) {
						
				return position;
							
			} else {
				
				return -1;
						
			}
		} 

		else {  
			
			/*Skip one world*/
			if (position) {
				
				position += 32;
			} else {
			
				position = 32 - (offset & 31);
			}
		
			v = *++cp;
		}
	}

    return -1;
}






