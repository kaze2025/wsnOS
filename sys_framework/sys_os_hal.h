/**
 * @file sys_os_hal.h
 * 系统框架所依赖的 wsnOS 原语。
 *
 * 框架（本目录）是纯 C 加 LVGL 和 JerryScript；它从操作系统那里拿到的
 * 只有下面这张表里的少量调用 —— 时钟、睡眠、控制台、RTC、拥有 UI 的
 * 任务。一切都走这一张表，所以把框架移植到别的产品只需提供这几个
 * 原语，而不必逐个审查每个 .c 文件。
 *
 * 这张表不是按平台划分的：每个成员只是转发到一个已经与平台无关的
 * wsnOS 接口（wsn_get_msec、wsn_sleep、wsn_console_write、
 * wsn_task_create……）。板级差异在框架看到它们之前早就在内核和移植层
 * 里被吸收了，这也是为什么只有一个实现文件 sys_os_hal.c，而没有
 * "pc" / "mcu" 两个版本。
 *
 * 这张表只覆盖 wsnOS。LVGL（lv_*）、LVGL 移植层（lv_port_*）和
 * JerryScript（jerry_*）都是第三方接口，有各自的标准头文件，直接
 * 调用；设备文件系统（fs_*）同样是一个标准接口。这些都不在这里封装。
 */

#ifndef SYS_OS_HAL_H_
#define SYS_OS_HAL_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 这些原语集中在一处。@see sys_os_hal.c 了解每个成员背后的 wsnOS
 *  调用。 */
typedef struct sys_os_hal_s
{
    /** 自系统启动以来的毫秒数（wsn_get_msec()）。会随内核的 tick 计数器
     *  回绕；比较差值，而不是比较数值本身。 */
    uint32_t (*now_ms)(void);

    /** 休眠 @p ms 毫秒（wsn_sleep()）。传 0 表示让出 CPU 一个调度轮次而
     *  不等待 —— UI 循环在当前帧还有活要干时就是这么做的。 */
    void     (*sleep_ms)(uint32_t ms);

    /** 控制台上的一行 printf 风格输出（wsn_console_write()）。返回写入的
     *  字节数；超过内部缓冲区的输出会被截断。 */
    int      (*log)(const char *fmt, ...);

    /** 把 log() 写入的内容全部从缓冲区刷出
     *  （wsn_console_flush()）。在致命退出前使用。 */
    void     (*console_flush)(void);

    /** 以 Unix 毫秒表示的墙上时间（wsn_get_unix_msec()）；板子没有 RTC
     *  时为 0.0。 */
    double   (*unix_ms)(void);

    /** 以东经为正、以分钟为单位的本地时区偏移
     *  （wsn_get_tz_offset_min()）。 */
    int32_t  (*tz_offset_min)(void);

    /** 停止系统：结束模拟器、停止 MCU（wsn_system_exit()）。不返回。 */
    void     (*system_exit)(int32_t code);

    /** 创建框架运行的任务（wsn_task_create()）。@p entry 不带参数：任务
     *  启动时框架的配置已经就位。@p stack_units 是以 PORT_STACK 为单位
     *  （即 wsn_task_create() 使用的单位）的栈大小，不是字节；0 表示使用
     *  框架的默认值。成功返回 0，无法创建任务返回 -1。
     *  只从产品的启动代码里调用一次。 */
    int      (*task_start)(const char *name, void (*entry)(void),
                           uint32_t prio, uint32_t stack_units);
} sys_os_hal_t;

/** 这张表。指针始终相同；不会返回 NULL。 */
extern const sys_os_hal_t *sys_os_hal_get( void );

/** 该表的简写，使调用点可以写成
 *  `SYS_HAL->log("[sys] ready\r\n")`。 */
#define SYS_HAL sys_os_hal_get()

#ifdef __cplusplus
}
#endif

#endif /* SYS_OS_HAL_H_ */
