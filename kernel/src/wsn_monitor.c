/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_monitor.c
*
*  QQ : 493578882
*
* Description:
* ============
*  Runtime health monitor: every CONFIG_MONITOR_INTERVAL_MS report all tasks
*  (state, stack high-water mark, CPU share) and the kernel heap.
*
*  Stack high-water measurement
*  ----------------------------
*  port_stack_init() paints each task stack with WSN_STACK_PATTERN before the
*  task ever runs.  A stack only grows downwards and a byte written once is
*  never "unwritten", so the deepest byte that no longer holds the pattern is
*  exactly the deepest point the task ever reached: scanning upwards from the
*  bottom of the stack (the painted end) until the first non-pattern byte
*  gives the peak usage.  When the stack is completely consumed the scan stops
*  at the bottom and the report shows >= 100%.
*
*  On the Windows simulator each task runs on a Win32 fiber, so the port
*  paints the fiber's own stack from inside the fiber (port/wsn_port.c).
****************************************************************************************************/

#include "wsn_internal.h"

#if ( CONFIG_TASK_MONITOR > 0 )

#define MON_UNKNOWN		0xFFFFFFFFu

static WSN_TASK_TCB		g_monitor_tcb;
static PORT_STACK		g_monitor_stack[CONFIG_MONITOR_STACK_SIZE];

static WSN_U32			g_report_ms;		/** timestamp of the previous report */

/** one task's state, frozen under the scheduler lock before printing */
typedef struct
{
	const WSN_U8	*name;
	WSN_U32			id;
	WSN_U32			prio;
	WSN_U32			status;
	WSN_U32			block;
	WSN_U32			run_delta;		/** running time since the previous report, ms */
	WSN_U32			stack_size;
	WSN_ADDR		stack_low;
	WSN_ADDR		stack_high;
} MON_TASK_SNAPSHOT;

static MON_TASK_SNAPSHOT g_snap[CONFIG_MONITOR_MAX_TASKS];


static const char *state_name( WSN_U32 status )
{
	switch( status ) {
		case WSN_READY:				return "READY";
		case WSN_SLEEP:				return "SLEEP";
		case WSN_BLOCK_TIMEOUT:		return "BLOCK-TO";
		case WSN_BLOCK:				return "BLOCK";
		case WSN_PEND:				return "PEND";
		case WSN_BLOCK_PEND:		return "BLOCK+PEND";
		case WSN_BLOCK_TIMEOUT_PEND:return "BLK-TO+PEND";
		default:					return "?";
	}
}


static const char *block_name( WSN_U32 block )
{
	switch( block ) {
		case BLOCK_NON:			return "-";
		case BLOCK_SEMAPHORE:	return "SEM";
		case BLOCK_EVENT_FLAGS:	return "EFLAGS";
		case BLOCK_MSG_QUEUE:	return "MQUEUE";
		case BLOCK_MUTEX:		return "MUTEX";
		default:				return "?";
	}
}


/** print a byte count as "12.3K" (one decimal, KiByte) */
static WSN_VOID print_kb( WSN_U32 bytes )
{
	WSN_U32 kb10 = (WSN_U32)( ( (WSN_U64)bytes * 10u ) / 1024u );

	wsn_printf( "%u.%uK", kb10 / 10u, kb10 % 10u );
}


/**********************************************************************************
 * stack high-water mark of one task
 *
 * @param p_snap	:the task snapshot
 *
 * @return bytes used at the deepest point, MON_UNKNOWN when the stack was
 *         not painted (e.g. a task the port has not started yet)
**********************************************************************************/
static WSN_U32 stack_peak( const MON_TASK_SNAPSHOT *p_snap )
{
	volatile const WSN_U8 *p_walk, *p_top;

	if( p_snap->stack_low == 0 || p_snap->stack_low >= p_snap->stack_high )
		return MON_UNKNOWN;

	p_walk = (volatile const WSN_U8 *)p_snap->stack_low;
	p_top  = (volatile const WSN_U8 *)p_snap->stack_high;

	while( p_walk < p_top && *p_walk == WSN_STACK_PATTERN )
		++p_walk;

	return (WSN_U32)( p_snap->stack_high - (WSN_ADDR)p_walk );
}


