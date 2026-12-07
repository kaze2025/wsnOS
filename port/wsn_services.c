/**
 * @file wsn_services.c
 * port/wsn_services.h 的弱定义、与硬件无关的兜底实现。
 *
 * 板级移植层用强定义覆盖它们（Windows BSP 在
 * port/bsp_win32/win_services.c 中就是这样做的）。有了这些兜底实现，
 * 即使目标板还没有控制台 / RTC，wsnOS 也能链接通过：输出走
 * wsn_printf()，墙上时钟返回 Unix 纪元，wsn_system_exit() 则原地停住。
 */

#include "wsn_services.h"
#include "wsn_api.h"

/* BSP 的强定义会覆盖这里的实现。 */
#define WSN_WEAK    __attribute__((weak))

WSN_WEAK WSN_VOID wsn_console_write(const char *data, WSN_U32 len)
{
    if (data != WSN_NULL && len > 0)
    {
        wsn_printf("%.*s", (int)len, data);
    }
}

WSN_WEAK WSN_VOID wsn_console_flush(WSN_VOID)
{
}

WSN_WEAK double wsn_get_unix_msec(WSN_VOID)
{
    return 0.0;     /* 没有 RTC：JavaScript 的 Date 从 1970 年开始 */
}

WSN_WEAK WSN_S32 wsn_get_tz_offset_min(WSN_VOID)
{
    return 0;       /* UTC 时区 */
}

WSN_WEAK WSN_VOID wsn_system_exit(WSN_S32 code)
{
    (void)code;
    for (;;)
    {
        /* BSP 应覆盖本函数，改为发起复位 / 停机请求。 */
    }
}
