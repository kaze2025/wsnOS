/**
 * @file sys_overlay.h
 * 框架的浮层：Toast 与「结束 / 隐藏后台」对话框（框架内部接口）。
 *
 * 两者都画在 `lv_layer_top()` 上，能盖住分页器、边缘页面和全屏应用，所以
 * 归在一处。它们只用到框架的公共控件工具（sys_ui_panel / sys_ui_text /
 * sys_ui_button）和调色板，不知道下面是哪一页。
 */

#ifndef SYS_OVERLAY_H_
#define SYS_OVERLAY_H_

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#ifdef __cplusplus
extern "C" {
#endif

/** 在顶部中间弹一条短提示，2.5 秒后自己消失。重复调用会替换上一条。 */
void sys_overlay_toast(const char *text);

/** 立刻收回 Toast（换页、进应用时用）。 */
void sys_overlay_toast_clear(void);

/** 弹「结束应用 / 隐藏后台」对话框。@p title 是应用名。
 *  @p on_exit / @p on_background 在对应按钮被点时调用（可以为 NULL）。
 *  点空白处取消，两个回调都不调用。 */
void sys_overlay_ask(const char *title, void (*on_exit)(void),
                     void (*on_background)(void));

/** 收掉对话框（不触发任何回调）。 */
void sys_overlay_ask_close(void);

#ifdef __cplusplus
}
#endif

#endif /* CONFIG_LVGL && CONFIG_JS */

#endif /* SYS_OVERLAY_H_ */
