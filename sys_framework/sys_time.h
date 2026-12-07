/**
 * @file sys_time.h
 * 系统框架的墙上时钟。
 *
 * 时钟并不属于某个设备：它来自平台服务
 * wsn_get_unix_msec()（板子上是 RTC，模拟器上是宿主时钟）加上
 * wsn_get_tz_offset_min()，所以这里不读取 <time.h>。如果板上的 RTC 芯片
 * 通过 BDD 设备接入，也只需改这两个函数。
 */

#ifndef SYS_TIME_H_
#define SYS_TIME_H_

#include "sys_interface.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 星期 0..6（0 = 星期日）对应的 "星期日" .. "星期六"。 */
const char *sys_time_weekday(int weekday);

#ifdef __cplusplus
}
#endif

#endif /* SYS_TIME_H_ */
