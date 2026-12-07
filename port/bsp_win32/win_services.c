/**
 * @file win_services.c
 * port/wsn_services.h 的 Windows BSP 实现。
 *
 * 对第三方集成层而言，主机控制台、主机墙上时钟和主机进程退出调用
 * 只在这里使用。文件系统后端、JavaScript HAL 和 GUI 栈都改为调用
 * wsnOS 的通用服务，因此它们自身不含任何 <windows.h>/<stdio.h>/<time.h>
 * 相关代码。
 */

#include "wsn_config.h"
#include "wsn_platform.h"

#if (GCC_EMULATE > 0) && WSN_PLATFORM_WINDOWS

#include "wsn_services.h"
#include "win_log.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

/*----------------------------------------------------------------------------
 * 控制台
 *--------------------------------------------------------------------------*/
WSN_VOID wsn_console_write(const char *data, WSN_U32 len)
{
    if (data != NULL && len > 0)
    {
        (void)fwrite(data, 1, (size_t)len, stdout);
        /* 控制台是给人看的，而且 tools/tests 的回归脚本一边跑一边读这个
         * 文件：重定向到文件时 stdout 是整块缓冲的，不冲就是几百行之后才
         * 看见 —— 断言会以为事件迟到了。 */
        (void)fflush(stdout);
        /* 同样的字节也送往屏幕日志窗口（时间戳在那里按行添加；
         * stdout 的内容保持逐字节不变）。 */
        win_log_write(data, (int)len);
    }
}

WSN_VOID wsn_console_flush(WSN_VOID)
{
    fflush(stdout);
}

/*----------------------------------------------------------------------------
 * 墙上时钟
 *--------------------------------------------------------------------------*/
double wsn_get_unix_msec(WSN_VOID)
{
    FILETIME ft;
    ULARGE_INTEGER li;

    GetSystemTimeAsFileTime(&ft);
    li.LowPart  = ft.dwLowDateTime;
    li.HighPart = ft.dwHighDateTime;

    /* 以 100 ns 为单位，起点是 1601-01-01；到 1970 年共有 116444736000000000 个。 */
    return (double)(li.QuadPart - 116444736000000000ULL) / 10000.0;
}

WSN_S32 wsn_get_tz_offset_min(WSN_VOID)
{
    TIME_ZONE_INFORMATION tzi;
    DWORD id;
    LONG  bias;

    id   = GetTimeZoneInformation(&tzi);
    bias = tzi.Bias;
    if (id == TIME_ZONE_ID_DAYLIGHT)
    {
        bias += tzi.DaylightBias;
    }

    /* Windows 的 Bias 表示“本地时间加上多少分钟才得到 UTC”，
     * 即格林威治以西为正。wsnOS 的 API 要求的是向东的分钟数。 */
    return (WSN_S32)(-bias);
}

/*----------------------------------------------------------------------------
 * 进程退出
 *--------------------------------------------------------------------------*/
WSN_VOID wsn_system_exit(WSN_S32 code)
{
    fflush(stdout);
    exit((int)code);
    for (;;)
    {
        /* exit() 不会返回；这里只是让编译器满意。 */
    }
}

#endif /* GCC_EMULATE && WSN_PLATFORM_WINDOWS */