/**********************************************************************************
 * print one monitor report
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_monitor_report( WSN_VOID )
{
	WSN_U32 now, elapsed, count = 0, i;
	WSN_U32 max_used = 0;
	WSN_U32 max_size = 0;
	WSN_U32 max_pct = 0;		/** highest used/size ratio, in percent */
	const WSN_U8 *max_name = WSN_NULL;
	LIST *node;
	CPU_SR_ALLOC();

	/** include the time the current (monitor) task spent since it woke up */
	task_runtime_switch( (WSN_TASK_TCB *)wsn_active_tcb );

	now = wsn_get_msec();
	elapsed = now - g_report_ms;
	if( elapsed == 0 )
		elapsed = 1;
	g_report_ms = now;

	/* Take a consistent snapshot of the TCBs; printing and the stack scan
	 * run with interrupts enabled afterwards (a scan can walk tens of KB). */
	CPU_ENTER_CRITICAL();

	for( node = wsn_all_task_list.next;
	     node != &wsn_all_task_list && count < CONFIG_MONITOR_MAX_TASKS;
	     node = node->next ) {

		WSN_TASK_TCB *p_tcb = list_entry( node, WSN_TASK_TCB, task_list );

		g_snap[count].name       = p_tcb->name;
		g_snap[count].id         = p_tcb->task_id;
		g_snap[count].prio       = p_tcb->priority;
		g_snap[count].status     = p_tcb->current_status;
		g_snap[count].block      = p_tcb->block_type;
		g_snap[count].stack_size = p_tcb->stack_size;
		g_snap[count].stack_low  = p_tcb->stack_low;
		g_snap[count].stack_high = p_tcb->stack_high;
		g_snap[count].run_delta  = p_tcb->run_ms - p_tcb->run_ms_prev;
		p_tcb->run_ms_prev       = p_tcb->run_ms;

		++count;
	}

	CPU_EXIT_CRITICAL();

	wsn_printf( "\r\n[mon] ===== wsnOS monitor: uptime %u ms, %u task(s), last interval %u ms =====\r\n",
	            now, count, elapsed );
	wsn_printf( "[mon] %3s %-14s %3s %-13s %-6s %14s %6s\r\n",
	            "id", "name", "pri", "state", "block", "stack(peak/size)", "cpu%" );
	wsn_printf( "[mon] ------------------------------------------------------------------------------\r\n" );

	for( i = 0; i < count; ++i ) {

		WSN_U32 used = stack_peak( &g_snap[i] );
		WSN_U32 cpu10 = (WSN_U32)( ( (WSN_U64)g_snap[i].run_delta * 1000u ) / elapsed );

		/* The interrupt bottom-half task runs above every user priority and
		 * stores it as an all-ones value, so print the priority signed. */
		wsn_printf( "[mon] %3u %-14s %3d %-13s %-6s ",
		            g_snap[i].id,
		            g_snap[i].name != WSN_NULL ? (const char *)g_snap[i].name : "?",
		            (WSN_S32)g_snap[i].prio,
		            state_name( g_snap[i].status ),
		            block_name( g_snap[i].block ) );

		if( used == MON_UNKNOWN ) {
			wsn_printf( "%9s %6u.%u\r\n", "n/a", cpu10 / 10u, cpu10 % 10u );
			continue;
		}

		if( g_snap[i].stack_size != 0 ) {
			WSN_U32 pct = (WSN_U32)( ( (WSN_U64)used * 100u ) / g_snap[i].stack_size );
			print_kb( used );
			wsn_printf( "/" );
			print_kb( g_snap[i].stack_size );
			wsn_printf( " %2u%% %5u.%u\r\n", pct, cpu10 / 10u, cpu10 % 10u );

			/* Rank by fill ratio: a task using 5K of 8K is far closer to
			 * overflowing than one using 20K of 320K. */
			if( pct > max_pct || ( pct == max_pct && used > max_used ) ) {
				max_pct  = pct;
				max_used = used;
				max_size = g_snap[i].stack_size;
				max_name = g_snap[i].name;
			}
		}
		else {
			print_kb( used );
			wsn_printf( "%14s %5u.%u\r\n", "-", cpu10 / 10u, cpu10 % 10u );
		}

	}

	/** the task whose stack is fullest - the first one to size for a cut */
	if( max_name != WSN_NULL ) {
		wsn_printf( "[mon] peak stack: %s ", (const char *)max_name );
		print_kb( max_used );
		wsn_printf( " / " );
		print_kb( max_size );
		wsn_printf( " (%u%% of its stack)\r\n", max_pct );
	}

	#if ( CONFIG_MEM_MANAGE > 0 )
	{
		WSN_MEM_INFO mem;
		WSN_U32 used_pct, frag_pct;

		wsn_mem_get_info( &mem );

		used_pct = mem.total != 0 ? (WSN_U32)( ( (WSN_U64)mem.used * 100u ) / mem.total ) : 0;
		/* Share of the free bytes not contained in the largest free block.
		 * Computed from the difference (not 100 - ratio) so an untouched
		 * heap reports 0% instead of 1% from integer truncation. */
		frag_pct = ( mem.free != 0 && mem.max_free < mem.free )
		           ? (WSN_U32)( ( (WSN_U64)( mem.free - mem.max_free ) * 100u ) / mem.free )
		           : 0;

		wsn_printf( "[mon] heap: total " );
		print_kb( mem.total );
		wsn_printf( ", used " );
		print_kb( mem.used );
		wsn_printf( " (%u%%), free ", used_pct );
		print_kb( mem.free );
		wsn_printf( ", largest free " );
		print_kb( mem.max_free );
		wsn_printf( ", frag %u%%, blocks: %u alloc / %u free\r\n",
		            frag_pct, mem.alloc_blocks, mem.free_blocks );
	}
	#endif

	wsn_printf( "[mon] ==============================================================================\r\n" );
}


/**********************************************************************************
 * the monitor task
 *
 * @param none
 *
 * @return none
**********************************************************************************/
static WSN_VOID monitor_task( WSN_VOID )
{
	g_report_ms = wsn_get_msec();

	while(1) {

		wsn_sleep( MSEC2TICKS( CONFIG_MONITOR_INTERVAL_MS ) );

		wsn_monitor_report();
	}
}


/**********************************************************************************
 * create the monitor task
 *	called by wsn_os_init() after the system tasks exist.
 *
 * @param none
 *
 * @return none
**********************************************************************************/
WSN_VOID wsn_monitor_init( WSN_VOID )
{
	wsn_task_create( &g_monitor_tcb, (WSN_U8 *)"monitor", monitor_task,
	                 CONFIG_MONITOR_TASK_PRIO, g_monitor_stack,
	                 CONFIG_MONITOR_STACK_SIZE, WSN_NULL );

	wsn_printf( "wsn:task monitor enabled, report every %u ms\r\n",
	            (WSN_U32)CONFIG_MONITOR_INTERVAL_MS );
}


#endif /* CONFIG_TASK_MONITOR */
