/**
 * @file js_ui_demo.c
 * JavaScript 驱动 LVGL：`wsnOS.exe jsui`。
 *
 * 一个 wsnOS 任务同时独占 JerryScript 引擎和 LVGL：
 *
 *   js_ui_task
 *     js_bindings_lvgl_setup()   lv_init() + 打开 /vbus/lcd 和 /vbus/touch
 *     js_engine_init()           注册 console / os / lv
 *     js_engine_run(script)      脚本构建 UI 并运行自己的循环：
 *                                  while (...) { ...; lv.update(); os.sleep(10); }
 *     js_engine_deinit()
 *     lv_timer_handler() 循环    脚本结束后保持窗口存活
 *
 * 只在该任务中访问 LVGL。面板设备在自己的 wsnOS 任务中驱动窗口
 * 消息泵；渲染与控件留在本任务，这与 app/lvgl_demo.c 的约定相同。
 *
 * 只要脚本通过 os.sleep() 或 lv.update() 让出 CPU，脚本看门狗就保持
 * 5 秒窗口；不主动让出、一直空转的脚本仍会被中止。
 */

#include "wsn_api.h"
#include "wsn_test.h"
#include "wsn_services.h"

#if (CONFIG_JS > 0) && (CONFIG_LVGL > 0)

#include "js_engine.h"
#include "js_app.h"
#include "js_bindings_lvgl.h"
#include "lv_port.h"

#define JS_UI_TASK_STACK_SIZE  (32 * 1024u)
#define JS_UI_TIMEOUT_MS       5000u

static WSN_TASK_TCB g_js_ui_tcb;
static PORT_STACK   g_js_ui_stack[JS_UI_TASK_STACK_SIZE];

/* 当 fs_win32/apps/ui.js 和扁平回退脚本都不存在时使用。 */
static const char g_embedded_ui_script[] =
    "var w = lv.label('Hello from JavaScript', 40, 40);\n"
    "lv.set_text_color(w, 0x0891b2);\n"
    "var clicks = 0;\n"
    "var b = lv.button('Click me', 40, 110);\n"
    "lv.on(b, 'click', function () {\n"
    "  clicks++;\n"
    "  lv.set_text(b, 'Clicks: ' + clicks);\n"
    "});\n"
    "var t = lv.label('', 40, 190);\n"
    "var start = os.uptime();\n"
    "while (true) {\n"
    "  lv.set_text(t, 'uptime ' + (os.uptime() - start) + ' ms');\n"
    "  lv.update();\n"
    "  os.sleep(50);\n"
    "}\n";

static WSN_VOID js_ui_task(WSN_VOID)
{
    js_app_t app;
    const char *source = g_embedded_ui_script;
    size_t length = sizeof(g_embedded_ui_script) - 1;
    int rc;

    wsn_printf("[jsui] task started\r\n");

    if (js_bindings_lvgl_setup() != 0)
    {
        wsn_printf("[jsui] LVGL display init failed\r\n");
        while (1)
        {
            wsn_sleep(SEC2TICKS(1));
        }
    }

    if (js_app_load(&app, wsn_demo_arg, "apps/ui.js", "ui.js") == 0)
    {
        wsn_printf("[jsui] running %s (%u bytes)\r\n",
                   app.path, (unsigned)app.length);
        source = app.data;
        length = app.length;
    }
    else
    {
        wsn_printf("[jsui] no script file found, running embedded script\r\n");
    }

    if (js_engine_init() != 0)
    {
        wsn_printf("[jsui] engine init failed\r\n");
        js_app_free(&app);
        while (1)
        {
            wsn_sleep(SEC2TICKS(1));
        }
    }

    rc = js_engine_run(source, length, JS_UI_TIMEOUT_MS);
    wsn_printf("[jsui] script %s\r\n", rc == 0 ? "finished OK" : "failed");

    js_engine_deinit();
    js_app_free(&app);

    /* 脚本结束后继续渲染（窗口输入、动画）。 */
    while (js_bindings_lvgl_ready())
    {
        int32_t wait_ms = lv_timer_handler();

        if (lv_port_display_closed())
        {
            wsn_printf("[jsui] window closed, exiting.\r\n");
            wsn_console_flush();
            wsn_system_exit(0);
        }
        if (wait_ms < 2)
        {
            wait_ms = 2;
        }
        else if (wait_ms > 10)
        {
            wait_ms = 10;
        }
        wsn_sleep(MSEC2TICKS((WSN_U32)wait_ms));
    }

    while (1)
    {
        wsn_sleep(SEC2TICKS(1));
    }
}

WSN_VOID wsn_js_ui_test(void)
{
    wsn_task_create(&g_js_ui_tcb, (WSN_U8 *)"jsui",
                    js_ui_task, 5,
                    g_js_ui_stack, JS_UI_TASK_STACK_SIZE, WSN_NULL);
}

#endif /* CONFIG_JS && CONFIG_LVGL */
