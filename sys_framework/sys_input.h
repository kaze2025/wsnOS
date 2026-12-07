/**
 * @file sys_input.h
 * 触摸归属：一次按下归谁处理（框架内部接口）。
 *
 * 优先级，从高到低：
 *
 *   1. **当前显示的应用 / 页面** —— 它的触摸回调或控件声明说要，就归它；
 *   2. **系统框架** —— 翻页、拉 / 收边缘页面、长按、轻点。
 *
 * 应用用返回值告诉框架"还要不要继续"：
 *
 *   非零（true）  = 交还给框架，继续走系统手势；
 *   0（false）    = 应用已经消费掉，框架什么都不要再做。
 *
 * 判定只有一条来源：`sys_ui_on_touch()`（C 控件）与 `lv.on(h, "press"|
 * "move"|"release", fn)`（脚本控件）的返回值，经 sys_input_verdict() 上报。
 * 谁都没表态时，再看手指下面的**滚动容器**：能朝这个方向滚就归它
 * （`sys_input_set_scroll_cb()` 装进来的那一个回调，框架只装一次）。
 *
 * 滚动容器的答案**一根手指只算一次**（手指动够 8 px 之后），之后整根手势
 * 都不变：否则列表滚到头的那一帧就会把手势中途交给框架，用户下拉通知
 * 列表、刚到顶，页面就被拽下去收掉了。
 *
 * 这套状态机把原来散在 sys_ui.c 里的 g_pressed / g_press_pt / g_press_ms
 * / g_press_claim / g_press_edge / g_press_view 等旗标收在一处；手势代码
 * 只问它"这次拖动归谁"，不再各自维护标志位。
 *
 * 只有框架任务会调用本模块；LVGL 移植层是单任务的，所以没有锁。
 */

#ifndef SYS_INPUT_H_
#define SYS_INPUT_H_

#include <stdint.h>

#include "wsn_config.h"
#include "sys_interface.h"  /* SYS_TOUCH_* / SYS_UI_DRAG_* */

#if (CONFIG_LVGL > 0)

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    SYS_INPUT_NONE = 0,     /**< 手指没按下                        */
    SYS_INPUT_APP,          /**< 这次触摸归应用 / 页面             */
    SYS_INPUT_SYSTEM        /**< 这次触摸归框架手势                 */
} sys_input_owner_t;

/** 手指落下。@p tag 是框架自己的上下文标记（视图、页面号……），原样取回。
 *  会记下按下点所在的控件与最近的滚动容器（触摸冒泡的起点）。 */
void     sys_input_begin(int32_t x, int32_t y, int tag);

/** 手指移动（框架每个轮询周期调用一次）。 */
void     sys_input_move(int32_t x, int32_t y);

/** 手指抬起（或丢失）。 */
void     sys_input_end(void);

/** 应用回调给出的判定 —— 直接就是应用回的那个布尔值，由 sys_ui.c 的
 *  touch_report() 原样上报（0 = false，非 0 = true）：
 *
 *      sys_input_verdict(0)  ← 脚本返回 false / C 回调返回 0：应用已消费，
 *                              框架停手，整根手势都归它
 *      sys_input_verdict(1)  ← 脚本返回 true  / C 回调返回非 0：应用放行，
 *                              框架按常规处理
 *
 *  调用方见 sys_ui.c 的 touch_report()：它只在这一步把 JS_TOUCH_* 翻成这里
 *  的 0/1，别的地方不再直接碰 verdict。 */
void     sys_input_verdict(int consumed);

/* 手指按在一个可滚动容器里时，这次拖动算谁的（由框架安装一次）。
 *
 * 这是"滚动器 vs 框架手势"的唯一判定点：列表只要还能朝这个方向滚，拖动
 * 就归列表（框架不翻页、不拉页面）；滚到头就归框架（那一下于是成为收
 * 页面的手势）。分页器例外 —— 它归框架，翻页 / 拉边缘页面另有自己的判据。
 *
 * 注意这里问的是"按下点下面那个容器"：框架记录的容器必须**真的能滚**
 * （内容超出它自己的大小），行 / 卡片这种内容刚好放下的壳子不算 ——
 * 否则它们会顶掉真正的列表，框架就会在列表滚动的同时把整页也拽走。
 *
 * @param scroll_obj LVGL 此刻记下的滚动对象，可能还是 NULL（刚起手）。
 * @return 非零 = 归滚动容器。
 */
struct _lv_obj_t;
typedef int (*sys_input_scroll_cb_t)(struct _lv_obj_t *scroll_obj,
                                     int32_t dx, int32_t dy);
void     sys_input_set_scroll_cb(sys_input_scroll_cb_t cb);

/** 这次手势已经是框架的边缘页手势（drag_poll 拉出页面时置位）。 */
void     sys_input_mark_edge(void);

/** 按下时边缘页面就在屏幕上：这根手指归那个页面（它可以被推回去，但
 *  绝不能同时变成翻页）。 */
void     sys_input_mark_panel(void);

/** @return 这次手势是否起手于一个可见的边缘页面。 */
int      sys_input_from_panel(void);

/** @return 这次手势是否由框架的边缘页拖动开始。 */
int      sys_input_from_edge(void);

/* ---- 查询 ------------------------------------------------------------- */

int      sys_input_pressed(void);           /**< 手指是否还按着         */
int      sys_input_tag(void);               /**< sys_input_begin 的 tag */
int32_t  sys_input_x0(void);                /**< 按下点                 */
int32_t  sys_input_y0(void);
int32_t  sys_input_x(void);                 /**< 当前点                 */
int32_t  sys_input_y(void);
int32_t  sys_input_dx(void);                /**< 当前点 - 按下点        */
int32_t  sys_input_dy(void);
uint32_t sys_input_t0(void);                /**< 按下的时刻（ms）       */
uint32_t sys_input_held_ms(void);           /**< 已经按住多久            */


/** @return 按下点所在的控件（触摸冒泡的起点），没按着时为 NULL。 */
struct _lv_obj_t *sys_input_pressed_obj(void);

/** @return 应用是否已经消费了这次触摸。 */
int      sys_input_consumed(void);

/** @return 这次触摸的归属（按下之前是 SYS_INPUT_NONE）。 */
sys_input_owner_t sys_input_owner(void);

/** 拖动方向 @p dx / @p dy（只用来分横竖）是否归应用。 */
int      sys_input_takes(int32_t dx, int32_t dy);

#ifdef __cplusplus
}
#endif

#endif /* CONFIG_LVGL && CONFIG_JS */

#endif /* SYS_INPUT_H_ */
