/**
 * @file sys_input.c
 * 触摸归属状态机（见 sys_input.h）。
 *
 * 一次按下从 PRESSED 到 RELEASED 是一个手势。本文件记下这个手势的全部
 * 事实：起点、当前点、按下时刻、按下点所在的可滚容器，以及应用回调给出
 * 的判定。手势代码（分页器、边缘页面、长按）只问这里"归谁"。
 *
 * 判定只有一条来源：应用的回调（C 的 sys_ui_on_touch / 脚本的 lv.on）
 * 返回什么就是什么 —— false 消费、true 交还。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_input.h"

#include "sys_fonts.h"          /* lvgl.h */

#include "sys_os_hal.h"

#include <stdlib.h>

/* 动态判定还没人给过答案。 */
#define VERDICT_UNSET   (-1)

/* 手指动这么多像素之后才给"这次手势归谁"下结论（和框架开始处理滑动的
 * SHEET_DRAG_MIN 一致）。比这更小的移动框架根本不会当成滑动，所以不急着
 * 定；定下之后，同一根手指在同一个方向上就一直不变。 */
#define OWNER_DECIDE_PX 8

/* 定论针对的是哪个轴（见 OWNER_DECIDE_PX）。 */
#define OWNER_AXIS_NONE (-1)
#define OWNER_AXIS_X    0
#define OWNER_AXIS_Y    1

typedef struct
{
    int      pressed;
    int      tag;
    int32_t  x0, y0;
    int32_t  x, y;
    uint32_t t0;
    int      verdict;       /* VERDICT_UNSET / 0 = false / 1 = true   */
    int      owns;          /* VERDICT_UNSET / 0 = 框架 / 1 = 滚动容器 */
    int      owns_axis;     /* 上面这个答案是对哪个轴的               */
    int      edge;          /* 这次手势是框架的边缘页拖动             */
    int      panel;         /* 起手时边缘页面就在屏幕上               */
    lv_obj_t *scroll;       /* 按下点下面最近的滚动容器（可能为 NULL） */
    lv_obj_t *obj;          /* 按下点所在的控件（触摸冒泡的起点） */
} sys_input_state_t;

static sys_input_state_t g_in;

/* 框架安装的"滚动容器归属"判定（见 sys_input.h）。 */
static sys_input_scroll_cb_t g_scroll_cb;

/* 这个容器**真的**能滚吗：内容超出了它自己的大小。
 *
 * 只看 LV_OBJ_FLAG_SCROLLABLE 不够 —— LVGL 给每个 lv_obj 都带这个标记，
 * 于是通知页的一行、设置页的一张卡片这类"内容刚好放下"的容器也会被当成
 * 滚动容器。它们一个像素也滚不动，问它"朝这个方向还有没有内容"永远得到
 * 0，框架就以为这次拖动归自己：列表滚动的同时整页也在跟着走，松手还把
 * 面板收掉了。所以要问的是几何，不是标记。 */
static int scroll_has_range(lv_obj_t *obj)
{
    lv_dir_t dir = lv_obj_get_scroll_dir(obj);

    if ((dir & LV_DIR_VER) != 0 &&
        (lv_obj_get_scroll_top(obj) > 0 || lv_obj_get_scroll_bottom(obj) > 0))
    {
        return 1;
    }
    if ((dir & LV_DIR_HOR) != 0 &&
        (lv_obj_get_scroll_left(obj) > 0 || lv_obj_get_scroll_right(obj) > 0))
    {
        return 1;
    }
    return 0;
}

/* 按下点下面最近的**能滚**的容器。
 *
 * 必须在事件的现场（PRESSED）问 —— `lv_indev_active()` 只在处理输入时
 * 有效，定时器回调里是 NULL。这也正是不能拿 lv_indev_get_scroll_obj()
 * 当唯一依据的原因：它要等移动超过阈值才有了答案，而框架的轮询比它早
 * 一帧。 */
static lv_obj_t *scan_scrollable(void)
{
    lv_obj_t *obj = lv_indev_get_active_obj();
    lv_obj_t *scr;

    if (obj == NULL)
    {
        return NULL;
    }
    scr = lv_obj_get_screen(obj);
    if (scr != lv_screen_active())
    {
        return NULL;
    }

    for (; obj != NULL; obj = lv_obj_get_parent(obj))
    {
        if (lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLLABLE) && scroll_has_range(obj))
        {
            return obj;
        }
        if (obj == scr)
        {
            break;
        }
    }
    return NULL;
}

/*----------------------------------------------------------------------------
 * 手势生命周期
 *--------------------------------------------------------------------------*/
void sys_input_begin(int32_t x, int32_t y, int tag)
{
    g_in.pressed = 1;
    g_in.tag     = tag;
    g_in.x0      = x;
    g_in.y0      = y;
    g_in.x       = x;
    g_in.y       = y;
    g_in.t0      = SYS_HAL->now_ms();
    g_in.verdict   = VERDICT_UNSET;
    g_in.owns      = VERDICT_UNSET;
    g_in.owns_axis = OWNER_AXIS_NONE;
    g_in.edge      = 0;
    g_in.panel   = 0;
    g_in.scroll  = scan_scrollable();
    g_in.obj     = lv_indev_get_active_obj();
}

