/**
 * @file sys_edge.h
 * 三个边缘页面槽位的几何与滑动（框架内部接口，见 sys_edge.c）。
 *
 * 这里只管"那块面板在哪儿、怎么动"：位置、动画、跟手、停靠。**谁**该打开 /
 * 关闭、打开时视图怎么切、关掉后主界面怎么恢复 —— 那些是框架的策略，留在
 * sys_ui.c。
 */

#ifndef SYS_EDGE_H_
#define SYS_EDGE_H_

#include "wsn_config.h"
#include "sys_interface.h"      /* SYS_PAGE_EDGE_* / SYS_PAGE_COUNT */

#if (CONFIG_LVGL > 0)

struct _lv_obj_t;

#ifdef __cplusplus
extern "C" {
#endif

/** 把一个建好的容器登记为某条边缘的页面，并把它停在边缘外。
 *  容器由框架创建（它需要屏幕和样式工具）。 */
void    edge_attach(int id, struct _lv_obj_t *page);

/** 该槽位有页面容器吗。 */
int     edge_exists(int id);

/** 把页面提到最前（它开始出现在主界面之上时）。 */
void    edge_raise(int id);

/** 停靠位置（完全收起时页面所在的坐标）。 */
int32_t edge_parked(int id);

/** 页面此刻的位置。动画进行中也是真值。 */
int32_t edge_cur(int id);

/** 动画的目标值（静止时等于 edge_cur）。 */
int32_t edge_target(int id);

/** 这次手势开始时页面的位置（edge_follow / edge_release 的基准）。 */
int32_t edge_base(int id);

/** 页面至少有一部分在面板上时非零。 */
int     edge_on_screen(int id);

/** 手指按下：所有页面的基准 = 当前位置（覆盖还在跑的动画）。 */
void    edge_take_all(void);

/** 只取一个页面（拖动开始前调用）。 */
void    edge_take(int id);

/** 立即放到 @p pos（不做动画）。 */
void    edge_place(int id, int32_t pos);

/** 滑到 @p to；@p ms 为 0 时直接放过去。 */
void    edge_slide(int id, int32_t to, uint32_t ms);

/** 让页面跟着手指走：位置 = 基准 + @p delta，夹在两端之间。 */
void    edge_follow(int id, int32_t delta);

/** 三块页面全部滑回停靠位（不做动画）。 */
void    edge_park_all(void);

#ifdef __cplusplus
}
#endif

#endif /* CONFIG_LVGL && CONFIG_JS */

#endif /* SYS_EDGE_H_ */
