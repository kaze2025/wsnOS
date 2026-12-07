/**
 * @file watch_pages.h
 * 手表的三个边缘页面，即框架所看到的样子（sys_page.h）。
 *
 * 框架只知道槽位——左 / 下 / 上边缘——以及如何将它们滑入。哪个槽位放什么
 * 由产品决定：在 watch.c 中为每个槽位注册一个 sys_page_t：
 *
 *   left edge    mini_apps.c        应用        （应用网格）
 *   bottom edge  messages.c         通知        （通知）
 *   top edge     control_center.c   控制中心    （开关、亮度、手电筒）
 *
 * 未注册的槽位就是一张纯黑页面：想从产品中去掉某个页面，只需在 watch.c
 * 中删除对应的注册即可。
 */

#ifndef WATCH_PAGES_H_
#define WATCH_PAGES_H_

#include "sys_interface.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 从左边缘拖入。 */
extern const sys_page_t watch_mini_apps_page;

/** 从下边缘拖入。 */
extern const sys_page_t watch_messages_page;

/** 从上边缘拖入。 */
extern const sys_page_t watch_control_center_page;

#ifdef __cplusplus
}
#endif

#endif /* WATCH_PAGES_H_ */
