/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: main.c
*
*  QQ : 493578882
*
* 描述：
* ============
*  程序入口。根据 argv[1] 选择内置演示之一，缺省为 sleep 测试
*  （原 main.c 的行为）。argv[2] 若存在，则作为 wsn_demo_arg 传给演示
*  （`js`/`jsui` 演示用它从已挂载的文件系统中挑选一个应用）。
*
*  用法：
*    wsnOS                       -> sleep（默认演示）
*    wsnOS <name>                -> 运行指定名称的演示
*    wsnOS js apps/hello.js      -> 运行指定的 JavaScript 应用
*    wsnOS list                  -> 打印可用的演示列表
*
*  同一份源码可编译为 Linux GCC 仿真版本和 Windows MinGW-w64 版本。
****************************************************************************************************/

#include "wsn_api.h"
#include "wsn_test.h"

#if (GCC_EMULATE > 0) && WSN_PLATFORM_WINDOWS
#include "win_log.h"
#endif

#include <string.h>

/* 可选的演示参数（argv[2]）；由 JS 演示读取。 */
const char *wsn_demo_arg = NULL;

typedef void (*demo_fn_t)(void);

typedef struct {
	const char *name;
	demo_fn_t   fn;
	const char *desc;
} demo_entry_t;

static const demo_entry_t demos[] = {
	{ "sleep",  wsn_sleep_test,  "4 tasks sleeping at 2/4/6/8 seconds" },
#if (CONFIG_ROUND_ROBIN > 0)
	{ "slice",  wsn_slice_test,  "time-slice round-robin (note: Windows port is cooperative)" },
#endif
#if (CONFIG_SEMAPHORE > 0)
	{ "sem",    wsn_sem_test,    "semaphore producer/consumer" },
#endif
#if (CONFIG_EVENT_FLAGS > 0)
	{ "eflags", wsn_eflags_test, "event flags pend/post" },
#endif
#if (CONFIG_ASYNC_SIGNAL > 0)
	{ "signal", wsn_signal_test, "async signal handler" },
#endif
#if (CONFIG_MSG_QUEUE > 0)
	{ "mqueue", wsn_mqueue_test, "message queue send/recv" },
#endif
#if (CONFIG_MUTEX > 0)
	{ "mutex",  wsn_mutex_test,  "mutex with priority inheritance" },
#endif
#if (CONFIG_TIMER > 0)
	{ "timer",  wsn_timer_test,  "software timers" },
#endif
#if (CONFIG_CIRCLE_QUEUE > 0 && CONFIG_MEM_MANAGE > 0)
	{ "cqueue", wsn_cqueue_test, "circular queue" },
#endif
#if (CONFIG_MEM_MANAGE > 0)
	{ "mem",    wsn_mem_test,    "dynamic memory manager" },
#endif
#if (GCC_EMULATE > 0)
	/* 纯算术自检，不依赖 LVGL —— Linux 原生构建也能跑（CI 用） */
	{ "selftest", wsn_logic_test, "shell pure-logic checks (deck ring, pager landing)" },
#endif
#if (CONFIG_LVGL > 0)
	{ "lvgl",   wsn_lvgl_test,   "LVGL 9.6 UI in a wsnOS task (Windows simulator)" },
#endif
#if (CONFIG_FS > 0)
	{ "fs",     wsn_fs_test,     "device filesystem (fs_win32/ on the simulator)" },
#endif
#if (CONFIG_JS > 0)
	{ "js",     wsn_js_test,     "JerryScript JavaScript engine running a script" },
#endif
#if (CONFIG_JS > 0 && CONFIG_LVGL > 0)
	{ "jsui",   wsn_js_ui_test,  "JavaScript mini-app driving the LVGL UI" },
#endif
#if (CONFIG_LVGL > 0 && CONFIG_FS > 0)
	{ "watch",  wsn_watch_test,  "system framework (sys_framework) + apps on fs_win32/watch" },
	{ "wsndemo", wsn_wsndemo_test, "minimal system framework: solid home + edge pages, no apps" },
#endif
#if (CONFIG_BDD_PATTERN > 0) && (GCC_EMULATE > 0) && WSN_PLATFORM_WINDOWS
	{ "speaker", wsn_speaker_test, "BDD speaker on the Win32 mixer (tone / PCM / WAV)" },
	{ "video",   wsn_video_test,   "BDD video player (MP4 / MPEG-TS) via Media Foundation" },
#endif
};

static const int demos_count = (int)(sizeof(demos) / sizeof(demos[0]));

static void print_demos(void)
{
	int i;
	wsn_printf("\r\nAvailable demos:\r\n");
	for (i = 0; i < demos_count; i++) {
		wsn_printf("  %-8s  %s\r\n", demos[i].name, demos[i].desc);
	}
	wsn_printf("\r\nUsage: wsnOS [demo_name] [arg]   (default: sleep)\r\n");
#if (CONFIG_JS > 0)
	wsn_printf("       wsnOS js apps/hello.js   run a specific JS application\r\n");
#endif
}

static demo_fn_t pick_demo(int argc, char **argv)
{
	int i;
	if (argc < 2 || argv[1] == NULL || argv[1][0] == '\0') {
		return demos[0].fn;
	}
	if (strcmp(argv[1], "list") == 0 || strcmp(argv[1], "-h") == 0 ||
	    strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "/?") == 0) {
		print_demos();
		return NULL;
	}
	for (i = 0; i < demos_count; i++) {
		if (strcmp(argv[1], demos[i].name) == 0) {
			return demos[i].fn;
		}
	}
	wsn_printf("Unknown demo: %s\r\n", argv[1]);
	print_demos();
	return NULL;
}

int main(int argc, char **argv)
{
	CPU_SR_ALLOC();

	/* 关闭 stdout 的块缓冲，让输出立即到达终端 / 日志文件。否则，当进程
	 * 在缓冲区内容尚未刷出时被杀掉（Windows 测试脚本、`timeout` 等），
	 * 演示看起来就像“没有任何输出”——缓冲区里的文本会被直接丢弃。 */
	setbuf(stdout, NULL);

#if (GCC_EMULATE > 0) && WSN_PLATFORM_WINDOWS
	/* 在打印任何内容之前先启动屏幕上的日志窗口，这样连演示列表 /
	 * “正在启动演示”那一行也会显示在其中。在环境变量中设置 WSN_LOGWIN=0
	 * 可以不带该窗口运行。 */
	(void)win_log_window_init();
#endif

	demo_fn_t demo = pick_demo(argc, argv);
	if (demo == NULL) {
		return 1;
	}

	wsn_demo_arg = (argc >= 3 && argv[2] != NULL && argv[2][0] != '\0')
	               ? argv[2] : NULL;

	wsn_printf("wsnOS: launching demo '%s'\r\n",
	           (argc >= 2 && argv[1] && argv[1][0]) ? argv[1] : "sleep");

	CPU_ENTER_CRITICAL();

	bsp_init();
	wsn_os_init();

	demo();

	wsn_os_start();

	CPU_EXIT_CRITICAL();

	wsn_printf("! wsn OS err \r\n");
	while (1) {}
	return 0;
}
