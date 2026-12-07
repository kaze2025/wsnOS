/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_config.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/

#ifndef WSN_CONFIG_H_
#define WSN_CONFIG_H_

#include "wsn_platform.h"   /* WSN_PLATFORM_* / WSN_PORT_EMULATE_FIBER */


/* 指针宽度自动跟随目标：仿真宿主（Win64 / Linux LP64）是 64 位，
 * Cortex-M 是 32 位。也可以在命令行上 -D_WSN_64=... 覆盖。 */
#ifndef _WSN_64
#  if defined(_WIN64) || defined(__LP64__) || ( defined(__SIZEOF_POINTER__) && ( __SIZEOF_POINTER__ == 8 ) )
#    define _WSN_64				1	/** 64-bits OS */
#  else
#    define _WSN_64				0	/** 32-bits OS（Cortex-M 等） */
#  endif
#endif

/* “是不是 GCC 模拟器构建”：有宿主（Windows / Linux）就是，裸机就不是。
 * 命令行 -DGCC_EMULATE=... 优先。 */
#ifndef GCC_EMULATE
#  if WSN_PLATFORM_WINDOWS || WSN_PLATFORM_LINUX
#    define GCC_EMULATE			1
#  else
#    define GCC_EMULATE			0
#  endif
#endif


#define    CONFIG_LITTLE_ENDIAN         1

#define    CONFIG_ROUND_ROBIN           1			/** enable the round-robin */

#define    CONFIG_SEMAPHORE             1			/** enable the semaphore */

#define    CONFIG_EVENT_FLAGS           1			/** enable the event flags */

#define    CONFIG_ASYNC_SIGNAL          1			/** enable the asynchronous signal */

#define    CONFIG_TIMER                 1			/** enable the timer */

#define    CONFIG_MSG_QUEUE             1			/** enable the message queue */

#define    CONFIG_MUTEX                 1			/** enable the mutex */

#define    CONFIG_IRQ_PATTERN           1			/** enable the interrupt pattern */

#define	   CONFIG_BDD_PATTERN			1			/** enable the bus-device-driver pattern */

#define    CONFIG_MEM_MANAGE			1			/** enable the memory manage */

#define    CONFIG_CIRCLE_QUEUE		1			/** enable the circle queue pattern */

/**
 * LittlevGL (LVGL) GUI demo.
 *
 * 1 = build LVGL + the display port (third_party/os_port/lvgl) + the
 *     `wsnOS lvgl` demo
 * 0 = leave LVGL out entirely (keeps the binary lean)
 *
 * The Windows makefile also exposes a command-line switch that overrides
 * this default:  make -f Makefile.mingw LVGL=0
 *
 * LVGL itself only calls wsnOS interfaces (wsn_get_msec / wsn_sleep /
 * wsn_mem_* and the BDD display/input devices). The platform-specific half -
 * window, frame buffer, touch/key events - is behind the /vbus/lcd and
 * /vbus/touch devices: on the Windows simulator those are
 * bdd/bdd_lcd/ and bdd/bdd_touch/. A board or another host
 * enables LVGL by providing the same two devices.
 */
#ifndef CONFIG_LVGL
#  if WSN_PLATFORM_WINDOWS && (GCC_EMULATE > 0)
#    define CONFIG_LVGL             1
#  else
#    define CONFIG_LVGL             0
#  endif
#endif

/**
 * GIF 动画（LVGL 的 lv_gif 控件 + AnimatedGIF 解码器）。
 *
 * 1 = 编进解码器，框架提供 sys_ui_gif()（C）和 lv.gif()（脚本）
 * 0 = 两者都不存在：C 侧 sys_ui_gif() 变成返回 NULL 的空壳，脚本侧没有
 *     lv.gif（脚本不需要改代码，只是这条动画不会出现）
 *
 * 依赖 LVGL：CONFIG_LVGL = 0 时这里恒为 0。Makefile 用 GIF=0/1 覆盖默认值。
 * GIF 控件自己的帧缓冲默认 ARGB8888（不受 LCD_DEPTH 影响）：
 * 一个 176x176 的动画占 124 KB（每个 gif 一块），
 * 打开 sys_ui_gif() 返回的控件还可以再调 lv_gif_set_color_format() 减半。
 */
#ifndef CONFIG_GIF
#  define CONFIG_GIF                (CONFIG_LVGL > 0 ? 1 : 0)
#endif

