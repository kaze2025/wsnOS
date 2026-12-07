/**
 * @file sys_framework.h
 * 系统框架内部使用 —— 公共接口是 sys_interface.h。
 *
 * 框架的启动（sys_framework_config_t、sys_framework_run()）在那里声明，
 * 与产品可能调用的一切放在一起。留在这里的，是框架自己的 .c 文件共享的
 * 状态。
 *
 * 框架是系统里固定的那部分，不是一个产品。产品提供一个配置结构 ——
 * 窗口标题、面板尺寸、小程序、主界面和记住的主界面文件放在哪里 —— 框架
 * 则按在那里找到的东西工作。app/watch/watch.c 是主界面产品：它填充这个
 * 结构并调用 sys_framework_run()。
 *
 * 框架从硬件需要的一切都是 BDD 设备：
 *
 *   /vbus/lcd      面板（LVGL 经由 third_party/os_port/lvgl/）
 *   /vbus/touch    指针 + 键盘
 *   /vbus/speaker  音频
 *   /vbus/video    视频解码器
 *
 * 小程序是设备文件系统上的 JerryScript 脚本；它们对话的 JerryScript
 * 宿主对象是 `sys`（见 sys_bindings.h）。`sys` 返回什么由产品决定：
 * 框架提供交互（页面、toast、应用启动、返回），产品注册它拥有的值
 * （见 sys_bindings_add_number()）。
 */

#ifndef SYS_FRAMEWORK_H_
#define SYS_FRAMEWORK_H_

#include "sys_interface.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 来自产品的面板形状：1 圆形，0 方形。圆形面板会把每个全屏表面裁剪成
 *  圆盘（四角不绘制）；方形面板边到边填满矩形。 */
int sys_panel_round( void );

#ifdef __cplusplus
}
#endif

#endif /* SYS_FRAMEWORK_H_ */
