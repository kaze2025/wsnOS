/****************************************************************************************************
 *  wsnOS - 平台探测
 *
 *  File: wsn_platform.h
 *
 *  “哪个操作系统承载 GCC 模拟构建”的唯一判定来源。
 *  请使用这些宏而不是直接写 `_WIN32` / `__linux__`，这样意图更明确，
 *  将来要扩展平台集合（例如 macOS）也只需改这一处。
 *
 *  层级关系如下：
 *
 *    GCC_EMULATE = 1   （在 wsn_config.h 中定义，或通过 -DGCC_EMULATE=1）
 *        |
 *        +-- WSN_PLATFORM_WINDOWS  : Win32/Win64 上的 MinGW-w64 / MSVC
 *        +-- WSN_PLATFORM_LINUX    : Linux 上的 glibc
 *        (其它)                    : 不支持的模拟宿主 - 编译报错
 *
 *    GCC_EMULATE = 0
 *        裸机嵌入式构建（STM32 等）- 两个标志都为 0
 ****************************************************************************************************/

#ifndef WSN_PLATFORM_H_
#define WSN_PLATFORM_H_

/* 这是整个构建里**唯一**判定"跑在哪个主机上"的地方。内核和其它层不要自己
 * 测试 _WIN32 / __linux__ —— 读这里的标志，porting 一个新主机只需要改这里。
 *
 *   WSN_PLATFORM_WINDOWS / WSN_PLATFORM_LINUX   主机平台（裸机两个都是 0）
 *   WSN_PORT_EMULATE_FIBER                      任务切换用 Win32 fiber 模拟
 *                                               （否则是 ucontext / 真 MCU）
 */
#if defined(_WIN32) || defined(_WIN64)
#  define WSN_PLATFORM_WINDOWS  1
#  define WSN_PLATFORM_LINUX    0
#elif defined(__linux__) || defined(__unix__) || defined(__APPLE__)
#  define WSN_PLATFORM_WINDOWS  0
#  define WSN_PLATFORM_LINUX    1
#else
#  define WSN_PLATFORM_WINDOWS  0
#  define WSN_PLATFORM_LINUX    0     /* 裸机：由 port/bsp_<board> 提供所有实现 */
#endif

/* 模拟运行时的任务切换方式。裸机上没有这一层（WSN_PLATFORM_* 都是 0）。 */
#if WSN_PLATFORM_WINDOWS
#  define WSN_PORT_EMULATE_FIBER 1
#else
#  define WSN_PORT_EMULATE_FIBER 0
#endif

/* 防御性检查：两个标志不可能同时为 1。 */
#if WSN_PLATFORM_WINDOWS && WSN_PLATFORM_LINUX
#  error "wsnOS: both WSN_PLATFORM_WINDOWS and WSN_PLATFORM_LINUX got defined"
#endif

/* 顺便把 config 带进来：只用 wsn_platform.h 的文件（port/fs、bsp 等）也
 * 能拿到 GCC_EMULATE 等配置。放在标志定义之后，避免两边互相包含时
 * 读到还没定义好的 WSN_PLATFORM_*。 */
#include "wsn_config.h"

#endif /* WSN_PLATFORM_H_ */