/**
 * LCD 像素格式 / 颜色深度。
 *
 * 16 = RGB565（默认）：帧缓冲、LVGL 绘制缓冲和刷新带宽都减半。
 *      UI 的半透明、渐变、图标 alpha 仍然有效——LVGL 在写入帧缓冲之前
 *      就混合好了，只是最终帧缓冲本身不带 alpha。
 * 32 = ARGB8888：帧缓冲带逐像素 alpha，内存与带宽翻倍；需要显示控制器
 *      再把 UI 叠到视频/摄像头之上做逐像素合成时选它。
 *
 * 只影响 /vbus/lcd 的帧缓冲格式和 LVGL 的默认绘制格式；GIF / 画布 /
 * 带 alpha 的图片如果显式要求 ARGB8888，仍按自己的格式分配，内存不会
 * 跟着减半。
 *
 * 命令行覆盖（会触发全量重编）：
 *     make -f Makefile.mingw LCD_DEPTH=32
 */
#ifndef CONFIG_LCD_COLOR_DEPTH
#  define CONFIG_LCD_COLOR_DEPTH    16
#endif
#if ( CONFIG_LCD_COLOR_DEPTH != 16 ) && ( CONFIG_LCD_COLOR_DEPTH != 32 )
#  error "CONFIG_LCD_COLOR_DEPTH must be 16 (RGB565) or 32 (ARGB8888)"
#endif
#define CONFIG_LCD_BPP              ( CONFIG_LCD_COLOR_DEPTH / 8 )

/**
 * Built-in JerryScript JavaScript engine.
 *
 * 1 = build JerryScript + the port layer + `wsnOS js` demo
 * 0 = leave the engine out entirely
 *
 * The Makefile forces this to match its JS=0/1 switch. The default enables
 * it on the Windows simulator only; bare-metal ports opt in explicitly
 * (see docs/JS_PORT.md).
 */
#ifndef CONFIG_JS
#  if WSN_PLATFORM_WINDOWS && (GCC_EMULATE > 0)
#    define CONFIG_JS               1
#  else
#    define CONFIG_JS               0
#  endif
#endif

/**
 * Filesystem (port/fs).
 *
 * 1 = build the fs_*() API plus the backend, and the `fs` demo
 * 0 = leave it out
 *
 * The PC simulator mounts the project's fs_win32/ directory as the device
 * volume, so JavaScript applications are loaded from fs_win32/apps/ the same
 * way an MCU loads them from its flash.  An MCU port replaces the PC backend
 * with a FatFs one (see port/fs/fs_backend_fatfs_example.c).
 */
#ifndef CONFIG_FS
#  if ( GCC_EMULATE > 0 )
#    define CONFIG_FS               1
#  else
#    define CONFIG_FS               0
#  endif
#endif

#define    CONFIG_FATFS_MODULE			0			/** enable the fafts module */

#define    CONFIG_OBJ_DELETE            1			/** enable delete the object */

#define	CONFIG_TASK_PRIORITY_CHANGE     0			/** enable change the task priority */

	


#define	CONFIG_USER_HOOK                1


/**
 * Runtime health monitor (kernel/src/wsn_monitor.c).
 *
 * 1 = a low-priority kernel task prints one report every
 *     CONFIG_MONITOR_INTERVAL_MS containing:
 *       - every task's id / name / priority / state / block reason
 *       - its stack high-water mark (peak used / total)
 *       - its share of CPU time since the previous report
 *     followed by the kernel heap statistics.
 * 0 = no monitor task (the kernel is then identical to the original).
 */
#ifndef CONFIG_TASK_MONITOR
#define    CONFIG_TASK_MONITOR          1
#endif

#if ( CONFIG_TASK_MONITOR > 0 )
	#define    CONFIG_MONITOR_INTERVAL_MS   10000u	/** report period, milliseconds */
	#define    CONFIG_MONITOR_MAX_TASKS     24		/** biggest task table the report can print */
	#define    CONFIG_MONITOR_TASK_PRIO     ( CONFIG_TASK_PRIORITY_MAX - 1 )	/** lowest priority above idle */
	#if ( GCC_EMULATE > 0 )
		/* 模拟器实测峰值 ~10.4 KB（79 分钟会话），留 2.3 倍余量 */
		#define    CONFIG_MONITOR_STACK_SIZE  3*1024u
	#else
		#define    CONFIG_MONITOR_STACK_SIZE  256u
	#endif
#endif

/**
 * Critical-section debug checks.
 *
 * 1 = an ENTER without a matching EXIT (or the reverse) is reported when the
 *     scheduler-lock count would underflow, instead of being silently clamped.
 * 0 = no check (default; production builds pay nothing).
 *
 * The check only prints - it never changes the control flow of the kernel.
 */
