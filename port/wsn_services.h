/**
 * @file wsn_services.h
 * wsnOS 平台服务。
 *
 * 这是所有跨平台模块（文件系统、JavaScript 引擎、GUI 栈……）都必须使用的
 * 通用 API，借此避免它们直接接触硬件、Windows 模拟 API 或 GCC 模拟层。
 * 具体实现由板级移植层（port/bsp_win32、port/bsp、port/bsp_stm32 等）提供：
 *
 *   wsn_console_write()/wsn_console_flush()  UART / RTT / 主机 stdout
 *   wsn_get_unix_msec()                      RTC；没有 RTC 时返回 0
 *   wsn_get_tz_offset_min()                  本地时区配置
 *   wsn_system_exit()                        停止模拟器 / 让 MCU 停机
 *
 * 这里故意没有列出：wsn_get_msec()、wsn_sleep()、wsn_mem_alloc()、
 * wsn_task_* 以及 fs_*() 文件系统 API —— 它们已经属于内核 / wsnOS
 * 移植层，是第三方代码可以直接使用的接口。
 *
 * 弱定义的兜底实现在 port/wsn_services.c 中，这样即使板子既没有 RTC
 * 也没有控制台也能链接通过；BSP 可以用强符号覆盖它们。
 */

#ifndef WSN_SERVICES_H_
#define WSN_SERVICES_H_

#include "wsn_type.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 向系统控制台写入原始字节（可以是二进制数据，不会追加换行）。
 *  必须保证可以在任务中安全调用。 */
extern WSN_VOID wsn_console_write(const char *data, WSN_U32 len);

/** 冲刷尚未输出的控制台内容。 */
extern WSN_VOID wsn_console_flush(WSN_VOID);

/** 自 Unix 纪元（UTC）起的墙上时钟毫秒数，供 JavaScript 的 Date 对象使用。
 *  目标板没有 RTC 时返回 0。 */
extern double wsn_get_unix_msec(WSN_VOID);

/** 本地时区相对 UTC 的偏移，单位为分钟，向东为正、向西为负。
 *  未知时返回 0。 */
extern WSN_S32 wsn_get_tz_offset_min(WSN_VOID);

/** 终止应用程序。在模拟器上就是结束进程；在裸机上 BSP 应复位或
 *  让板子停机。本函数不会返回。 */
extern WSN_VOID wsn_system_exit(WSN_S32 code);

#ifdef __cplusplus
}
#endif

#endif /* WSN_SERVICES_H_ */
