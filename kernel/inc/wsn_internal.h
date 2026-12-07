/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_internal.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/



#ifndef WSN_INTERNAL_H_
#define WSN_INTERNAL_H_

#include "wsn_type.h"
#include "wsn_platform.h"
#include "wsn_idle.h"
#include "wsn_list.h"
#include "wsn_obj.h"
#include "wsn_pend.h"
#include "wsn_sched.h"
#include "wsn_system.h"
#include "wsn_task.h"
#include "wsn_tick.h"
#include "wsn_port.h"
#include "irq_num_table.h"
#include "bdd_init_table.h"


#if( CONFIG_FATFS_MODULE > 0 )
	#include "ff.h"
#endif


#include "cpu.h"

#if( CONFIG_MEM_MANAGE > 0 )
	#include "wsn_mem.h"
#endif


#if( CONFIG_MSG_QUEUE > 0 )
	#include "wsn_msg_queue.h"
#endif

#if( CONFIG_EVENT_FLAGS > 0 )
	#include "wsn_event_flags.h"
#endif


#if( CONFIG_SEMAPHORE > 0 )
	#include "wsn_sem.h"
#endif

#if( CONFIG_MUTEX > 0 )
	#include "wsn_mutex.h"
#endif

#if( CONFIG_ASYNC_SIGNAL > 0 )
	#include "wsn_signal.h"
#endif

#if( CONFIG_TIMER > 0 )
	#include "wsn_timer.h"
#endif

#if( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )
	#include "wsn_task_0.h"
#endif

#if ( CONFIG_CIRCLE_QUEUE > 0 )
	#include "wsn_circle_queue.h"
#endif

#if ( CONFIG_TASK_MONITOR > 0 )
	#include "wsn_monitor.h"
#endif


#if( CONFIG_IRQ_PATTERN > 0 )
	#include "wsn_irq.h"
#endif



#if( CONFIG_BDD_PATTERN > 0 )
	#include "wsn_bdd.h"
#endif




#if ( GCC_EMULATE > 0 )
	#include <stdio.h>
	#include <stdlib.h>

	#if WSN_PORT_EMULATE_FIBER
		/* Windows port (MinGW-w64): no ucontext / signal / setitimer.
		 * Win32 fibers + CreateTimerQueueTimer replace them. */
		#ifndef _WIN32_WINNT
		#  define _WIN32_WINNT 0x0600  /* Vista+: needed so fibersapi.h exposes IsThreadAFiber */
		#endif
		#include <windows.h>
	#elif WSN_PLATFORM_LINUX
		#include <unistd.h>
		#include <pthread.h>
		#include <errno.h>
		#include <sys/time.h>
		#include <sys/select.h>
		#include <sys/types.h>
		#include <ucontext.h>
		#include <signal.h>
	#endif

#endif



#endif /* WSN_INTERNAL_H_ */