#ifndef WSN_DEBUG_CRITICAL
#define    WSN_DEBUG_CRITICAL           0
#endif

/**
 * Byte written over the unused part of every task stack at task start.
 * port_stack_init() paints the stack, the monitor scans for the deepest
 * overwritten byte (= stack high-water mark).
 */
#define    WSN_STACK_PATTERN            0xA5u


#define CONFIG_TASK_PRIORITY_MAX        31

#define CONFIG_TICK_LIST_NUM            10	

#if ( GCC_EMULATE > 0 )
	/* 模拟器实测峰值 ~9.7 KB；idle 只空转，1.6 倍余量 */
	#define CONFIG_IDLE_STACK_SIZE          2*1024u
#else
	#define CONFIG_IDLE_STACK_SIZE          128u
#endif



#if ( CONFIG_ROUND_ROBIN > 0 )

	#define	 CONFIG_SLICE_TIMES_DEF     5		/** time slice default value */

#endif

#if ( CONFIG_IRQ_PATTERN > 0 )

	#define 	CONFIG_INT_BOTTOM       1		/** if configure the interrupt pattern , you can select whether enable the interrupt bottom half */

	#define	CONFIG_IRQ_NUM_MAX			5		/** the max interrupt number( <=255 ), support interrupt number is 0~CONFIG_IRQ_NUM_MAX-1 */
	#define	INVALID_IRQ_NUM	CONFIG_IRQ_NUM_MAX

	#if( CONFIG_INT_BOTTOM > 0)
		#if ( GCC_EMULATE > 0 )
			/* 模拟器实测峰值 ~10.2 KB，留 3 倍余量 */
			#define CONFIG_INT_BTM_STACK_SIZE	4*1024u
		#else
			#define CONFIG_INT_BTM_STACK_SIZE	516u
		#endif
		
		
	#endif

#endif


#if ( CONFIG_MSG_QUEUE > 0 )
	#define CONFIG_MSG_MAX				1024		/** max messages cap */
#endif

#if( CONFIG_ASYNC_SIGNAL > 0 || CONFIG_TIMER > 0 )
	#if ( GCC_EMULATE > 0 )
		/* 和中断下半部同类工作（定时器 / 异步信号），按它的峰值给 */
		#define CONFIG_TASK0_STACK_SIZE		4*1024u
	#else
		#define CONFIG_TASK0_STACK_SIZE		516u
	#endif
	

	#if( CONFIG_ASYNC_SIGNAL > 0 )
		#define	CONFIG_SIGNAL_MAX		10			/** the max signal number,support interrupt number is 0～CONFIG_SINGAL_NUMBER-1 */
		#define	CONFIG_ACTIVE_SIGNAL_MAX 	10		/** support CONFIG_ACTIVE_SIGNAL_MAX of signal handlers waiting for process */
	#endif


#endif

#if ( CONFIG_BDD_PATTERN > 0 )
	#define CONFIG_DEV_NAME_LEN_MAX		20
#endif



#if( CONFIG_MEM_MANAGE > 0 )
/*
 * Size of the kernel heap handed to os_mem_init() (kernel/src/wsn_obj.c).
 *
 * Bare metal: 10 KB, as originally shipped - on an MCU this pool IS the heap.
 *
 * PC simulator (GCC_EMULATE): every subsystem allocates from this one pool
 * via wsn_mem_alloc(): LVGL (custom allocator, see
 * third_party/os_port/lvgl/lv_port_mem.c), the JavaScript HAL
 * (third_party/os_port/js/js_hal_pc.c) and the filesystem backend
 * (port/fs/fs_backend_pc.c).  LVGL alone needs ~128 KB for the 800x480
 * partial draw buffer plus its widget/font objects.  The watch demo also
 * draws full-screen transformed page transitions, and LVGL has to put such
 * an object into a temporary ARGB layer clipped to the refresh band; with
 * the JS VM, the filesystem and all eight pages alive at the same time 2 MB
 * left only a few KB spare, so the simulator pool is 8 MB here.  It is a
 * static array in BSS - no cost on a real board, which keeps the 10 KB
 * default.
 */
#  if ( GCC_EMULATE > 0 )
	#define		CONFIG_MEM_SIZE				( 8 * 1024 * 1024 )
#  else
	#define		CONFIG_MEM_SIZE				10*1024
#  endif
#endif


#endif /* WSN_CONFIG_H_ */
