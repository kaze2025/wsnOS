/**
 * @file sys_time.c
 * Unix 时间 + 时区偏移 -> 本地日期/时间，不依赖 C 库。
 *
 * Howard Hinnant 的 civil_from_days() 把自 1970-01-01 起的天数
 * 转成 y/m/d；星期几也由同一个天数得出。两个函数都只是对
 * SYS_HAL->unix_ms() 的纯算术，所以模拟器和移植层提供 RTC 的板子上
 * 行为完全一致。
 */

#include "wsn_config.h"

#include "sys_os_hal.h"

#include "sys_time.h"

static const char *const g_weekdays[7] = {
    "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"
};

/* Howard Hinnant 的 civil_from_days：自 1970-01-01 起的天数 -> y/m/d。 */
static void civil_from_days(long long z, int *year, int *month, int *day)
{
    long long  era;
    long long  yoe;
    long long  y;
    unsigned   doe;
    unsigned   doy;
    unsigned   mp;
    unsigned   d;
    unsigned   m;

    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (unsigned)(z - era * 146097);
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y   = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp  = (5 * doy + 2) / 153;
    d   = doy - (153 * mp + 2) / 5 + 1;
    m   = (mp < 10) ? mp + 3 : mp - 9;

    *year  = (int)(y + (m <= 2 ? 1 : 0));
    *month = (int)m;
    *day   = (int)d;
}

void sys_time_now(sys_time_t *out)
{
    double     unix_ms;
    double     local_s;
    long long  secs;
    long long  days;
    long long  rem;

    if (out == NULL)
    {
        return;
    }

    unix_ms = SYS_HAL->unix_ms();
    if (unix_ms < 0.0)
    {
        unix_ms = 0.0;
    }

    local_s = unix_ms / 1000.0 + (double)SYS_HAL->tz_offset_min() * 60.0;
    if (local_s < 0.0)
    {
        local_s = 0.0;
    }
    secs = (long long)local_s;

    days = secs / 86400;
    rem  = secs % 86400;

    out->hour   = (int)(rem / 3600);
    out->minute = (int)((rem % 3600) / 60);
    out->second = (int)(rem % 60);

    civil_from_days(days, &out->year, &out->month, &out->day);
    /* 1970-01-01 是星期四（4）。 */
    out->weekday = (int)((days + 4) % 7);
}

const char *sys_time_weekday(int weekday)
{
    if (weekday < 0 || weekday > 6)
    {
        weekday = 0;
    }
    return g_weekdays[weekday];
}
