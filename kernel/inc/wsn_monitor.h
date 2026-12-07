/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_monitor.h
*
*  QQ : 493578882
*
* Description:
* ============
*  Runtime health monitor.
*
*  wsn_monitor_init() creates one low-priority kernel task which, every
*  CONFIG_MONITOR_INTERVAL_MS, prints:
*
*    - every task: id, name, priority, state, block reason
*    - its stack high-water mark (peak bytes used / stack size)
*    - its share of CPU time since the previous report
*    - the kernel heap: used / free / largest free block / fragmentation
*
*  The task list comes from the all-task registry (wsn_all_task_list), the
*  stack numbers from the painting port_stack_init() does, the CPU numbers
*  from task_runtime_switch().
*
*  Enabled by CONFIG_TASK_MONITOR in wsn_config.h.
****************************************************************************************************/
#ifndef WSN_MONITOR_H_
#define WSN_MONITOR_H_

/** create the monitor task; called by wsn_os_init() when CONFIG_TASK_MONITOR > 0 */
extern WSN_VOID wsn_monitor_init( WSN_VOID );

/** print one report right now (also used by the monitor task itself) */
extern WSN_VOID wsn_monitor_report( WSN_VOID );

#endif /* WSN_MONITOR_H_ */
