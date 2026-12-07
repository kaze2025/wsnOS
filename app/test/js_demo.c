/**
 * @file js_demo.c
 * wsnOS 的 JerryScript 演示。
 *
 * 一个 wsnOS 任务独占该引擎：它通过已挂载的文件系统加载脚本
 * （默认 fs_win32/apps/js_demo.js，见 js_app.c），否则使用内嵌脚本，
 * 然后运行脚本并释放引擎堆。看门狗会中止运行时间超过 JS_TIMEOUT_MS
 * 的脚本，因此有缺陷的脚本无法冻结 RTOS。
 *
 * 脚本运行期间，`os.sleep()` 通过 wsn_sleep() 让出 CPU，
 * 在 Windows 模拟器上，这正是其他任务（包括推进 tick 的空闲任务）
 * 得以运行的方式。
 */

#include "wsn_api.h"
#include "wsn_test.h"

#if (CONFIG_JS > 0)

#include <stdio.h>

#include "js_engine.h"
#include "js_app.h"

/* x64 上 32K 个 PORT_STACK 元素 = 256 KB 纤程栈；解析器与
 * JSON/RegExp 代码会递归，因此不要把它缩到几 KB。 */
#define JS_TASK_STACK_SIZE  (32 * 1024u)
#define JS_TIMEOUT_MS       5000u

static WSN_TASK_TCB g_js_tcb;
static PORT_STACK   g_js_stack[JS_TASK_STACK_SIZE];

/* 当 fs_win32/apps/js_demo.js 和扁平回退脚本都不存在时使用。 */
static const char g_embedded_script[] =
    "console.log('hello from ' + os.engine() + ' on wsnOS');\n"
    "\n"
    "var start = os.uptime();\n"
    "for (var i = 1; i <= 5; i++) {\n"
    "  console.log('tick ' + i + '  uptime=' + (os.uptime() - start) + ' ms');\n"
    "  os.sleep(200);\n"
    "}\n"
    "console.log('script done after ' + (os.uptime() - start) + ' ms');\n"
    "\n"
    "function fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }\n"
    "console.log('fib(15) = ' + fib(15));\n"
    "\n"
    "var when = new Date();\n"
    "console.log('Date: ' + when.toString());\n";

static WSN_VOID js_task(WSN_VOID)
{
    js_app_t app;
    const char *source = g_embedded_script;
    size_t length = sizeof(g_embedded_script) - 1;
    int rc;

    wsn_printf("[js] task started\r\n");

    if (js_app_load(&app, wsn_demo_arg, "apps/js_demo.js", "js_demo.js") == 0)
    {
        wsn_printf("[js] running %s (%u bytes)\r\n",
                   app.path, (unsigned)app.length);
        source = app.data;
        length = app.length;
    }
    else
    {
        wsn_printf("[js] no script file found, running embedded script\r\n");
    }

    if (js_engine_init() != 0)
    {
        wsn_printf("[js] engine init failed\r\n");
        js_app_free(&app);
        while (1)
        {
            wsn_sleep(SEC2TICKS(1));
        }
    }

    rc = js_engine_run(source, length, JS_TIMEOUT_MS);
    wsn_printf("[js] script %s\r\n", rc == 0 ? "finished OK" : "failed");

    js_engine_deinit();
    js_app_free(&app);

    /* 与其他 wsnOS 演示一样，保持演示进程存活。 */
    while (1)
    {
        wsn_sleep(SEC2TICKS(1));
    }
}

WSN_VOID wsn_js_test(void)
{
    wsn_task_create(&g_js_tcb, (WSN_U8 *)"js",
                    js_task, 5,
                    g_js_stack, JS_TASK_STACK_SIZE, WSN_NULL);
}

#endif /* CONFIG_JS */