void sys_input_move(int32_t x, int32_t y)
{
    g_in.x = x;
    g_in.y = y;
}

void sys_input_end(void)
{
    g_in.pressed = 0;
}

void sys_input_verdict(int passed)
{
    /* 原样存下应用的回话：0 = false（它消费了），1 = true（交还框架）。 */
    g_in.verdict = (passed != 0) ? 1 : 0;
}

void sys_input_set_scroll_cb(sys_input_scroll_cb_t cb)
{
    g_scroll_cb = cb;
}

void sys_input_mark_edge(void)
{
    g_in.edge = 1;
}

int sys_input_from_edge(void)
{
    return g_in.edge;
}

void sys_input_mark_panel(void)
{
    g_in.panel = 1;
}

int sys_input_from_panel(void)
{
    return g_in.panel;
}

/*----------------------------------------------------------------------------
 * 查询
 *--------------------------------------------------------------------------*/
int sys_input_pressed(void)          { return g_in.pressed; }
int sys_input_tag(void)              { return g_in.tag; }
int32_t sys_input_x0(void)           { return g_in.x0; }
int32_t sys_input_y0(void)           { return g_in.y0; }
int32_t sys_input_x(void)            { return g_in.x; }
int32_t sys_input_y(void)            { return g_in.y; }
int32_t sys_input_dx(void)           { return g_in.x - g_in.x0; }
int32_t sys_input_dy(void)           { return g_in.y - g_in.y0; }
uint32_t sys_input_t0(void)          { return g_in.t0; }

lv_obj_t *sys_input_pressed_obj(void)
{
    return g_in.pressed ? g_in.obj : NULL;
}

uint32_t sys_input_held_ms(void)
{
    return (uint32_t)(SYS_HAL->now_ms() - g_in.t0);
}

int sys_input_consumed(void)
{
    if (g_in.verdict == 0)
    {
        return 1;               /* 应用回了 false：它消费了          */
    }
    if (g_in.verdict > 0)
    {
        return 0;               /* 应用回了 true ：交还框架          */
    }
    return 0;                   /* 没有判定：框架可以处理            */
}

sys_input_owner_t sys_input_owner(void)
{
    if (!g_in.pressed)
    {
        return SYS_INPUT_NONE;
    }
    return sys_input_consumed() ? SYS_INPUT_APP : SYS_INPUT_SYSTEM;
}

/* 这一帧的几何答案：能朝这个方向滚的容器拿走它。
 *
 * 按下点下面那个容器是按下时记下的；LVGL 已经开始滚的东西（如果有）更准，
 * 用它。只在 sys_input_takes() 里"定论"那一次调用。 */
static int scroll_owns_now(int32_t dx, int32_t dy)
{
    if (g_scroll_cb == NULL)
    {
        return 0;
    }

    {
        lv_obj_t *so = g_in.scroll;

        if (lv_indev_active() != NULL)
        {
            lv_obj_t *cur = lv_indev_get_scroll_obj(lv_indev_active());

            if (cur != NULL)
            {
                so = cur;
            }
        }
        return (so != NULL) ? g_scroll_cb(so, dx, dy) : 0;
    }
}

int sys_input_takes(int32_t dx, int32_t dy)
{
    if (!g_in.pressed)
    {
        return 0;
    }
    if (g_in.verdict == 0)
    {
        return 1;               /* 应用回了 false：整根手势都归它     */
    }
    if (g_in.verdict > 0)
    {
        return 0;               /* 应用回了 true ：框架按常规处理     */
    }

    /* 谁都没表态：下面的滚动容器拿走拖动。
     *
     * 答案在手指动够之后算**一次**，同一根手指在同一个主导方向上不再变。
     * 以前是每帧按几何重算，于是列表滚到头的那一帧（哪怕只是弹性越界的
     * top = -1）就把同一根手指中途交给了框架：用户在下拉通知列表，列表
     * 刚到顶，页面就被拽下去收掉了。手势的归属不能在一根手指中间换主人。
     *
     * 换了主导方向（先在列表上横划、再竖着划）就重新判一次：那个方向是
     * 另一件事，容器未必吃它。 */
    {
        int axis = (abs(dx) > abs(dy)) ? OWNER_AXIS_X : OWNER_AXIS_Y;

        if (g_in.owns < 0 || g_in.owns_axis != axis)
        {
            if (abs(dx) < OWNER_DECIDE_PX && abs(dy) < OWNER_DECIDE_PX)
            {
                return 0;       /* 还没动够：框架也用同样的阈值          */
            }
            g_in.owns      = scroll_owns_now(dx, dy);
            g_in.owns_axis = axis;
        }
    }
    return g_in.owns;
}

#endif /* CONFIG_LVGL && CONFIG_JS */
