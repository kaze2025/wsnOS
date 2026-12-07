/**
 * @file watch_settings.h
 * 手表的「设置」入口：控制中心里一个磁贴，点开是一张设置列表卡，其中
 * 「一级页面」进去可以增删一级页面、调整它们的顺序。
 *
 * 「设置」只是产品的一个入口，和手电筒同类 —— 框架层没有这个概念，它只
 * 提供一级界面的链表与分页器（sys_interface.h 第 7 节）。实现见
 * settings.c。
 */

#ifndef WATCH_SETTINGS_H_
#define WATCH_SETTINGS_H_

#ifdef __cplusplus
extern "C" {
#endif

/* 卡片挂在控制中心页面的根上：页面建好之后由 control_center.c 调用一次。 */
struct _lv_obj_t;

/** 记下控制中心页面根（卡片的父节点）。 */
void watch_settings_attach(struct _lv_obj_t *root);

/** 在控制中心页面上打开设置列表（再次调用会重新回到列表首页）。 */
void watch_settings_open(void);

/** 收起设置卡片（控制中心页面被收起时调用）。 */
void watch_settings_close(void);

#ifdef __cplusplus
}
#endif

#endif /* WATCH_SETTINGS_H_ */
