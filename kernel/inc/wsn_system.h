/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_system.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_SYSTEM_H_
#define WSN_SYSTEM_H_

#include "wsn_type.h"
#include "wsn_sched.h"
#include "wsn_port.h"



/** declare the local that CPU_ENTER_CRITICAL() fills in; must be the first
 *  thing in a function that uses any of the critical-section macros */
#define  CPU_SR_ALLOC()            CPU_SR cpu_sr

/** save the interrupt state and mask interrupts (nesting-safe: the restore
 *  puts back exactly the state that was saved) */
#define CPU_ENTER_CRITICAL()	{cpu_sr = port_sr_save();}
/** restore the interrupt state saved by CPU_ENTER_CRITICAL() */
#define CPU_EXIT_CRITICAL()		{port_sr_restore( cpu_sr );	}


#if ( WSN_DEBUG_CRITICAL > 0 )
extern WSN_VOID wsn_critical_assert( const char *what, const char *file, WSN_U32 line );
#define WSN_CRITICAL_ASSERT( what ) wsn_critical_assert( (what), __FILE__, __LINE__ )
#else
#define WSN_CRITICAL_ASSERT( what ) do { } while(0)
#endif


/**********************************************************************************
 * critical section and scheduler lock
 *
 * WSN_ENTER_CRITICAL .. WSN_EXIT_CRITICAL
 *	A real critical section: interrupts stay **masked for the whole body** and
 *	the scheduler is locked at the same time. The shared kernel structures
 *	(ready lists, tick list, TCB state) are modified by ISRs as well - the
 *	tick wake-up walks the same lists - so a scheduler lock alone cannot
 *	protect them.
 *	EXIT drops the lock first, then schedules (still with interrupts masked)
 *	and restores the interrupt state last, so one critical section costs
 *	exactly one save/restore pair.
 *
 * WSN_SCHED_LOCK .. WSN_SCHED_UNLOCK
 *	Scheduler lock only, interrupts stay enabled. For sequences that must not
 *	be preempted by a task switch but do need interrupts to run (delay_us()
 *	measures time from the SysTick counter, for example).
**********************************************************************************/
#define WSN_ENTER_CRITICAL() \
	do{\
		CPU_ENTER_CRITICAL();\
		++wsn_sched_lock;\
	}while(0)

#define WSN_EXIT_CRITICAL() \
	do{\
		if( wsn_sched_lock > 0 ) { --wsn_sched_lock; }\
		else { WSN_CRITICAL_ASSERT( "scheduler lock underflow in WSN_EXIT_CRITICAL" ); }\
		if( wsn_sched_lock == 0 )\
			wsn_task_sched_locked();\
		CPU_EXIT_CRITICAL();\
	}while(0)

#define WSN_EXIT_CRITICAL_NOT_SCHED() \
	do{\
		if( wsn_sched_lock > 0 ) { --wsn_sched_lock; }\
		else { WSN_CRITICAL_ASSERT( "scheduler lock underflow in WSN_EXIT_CRITICAL_NOT_SCHED" ); }\
		CPU_EXIT_CRITICAL();\
	}while(0)

#define WSN_SCHED_LOCK() \
	do{\
		CPU_SR wsn_sr_ = port_sr_save();\
		++wsn_sched_lock;\
		port_sr_restore( wsn_sr_ );\
	}while(0)

#define WSN_SCHED_UNLOCK() \
	do{\
		CPU_SR wsn_sr_ = port_sr_save();\
		if( wsn_sched_lock > 0 ) { --wsn_sched_lock; }\
		else { WSN_CRITICAL_ASSERT( "scheduler lock underflow in WSN_SCHED_UNLOCK" ); }\
		if( wsn_sched_lock == 0 )\
			wsn_task_sched_locked();\
		port_sr_restore( wsn_sr_ );\
	}while(0)


/** The bottom half of an interrupt releases interrupts but keeps the scheduler
 *  locked while it runs the (potentially long) deferred handlers. Must be
 *  paired with WSN_EXIT_CPU_ENTER_CRITICAL_NOT_SCHED(). */
#define WSN_ENTER_CPU_EXIT_CRITICAL() \
	do{\
		++wsn_sched_lock;\
		CPU_EXIT_CRITICAL();\
	}while(0)

#define WSN_EXIT_CPU_ENTER_CRITICAL_NOT_SCHED() \
	do{\
		CPU_ENTER_CRITICAL();\
		if( wsn_sched_lock > 0 ) { --wsn_sched_lock; }\
		else { WSN_CRITICAL_ASSERT( "scheduler lock underflow in WSN_EXIT_CPU_ENTER_CRITICAL_NOT_SCHED" ); }\
	}while(0)


/**********************************************************************************
 * interrupt entry / exit
 *
 * Only the few lines that maintain wsn_int_nesting run with interrupts masked;
 * the ISR body itself runs with interrupts enabled, so a higher priority
 * interrupt can nest into it. wsn_int_exit() only switches tasks at the
 * outermost level, when the nesting count drops back to zero.
**********************************************************************************/
#define WSN_ENTER_INTERRUPT( ) \
			do{\
				CPU_ENTER_CRITICAL();\
				if( wsn_os_active != WSN_OS_RUNNING ) {\
					CPU_EXIT_CRITICAL();\
					return;\
				}\
				++wsn_int_nesting;\
				CPU_EXIT_CRITICAL();\
			}while(0)

#define WSN_EXIT_INTERRUPT( ) \
			do{\
				CPU_ENTER_CRITICAL();\
				if( wsn_int_nesting > 0 )\
					--wsn_int_nesting;\
				if( wsn_int_nesting == 0 )\
					wsn_int_exit();\
				CPU_EXIT_CRITICAL();\
			}while(0)



extern WSN_VOID wsn_os_init( WSN_VOID );
extern WSN_VOID wsn_os_start( WSN_VOID );


#define	bitset( data, offset ) ( data |= ( 1 << offset ) )
#define	bitclr( data, offset ) ( data &= ~( 1 << offset ) )
#define	wsn_sizeof(type)	( (unsigned int)( (type *)0 + 1 ) )

extern WSN_VOID bit_set( WSN_U32 *bitmap, WSN_U32 prio );
extern WSN_VOID bit_clr( WSN_U32 *bitmap, WSN_U32 prio );
extern WSN_S32 bit_search_first_one( WSN_VOID *base , WSN_U32 offset , WSN_U32 width);
extern WSN_U8 *wsn_memset( WSN_U8 *p_src, WSN_U8 byte, WSN_U32 count );
extern WSN_U32 wsn_strlen( WSN_U8 *s );
extern WSN_VOID wsn_strcpy( WSN_U8 *src, WSN_U8 *dec ,WSN_U32 len );
extern WSN_S8 wsn_strcmp( WSN_U8 *src, WSN_U8 *dst );
extern WSN_S8 wsn_strcmplen( WSN_U8 *src, WSN_U8 *dst, WSN_U32 len );

extern WSN_BOOL wsn_str2int( WSN_U8 *int_str, WSN_U32 *int_ptr );


#endif/*WSN_SYSTEM_H_*/
