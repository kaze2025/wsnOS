/**
 * @file sys_os_hal.c
 * sys_os_hal.h 的唯一实现。
 *
 * 每个成员都转发到一个 wsnOS 接口 —— 内核的时钟与睡眠、移植层的
 * 控制台 / RTC / 退出、内核的任务创建。它们都不是平台相关的，所以
 * 本文件在模拟器和板子上原样编译：硬件差异在它下层的内核和移植层里。
 *
 * 这是 sys_framework/ 里唯一包含 wsnOS 头文件的文件；框架的其余部分
 * 只看到 sys_os_hal.h。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "wsn_api.h"            /* wsn_get_msec、wsn_sleep、wsn_task_create   */
#include "wsn_services.h"       /* wsn_console_*、wsn_get_unix_msec 等        */

#include "sys_os_hal.h"

#include <stdarg.h>
#include <stdio.h>              /* vsnprintf：标准 C，不是平台代码          */

/* 框架运行的 UI 任务。每个程序只有一个框架，所以存储放在这里而不是
 * 调用方（参见 wsn_task_create()）。 */
#define HAL_STACK_MAX           (8u * 1024u)
#define HAL_STACK_DEFAULT       (8u * 1024u)

static WSN_TASK_TCB             g_tcb;
static PORT_STACK               g_stack[HAL_STACK_MAX];

/* wsn_get_msec() 在某些移植层上是函数，在另一些上是基于 tick 计数器的
 * 宏，所以这张表无论如何都会得到一个真正的函数。 */
static uint32_t hal_now_ms(void)
{
    return (uint32_t)wsn_get_msec();
}

/* printf 风格输出。可变参数函数无法转发给另一个可变参数函数，所以
 * 在这里格式化好，再交给移植层的控制台服务；在宿主移植层上，该服务
 * 同时写终端和模拟器的日志窗口。 */
static int hal_log(const char *fmt, ...)
{
    char    buf[512];
    va_list ap;
    int     len;

    if (fmt == NULL)
    {
        return 0;
    }

    va_start(ap, fmt);
    len = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    if (len <= 0)
    {
        return 0;
    }
    if ((size_t)len >= sizeof(buf))
    {
        len = (int)sizeof(buf) - 1;     /* 已截断，仍保证结尾有终止符      */
    }
    wsn_console_write(buf, (WSN_U32)len);
    return len;
}

static void hal_sleep_ms(uint32_t ms)
{
    /* wsn_sleep() 接受内核 tick。wsnOS 在它支持的所有移植层上都以
     * 1 毫秒为 tick 基准（wsn_get_msec() 就是按同一系数换算的 tick
     * 计数器），所以毫秒值直接透传；ms == 0 表示让出 CPU，这正是帧循环
     * 在当前帧还有活要干时想要的。 */
    (void)wsn_sleep((WSN_U32)ms);
}

static int hal_task_start(const char *name, void (*entry)(void),
                          uint32_t prio, uint32_t stack_units)
{
    WSN_U32 units = (stack_units != 0u) ? stack_units : HAL_STACK_DEFAULT;

    if (units > HAL_STACK_MAX)
    {
        units = HAL_STACK_MAX;
    }
    /* wsn_task_create() 接受 WSN_U16 元素数：避免 0x10000 回绕成 0
     * （那会变成"没有栈"）。 */
    if (units > 0xFFFFu)
    {
        units = 0xFFFFu;
    }
    if (entry == NULL)
    {
        return -1;
    }

    return (wsn_task_create(&g_tcb,
                            (WSN_U8 *)((name != NULL) ? name : "sys"),
                            (WSN_TASK_CODE)entry,
                            (WSN_U32)prio,
                            g_stack,
                            (WSN_U16)units,
                            WSN_NULL) == WSN_ERR_NON) ? 0 : -1;
}

static const sys_os_hal_t g_hal =
{
    .now_ms        = hal_now_ms,
    .sleep_ms      = hal_sleep_ms,
    .log           = hal_log,
    .console_flush = wsn_console_flush,
    .unix_ms       = wsn_get_unix_msec,
    .tz_offset_min = wsn_get_tz_offset_min,
    .system_exit   = wsn_system_exit,
    .task_start    = hal_task_start,
};

const sys_os_hal_t *sys_os_hal_get(void)
{
    return &g_hal;
}

#else

#include "sys_os_hal.h"

const sys_os_hal_t *sys_os_hal_get(void) { return NULL; }

#endif /* CONFIG_LVGL && CONFIG_JS */
