/**
 * @file sys_edge.c
 * 边缘页面槽位的几何与滑动（见 sys_edge.h）。
 *
 * 三块页面（左 / 下 / 上）是挂在主界面屏幕上的整面板对象，平时停在面板
 * 外侧的停靠位，被拉进来时沿自己的轴移动。所以"位置"只有三种问法：
 *
 *   edge_parked()  完全收起时在哪儿
 *   edge_cur()     此刻在哪儿（动画进行中也说真话）
 *   edge_target()  正在滑向哪儿（静止时等于 edge_cur）
 *
 * 拖动用 edge_base() 做基准：按下时记一次，之后的位置都是"基准 + 手指
 * 位移"，这样即使动画没跑完、或上一次手势没收尾，跟手也不会跳。
 *
 * 视图状态（`g_view` / `g_edge_view`）和开合策略不在这里 —— 那些是框架的
 * 事，见 sys_ui.c 的 edge_open() / edge_close()。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_edge.h"

#include "sys_fonts.h"          /* lvgl.h */
#include "sys_ui_internal.h"    /* SCREEN_W / SCREEN_H */

static lv_obj_t *g_obj[SYS_PAGE_COUNT];     /* 容器（由框架创建） */
static int32_t   g_pos[SYS_PAGE_COUNT];     /* 动画目标 / 逻辑位置     */
static int32_t   g_base[SYS_PAGE_COUNT];    /* 本次手势的起点          */

static int valid(int id)
{
    return (id >= 0 && id < SYS_PAGE_COUNT);
}

/*----------------------------------------------------------------------------
 * 位置
 *--------------------------------------------------------------------------*/
int32_t edge_parked(int id)
{
    switch (id)
    {
        case SYS_PAGE_EDGE_LEFT:    return -SCREEN_W;
        case SYS_PAGE_EDGE_TOP:     return -SCREEN_H;
        default:                    return SCREEN_H;    /* bottom */
    }
}

int32_t edge_cur(int id)
{
    lv_obj_t *page = valid(id) ? g_obj[id] : NULL;

    if (page == NULL)
    {
        return edge_parked(id);
    }
    return (id == SYS_PAGE_EDGE_LEFT) ? lv_obj_get_x(page) : lv_obj_get_y(page);
}

int32_t edge_target(int id)
{
    return valid(id) ? g_pos[id] : 0;
}

int32_t edge_base(int id)
{
    return valid(id) ? g_base[id] : 0;
}

static int32_t edge_min(int id)
{
    return (id == SYS_PAGE_EDGE_BOTTOM) ? 0 : edge_parked(id);
}

static int32_t edge_max(int id)
{
    return (id == SYS_PAGE_EDGE_BOTTOM) ? SCREEN_H : 0;
}

int edge_exists(int id)
{
    return valid(id) && g_obj[id] != NULL;
}

int edge_on_screen(int id)
{
    return valid(id) && edge_cur(id) != edge_parked(id);
}

void edge_raise(int id)
{
    if (edge_exists(id))
    {
        lv_obj_move_foreground(g_obj[id]);
    }
}

/*----------------------------------------------------------------------------
 * 动起来
 *--------------------------------------------------------------------------*/
void edge_place(int id, int32_t pos)
{
    lv_obj_t *page = valid(id) ? g_obj[id] : NULL;

    if (page == NULL)
    {
        return;
    }
    g_pos[id] = pos;
    if (id == SYS_PAGE_EDGE_LEFT)
    {
        lv_obj_set_x(page, pos);
    }
    else
    {
        lv_obj_set_y(page, pos);
    }
}

static void anim_y(void *var, int32_t value)
{
    lv_obj_set_y((lv_obj_t *)var, value);
}

static void anim_x(void *var, int32_t value)
{
    lv_obj_set_x((lv_obj_t *)var, value);
}

void edge_slide(int id, int32_t to, uint32_t ms)
{
    lv_obj_t    *page;
    lv_anim_exec_xcb_t exec;
    lv_anim_t    a;
    int32_t      from;

    if (!valid(id) || (page = g_obj[id]) == NULL)
    {
        return;
    }
    exec = (id == SYS_PAGE_EDGE_LEFT) ? anim_x : anim_y;
    from = g_pos[id];

    g_pos[id] = to;
    lv_anim_delete(page, exec);
    if (ms == 0)
    {
        edge_place(id, to);
        return;
    }
    lv_anim_init(&a);
    lv_anim_set_var(&a, page);
    lv_anim_set_exec_cb(&a, exec);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

/*----------------------------------------------------------------------------
 * 手势
 *--------------------------------------------------------------------------*/
void edge_attach(int id, lv_obj_t *page)
{
    if (!valid(id))
    {
        return;
    }
    g_obj[id]  = page;
    g_pos[id]  = edge_cur(id);
    g_base[id] = g_pos[id];
}

void edge_take(int id)
{
    if (valid(id))
    {
        g_base[id] = g_pos[id] = edge_cur(id);
    }
}

void edge_take_all(void)
{
    int id;

    for (id = 0; id < SYS_PAGE_COUNT; id++)
    {
        g_base[id] = g_pos[id] = edge_cur(id);
    }
}

void edge_follow(int id, int32_t delta)
{
    int32_t pos;

    if (!edge_exists(id))
    {
        return;
    }
    pos = g_base[id] + delta;

    if (pos < edge_min(id))
    {
        pos = edge_min(id);
    }
    if (pos > edge_max(id))
    {
        pos = edge_max(id);
    }
    g_pos[id] = pos;
    lv_anim_delete(g_obj[id],
                   (id == SYS_PAGE_EDGE_LEFT) ? anim_x : anim_y);
    edge_place(id, pos);
}

void edge_park_all(void)
{
    int id;

    for (id = 0; id < SYS_PAGE_COUNT; id++)
    {
        edge_slide(id, edge_parked(id), 0);
    }
}

#endif /* CONFIG_LVGL && CONFIG_JS */
