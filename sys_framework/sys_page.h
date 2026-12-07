/**
 * @file sys_page.h
 * 系统框架的三个边缘页面。
 *
 * 框架负责手势和几何布局：停在左边缘之外的页面通过向右拖动拉入，
 * 停在上边缘之外的页面通过下拉拉入，停在下边缘之外的页面通过上拉拉入。
 * 这些页面显示什么由产品决定 —— 框架不认识它们内部的任何一个控件。
 *
 * 槽位类型、sys_page_t 和 sys_page_register() 是公开的，定义在
 * sys_interface.h 里；产品在 sys_framework_run() 之前为某个槽位注册页面：
 *
 *   - SYS_PAGE_C    纯 C：build() 填充框架交给它的容器
 *                   （LVGL 控件、任意回调）。它在启动时构建一次。
 *   - SYS_PAGE_APP  一个已安装的小程序（与启动器会启动的入口相同）：
 *                   用户把页面拉出时，框架在页面容器里运行它，页面收回时
 *                   结束它。该程序必须是帧驱动的
 *                   （`// @resident 1`）—— 任何东西都不能阻塞框架。
 *
 * 没有注册任何东西的槽位保持为空白黑色页面。
 *
 * 可选回调让页面参与框架，而框架并不知道它们具体做什么：
 *
 *   on_show/on_hide   页面进入视野 / 离开视野
 *   tick              框架空闲时每秒一次
 *   refresh           页面背后的数据可能变了
 *
 * 这里的一切都必须从运行 lv_timer_handler() 的任务中调用。
 */

#ifndef SYS_PAGE_H_
#define SYS_PAGE_H_

#include "sys_interface.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 供框架使用 ---------------------------------------------------------
 *
 * 下面的一切只由 sys_ui.c 调用：它绑定容器、构建 C 页面并转发事件。
 * 产品从不调用这些。 */

/** 拒绝后续注册（sys_ui_init()）。 */
void sys_page_seal(void);

/** 绑定框架为 @p id 创建的容器。 */
void sys_page_bind_root(sys_page_id_t id, struct _lv_obj_t *root);

/** 把所有已注册的 C 页面构建进各自的容器。 */
void sys_page_build_all(void);

/** 页面进入视野 / 离开视野。 */
void sys_page_show(sys_page_id_t id);
void sys_page_hide(sys_page_id_t id);

/** 转发框架的空闲 tick。 */
void sys_page_tick(sys_page_id_t id);

/** @p id 背后的数据可能已经改变。 */
void sys_page_refresh(sys_page_id_t id);

/** @p id 上注册的页面，没有时为 NULL（框架用它取页面的 encoder 回调）。 */
const sys_page_t *sys_page_get(sys_page_id_t id);

#ifdef __cplusplus
}
#endif

#endif /* SYS_PAGE_H_ */
