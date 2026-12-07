/**
 * @file sys_pager.c
 * 一级界面分页器（内部接口见 sys_ui_internal.h）：页面、环形槽位、落点
 * 修正、预加载，以及 JS 一级页面在"页"与"全屏"两个宿主之间的搬移。
 *
 * 这里不含屏幕、视图状态、边缘页面和应用宿主 —— 那些留在 sys_ui.c。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_ui_internal.h"

#include "sys_apps.h"
#include "sys_bindings.h"
#include "sys_deck.h"
#include "sys_framework.h"
#include "sys_home.h"
#include "sys_input.h"
#include "sys_overlay.h"
#include "sys_page.h"
#include "sys_sessions.h"

#include "fs.h"
#if (CONFIG_JS > 0)
#include "js_app.h"
#include "js_background_service.h"
#include "js_engine.h"
#endif
#include "js_bindings_lvgl.h"   /* JS_TOUCH_* 常量：和 JS 运行时无关 */

#include "lv_port.h"

#include "sys_deck_math.h"

/* 后台小程序（JS）的查询：没有 JS 时这些全部退化成"没有"。
 * 这样分页器里"这一页的应用在跑吗 / 挂起它 / 泵它的帧"这些代码保持一份，
 * 不需要在每处调用前写 #if。 */
#if (CONFIG_JS > 0)
#define bg_find(path)        js_bg_find(path)
#define bg_pause_path(path)  js_bg_pause_path(path)
#define bg_exit_path(path)   js_bg_exit_path(path)
#define bg_hide_path(path)   js_bg_hide_path(path)
#define bg_resume_path(path) js_bg_resume_path(path)
#define bg_free_slots()      js_bg_free_slots()
#define bg_show(path)        js_bg_show(path)
#define bg_pump(now)         js_bg_pump(now)
#else
static int  bg_find(const char *path)          { (void)path; return -1; }
static void bg_pause_path(const char *path)    { (void)path; }
static void bg_exit_path(const char *path)     { (void)path; }
static void bg_hide_path(const char *path)     { (void)path; }
static void bg_resume_path(const char *path)   { (void)path; }
static int  bg_free_slots(void)                { return 0; }
static void bg_show(const char *path)          { (void)path; }
static void bg_pump(uint32_t now)              { (void)now; }
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------
 * 分页器自己的位置
 * ------------------------------------------------------------------------- */
/* 分页器不再让 LVGL 处理输入滚动：容器不可滚，页面由这里直接摆放。位置只
 * 由两个变量决定 ——
 *
 *   g_page_x       当前偏移（像素）。停在某一格时等于 slot * SCREEN_W。
 *   g_page_target  落点动画的目标页号（动画在跑时有效）。
 *
 * 环形槽位（g_page_off）仍然决定"第 i 页摆在第几格"，但**页号不再从像素
 * 反推**：拖动时按最近的槽位实时更新 g_page_idx，松手时由 pager_go() 定稿。
 *
 * 早先和 LVGL 的 scroll / 吸附搏斗的那批机制（按住、补送、锁方向、防焦点
 * 滚动）随着输入滚动一起删掉了 —— 位置只有我们在改，没有第二个人。 */
/* 同文件内的前向声明（拖动时要唤醒露出来的那一页）。 */
static void deck_wake_peeking(void);

static int32_t g_page_x;
static int     g_page_target;
static int     g_page_anim;         /* 落点动画在跑 */
static int32_t g_drag_x0;           /* 按下时的偏移 */
static int     g_drag_active;

/* 把分页器挪到偏移 @p x：所有页面跟着反向移动（页面在槽位上的基准位置
 * 由 slot_of_deck 决定）。容器本身不滚，所以这里没有任何 LVGL 状态。 */
static void pager_set_x(int32_t x)
{
    int i;

    g_page_x = x;
    if (g_pager == NULL)
    {
        return;
    }
    for (i = 0; i < g_page_cnt; i++)
    {
        if (g_page[i] != NULL)
        {
            lv_obj_set_x(g_page[i], slot_of_deck(i) * SCREEN_W - x);
        }
    }
}

static void pager_anim_exec(void *var, int32_t v)
{
    (void)var;
    pager_set_x(v);
    deck_wake_peeking();        /* 吸附动画途中露头的页同样要跑起来 */
}

static void pager_anim_done(lv_anim_t *a)
{
    (void)a;
    g_page_anim = 0;
    deck_after_settle(g_page_target);
}

static void pager_anim_stop(void)
{
    lv_anim_delete(&g_page_x, pager_anim_exec);
    g_page_anim = 0;
}

/* 动画到第 @p idx 页；@p ms 为 0 时直接到位并落定。 */
static void pager_slide_to(int idx, uint32_t ms)
{
    int32_t  to = (int32_t)slot_of_deck(idx) * SCREEN_W;
    lv_anim_t a;

    pager_anim_stop();

    if (ms == 0 || g_page_x == to)
    {
        pager_set_x(to);
        deck_after_settle(idx);
        return;
    }

    g_page_target = idx;
    g_page_anim   = 1;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &g_page_x);
    lv_anim_set_exec_cb(&a, pager_anim_exec);
    lv_anim_set_values(&a, g_page_x, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, pager_anim_done);
    lv_anim_start(&a);
}

/* 手指按下（主界面）：从当前位置开始跟手，停掉还在跑的落点动画。 */
void pager_drag_begin(void)
{
    if (g_page_anim)
    {
        /* 上一手的落点动画还没跑完：先把它收在最近的一格上，再从那里跟手。
         * 不收的话 x0 停在两格之间，deck_rotate() 会因为"没停稳"跳过转槽，
         * 用户在这一端就再也翻不出去（手感上"卡一下"）。 */
        int slot = (int)((g_page_x + SCREEN_W / 2) / SCREEN_W);

        if (slot < 0)
        {
            slot = 0;
        }
        if (slot >= g_page_cnt)
        {
            slot = g_page_cnt - 1;
        }
        pager_anim_stop();
        pager_set_x((int32_t)slot * SCREEN_W);
        g_page_idx = deck_of_slot(slot);
    }
    else
    {
        pager_anim_stop();
    }
    g_drag_x0     = g_page_x;
    g_drag_active = 1;
}

/* 跟手：手指水平走了 dx，页面反向移动 dx，夹在两端之间。 */
void pager_drag(int32_t dx)
{
    int32_t x  = g_drag_x0 - dx;
    int32_t hi = (int32_t)(g_page_cnt - 1) * SCREEN_W;
    int     slot;
    int     idx;

    if (!g_drag_active)
    {
        return;
    }
    if (x < 0)
    {
        x = 0;
    }
    if (x > hi)
    {
        x = hi;
    }
    pager_set_x(x);

    /* 露出来就要开始跑：每帧都问一次，而不是等页号越过中点。预加载只是把
     * 页面和应用建好、挂起；唤醒在这里。挂在"页号变化"上的话，前半程露出
     * 来的那一页是黑的，越过中点才"弹"出来。 */
    deck_wake_peeking();

    /* 页号跟着最近的槽位走（边缘页面是否可拉、主界面是否在视野里都靠它）。 */
    slot = (int)((x + SCREEN_W / 2) / SCREEN_W);
    if (slot >= g_page_cnt)
    {
        slot = g_page_cnt - 1;
    }
    idx = deck_of_slot(slot);
    if (idx != g_page_idx)
    {
        g_page_idx = idx;
        UI_DBG("[ui] page -> %d (drag x %d)\r\n", idx, (int)x);
    }
}

/* 松手：按位移定落点，甩得够快就多翻一页，然后动画过去。 */
void pager_drag_end(int32_t dx, uint32_t held_ms)
{
    int t;

    if (!g_drag_active)
    {
        return;
    }
    g_drag_active = 0;

    /* 落点规则在 sys_deck_math.h（纯函数，selftest 直接测它）：
     * 位移过半翻页；甩得够快时不足半页也翻。 */
    t = pager_landing_slot(g_drag_x0, dx, held_ms, SCREEN_W, g_page_cnt,
                           PAGER_FLING_PX_S);
    pager_go(deck_of_slot(t), LV_ANIM_ON);
}

/* 这根手指没在翻页（去了面板 / 应用 / 边缘）：把拖动状态收掉。 */
void pager_drag_cancel(void)
{
    g_drag_active = 0;
}

/* 落点动画在跑吗（按下时决定要不要先转槽位）。 */
int pager_busy(void)
{
    return g_page_anim;
}

/* ---------------------------------------------------------------------------
 * make_page
 * ------------------------------------------------------------------------- */
lv_obj_t *make_page(int idx)
{
    lv_obj_t *page = lv_obj_create(g_pager);

    style_round(page);
    lv_obj_set_style_radius(page, 0, 0);
    lv_obj_set_style_clip_corner(page, false, 0);
    lv_obj_set_pos(page, idx * SCREEN_W, 0);

    /* 页面自己不滚：横向翻页归分页器，纵向滚动归页面里的控件。 */
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    g_page[idx] = page;
    return page;
}

/* ---------------------------------------------------------------------------
 * deck_of_slot
 * ------------------------------------------------------------------------- */
/* 槽位与页号的换算（见 g_page_off）。 */
int deck_of_slot(int slot)
{
    return deck_slot_to_page(slot, g_page_off, g_page_cnt);
}

/* ---------------------------------------------------------------------------
 * slot_of_deck
 * ------------------------------------------------------------------------- */
int slot_of_deck(int idx)
{
    return deck_page_to_slot(idx, g_page_off, g_page_cnt);
}

/* ---------------------------------------------------------------------------
 * deck_rotate
 * ------------------------------------------------------------------------- */
/* 环形分页器在两端转一格：dir > 0 把第 0 槽的页面挪到最后（后面又多出
 * 一页可去），dir < 0 反过来。只在按下那一刻、分页器停稳并且正停在端点
 * 上时调用。画面完全不动 —— 页面换了槽位，卷动位置同步挪一格。 */
void deck_rotate(int dir)
{
    int32_t x;
    int     slot;

    if (g_page_cnt < 2)
    {
        return;
    }
    x = g_page_x;
    if (x % SCREEN_W != 0 || g_page_anim)
    {
        return;                 /* 还在两页之间 / 动画没停：这一手先不转 */
    }
    slot = (int)(x / SCREEN_W);
    if ((dir > 0 && slot != g_page_cnt - 1) || (dir < 0 && slot != 0))
    {
        return;
    }

    g_page_off = (dir > 0) ? (g_page_off + 1) % g_page_cnt
                           : (g_page_off + g_page_cnt - 1) % g_page_cnt;

    /* 页面换了槽位，偏移跟着挪一格，画面完全不动。 */
    g_pager_laying = 1;
    pager_set_x((slot - dir) * SCREEN_W);
    g_pager_laying = 0;
    UI_DBG("[ui] rotate dir=%d off=%d slot=%d->%d\r\n", dir, g_page_off,
           slot, slot - dir);
}

/* ---------------------------------------------------------------------------
 * load_page
 * ------------------------------------------------------------------------- */
/* 把分页器滑到某个页面。第 0 页是主界面：回到它时请主循环物化表头节点
 * （sys_ui_home_needs_start）。 */
/* 把分页器放到第 @p idx 页（页号，不是槽位）。
 *
 * 这是"放回某页"的唯一入口：槽位换算、滚动动画、实时页号的同步都在
 * 这里（页号就是状态，不再从像素反推）。
 *
 * 分页器是环形的：页面在槽位上的摆放由 g_page_off 决定，这里只问
 * slot_of_deck()。 */
void pager_go(int idx, lv_anim_enable_t anim)
{
    if (g_page_cnt <= 0)
    {
        return;
    }
    if (idx < 0 || idx >= g_page_cnt)
    {
        idx = 0;
    }

    g_page_idx = idx;
    pager_slide_to(idx, (anim == LV_ANIM_ON) ? PAGER_SNAP_MS : 0);

    if (idx == 0 && home_available() && g_home_live == NULL &&
        !home_view_is_js())
    {
        home_view_request_start();
    }
}

/* ---------------------------------------------------------------------------
 * build_pages
 * ------------------------------------------------------------------------- */
/* 按一级界面链表建分页器的全部页面：第 0 页是主界面（内容层 + 空提示），
 * 后面每页一个一级页面。C 应用页在第一次进入时才 build()，JS 页在进入时
 * 启动它的脚本。 */
void build_pages(void)
{
    int i;

    g_page_cnt = sys_deck_count();
    if (g_page_cnt < 1)
    {
        g_page_cnt = 1;
    }
    if (g_page_cnt > PAGES_MAX)
    {
        g_page_cnt = PAGES_MAX;
    }

    /* 全新的页面：槽位从第 0 页排起。 */
    g_page_off     = 0;
    g_pager_laying = 0;

    build_home();

    for (i = 1; i < g_page_cnt; i++)
    {
        lv_obj_t   *page = make_page(i);
        deck_js_t  *slot = &g_deck_js[i];

        sys_ui_style_panel(page);
        sys_deck_set_page(i, page);

        slot->body    = NULL;
        slot->app_scr = NULL;
        slot->view    = DECK_VIEW_NONE;
        g_deck_built[i] = 0;
        g_deck_fresh[i] = 0;
        g_deck_warm[i]  = 0;
    }
    g_deck_idle_ms = SYS_HAL->now_ms();
}

/* ---------------------------------------------------------------------------
 * deck_page_enter
 * ------------------------------------------------------------------------- */
/*----------------------------------------------------------------------------
 * 一级页面：进入 / 离开
 *--------------------------------------------------------------------------*/
/* 进入一页。C 应用页在这里 build() + show()；JS 页只登记，启动 / 唤起交给
 * 主循环（启动会跑脚本并重排 LVGL，不能从事件回调里做）。
 *
 * 生命周期规则（用户要求）：
 *   - 本来就在跑（前台或后台）：唤起它，离开时只收回后台；
 *   - 没在跑：以这一页为宿主启动它，离开时结束它，不留在后台。 */
static void deck_page_enter(int idx)
{
    const sys_deck_app_t *app;
    const char           *path;

    if (idx <= 0 || idx >= g_page_cnt)
    {
        return;
    }

    app = sys_deck_app_at(idx);
    if (app != NULL)
    {
        if (!g_deck_built[idx])
        {
            g_deck_built[idx] = 1;
            if (app->build != NULL)
            {
                app->build(sys_deck_page_at(idx));
            }
        }
        if (app->show != NULL)
        {
            app->show();
        }
        return;
    }

    path = sys_deck_path_at(idx);
    if (path == NULL)
    {
        return;
    }
    if (bg_find(path) < 0)
    {
        /* 落定时才启动（预加载没赶上）：也是「本次才启动」。 */
        g_deck_fresh[idx] = 1;
        g_deck_warm[idx]  = 1;
    }
    else if (!deck_warm_owned(idx))
    {
        /* 本来就在跑（后台或整屏打开过）：离开时只收回后台。预加载起来的
         * 保持「本次才启动」，滑走就结束。 */
        g_deck_fresh[idx] = 0;
    }
    g_deck_enter = idx;
}

/* ---------------------------------------------------------------------------
 * deck_page_leave
 * ------------------------------------------------------------------------- */
/* 离开一页。C 应用页 hide()；JS 页按上面的规则要么收回后台，要么结束。 */
static void deck_page_leave(int idx)
{
    const sys_deck_app_t *app;
    const char           *path;

    if (idx <= 0 || idx >= g_page_cnt)
    {
        return;
    }

    app = sys_deck_app_at(idx);
    if (app != NULL)
    {
        if (app->hide != NULL)
        {
            app->hide();
        }
        return;
    }

    path = sys_deck_path_at(idx);
    if (path == NULL)
    {
        return;
    }
    if (g_deck_warm[idx])
    {
        /* 预加载起来的页面应用：重新挂起 —— 帧停、声音停、界面留着，滑回来
         * 时立刻又是它。它不跑任何逻辑，所以不是"留在后台"：没有会话记录，
         * 控制中心也不会出现 chip。等它不再是相邻页了才真正结束
         * （deck_warm_evict_far）。 */
        (void)bg_pause_path(path);
        return;
    }
    if (g_deck_fresh[idx])
    {
        /* 本次进入才启动的：离开就结束，不占后台槽位。 */
        g_deck_fresh[idx] = 0;
        bg_exit_path(path);
    }
    else
    {
        /* 原本就在跑：只是把屏幕还回去，它继续在后台跑。 */
        bg_hide_path(path);
    }
}

/* ---------------------------------------------------------------------------
 * deck_warm_owned
 * ------------------------------------------------------------------------- */
/* 这一页的应用是预加载起来的（= 还归一级页面管）。 */
int deck_warm_owned(int idx)
{
    return g_deck_warm[idx] != 0;
}

/* ---------------------------------------------------------------------------
 * deck_warm_need
 * ------------------------------------------------------------------------- */
/* 第 @p idx 页的界面建好了吗。 */
static int deck_warm_need(int idx)
{
    const char *path;

    if (idx <= 0 || idx >= g_page_cnt)
    {
        return 0;
    }
    if (sys_deck_app_at(idx) != NULL)
    {
        return !g_deck_built[idx];
    }
    path = sys_deck_path_at(idx);
    return (path != NULL) && (bg_find(path) < 0);
}

/* ---------------------------------------------------------------------------
 * deck_warm_page
 * ------------------------------------------------------------------------- */
/* 预加载第 @p idx 页的界面。JS 页的脚本启动会阻塞（引擎、解析、顶层建树
 * 都在里面），所以只能在主循环里做。 */
static void deck_warm_page(int idx)
{
    const sys_deck_app_t *app;
    const char           *path;

    if (idx <= 0 || idx >= g_page_cnt)
    {
        return;
    }

    app = sys_deck_app_at(idx);
    if (app != NULL)
    {
        if (!g_deck_built[idx])
        {
            g_deck_built[idx] = 1;
            if (app->build != NULL)
            {
                app->build(sys_deck_page_at(idx));
            }
        }
        return;
    }

    path = sys_deck_path_at(idx);
    if (path == NULL || bg_find(path) >= 0)
    {
        return;
    }
    /* 没有空槽就先不预加载：为了一页的界面把正在放歌的后台应用挤掉，
     * 或者把另一页的预加载挤掉再被它挤回来（来回抖动），都不值。 */
    if (bg_free_slots() <= 0)
    {
        return;
    }

    g_deck_fresh[idx] = 1;          /* 本次才启动：滑走就结束 */
    g_deck_warm[idx]  = 1;
    SYS_HAL->log("[deck] preload page %d: %s\r\n", idx, path);
    if (sys_apps_run_path_as_page_paused(path) != 0 || bg_find(path) < 0)
    {
        g_deck_fresh[idx] = 0;      /* 启动失败：落定时走常规路径 */
        g_deck_warm[idx]  = 0;
    }
}

/* ---------------------------------------------------------------------------
 * deck_warm_idle
 * ------------------------------------------------------------------------- */
/* 主循环：空闲时补一页预加载。一次只做一页 —— 启动脚本会把 UI 任务占住
 * 一两百毫秒，连着做两页就是连着卡两下。 */
static void deck_warm_idle(void)
{
    int i;
    int cand[DECK_WARM_RADIUS * 2];
    int n = 0;

    /* 只在停稳、没人在滑、也没有挂起的事情时动手。 */
    if (g_view != VIEW_HOME || sys_input_pressed() ||
        g_page_anim || g_page_idx != g_ink_page || g_deck_enter >= 0)
    {
        return;
    }
    /* 刚停稳的那一下先让动画和第一帧过去，再在后面的空闲里预加载。 */
    if ((uint32_t)(SYS_HAL->now_ms() - g_deck_idle_ms) < DECK_WARM_DELAY_MS)
    {
        return;
    }

    deck_warm_evict_far();

    /* 环形：主界面的左边是最后一页（右滑就到它），右边是第一页。第 0 页
     * 是主界面，它一直物化着，不需要预加载。按距离由近到远排队 —— 一次
     * 只启动一页（启动脚本会把 UI 任务占住一两百毫秒），下一个空闲再来
     * 补远处的。 */
    {
        int step;
        int d;
        int j;

        for (step = 1; step <= DECK_WARM_RADIUS &&
                        n < (int)(sizeof(cand) / sizeof(cand[0])); step++)
        {
            for (d = -1; d <= 1 &&
                          n < (int)(sizeof(cand) / sizeof(cand[0])); d += 2)
            {
                int idx = (g_ink_page + d * step + g_page_cnt) % g_page_cnt;

                if (idx <= 0 || idx >= g_page_cnt)
                {
                    continue;       /* 主界面：一直在 */
                }
                for (j = 0; j < n; j++)
                {
                    if (cand[j] == idx)
                    {
                        break;
                    }
                }
                if (j == n)
                {
                    cand[n++] = idx;
                }
            }
        }
    }
    for (i = 0; i < n; i++)
    {
        if (deck_warm_need(cand[i]))
        {
            deck_warm_page(cand[i]);
            return;
        }
    }
}

/* ---------------------------------------------------------------------------
 * deck_wake_peeking
 * ------------------------------------------------------------------------- */
/* 页面露出了一部分：这一页的应用现在才真的开始跑（恢复帧、可以出声）。
 * 在 LVGL 事件里被调用，所以只翻标志 —— 第一帧由下一次泵执行。 */
static void deck_wake_peeking(void)
{
    int32_t x;
    int     first, last, i;

    if (g_view != VIEW_HOME)
    {
        return;
    }

    x = g_page_x;
    if (x < 0)
    {
        x = 0;
    }
    if (x > (g_page_cnt - 1) * SCREEN_W)
    {
        x = (g_page_cnt - 1) * SCREEN_W;
    }
    first = (int)(x / SCREEN_W);
    last  = (int)((x + SCREEN_W - 1) / SCREEN_W);
    if (last >= g_page_cnt)
    {
        last = g_page_cnt - 1;
    }

    for (i = first; i <= last; i++)
    {
        const char *path;
        int         d = deck_of_slot(i);    /* 槽位 != 页号：环形分页器会转 */

        if (d <= 0)
        {
            continue;               /* 第 0 页是主界面，不走这条路 */
        }
        path = sys_deck_path_at(d);
        if (path != NULL)
        {
            /* 这个应用之前是整屏打开的（从应用网格进来、又藏到后台）：它的
             * 控件树还挂在那个全屏屏幕里，这一页其实是空的 —— 现在就把
             * body 搬回页里，否则露头到落定之间整段都是黑页。应用屏幕此刻
             * 没有显示（用户正在分页器上），所以不涉及切屏幕。 */
            if (g_deck_js[d].view == DECK_VIEW_APP &&
                lv_screen_active() != g_deck_js[d].app_scr)
            {
                deck_js_attach_page(d);
            }
            (void)bg_resume_path(path);
        }
    }
}

/* ---------------------------------------------------------------------------
 * deck_warm_park
 * ------------------------------------------------------------------------- */
/* 手指滑走了、没有落到这一页：它的应用重新挂起（界面留着，帧与声音停）。
 * 不结束它 —— 下一次滑回来还是同一份界面，不用再等一次启动。 */
static void deck_warm_park(int idx)
{
    const char *path;

    if (idx <= 0 || idx >= g_page_cnt || !g_deck_warm[idx])
    {
        return;
    }
    path = sys_deck_path_at(idx);
    if (path != NULL)
    {
        (void)bg_pause_path(path);
    }
}

/* ---------------------------------------------------------------------------
 * deck_warm_park_all
 * ------------------------------------------------------------------------- */
/* 落定到 @p keep 页：除了落定的那一页和正在离开的那一页，其余页上由我们
 * 预加载起来的应用先挂起来 —— 手指只是路过，没真的进去。 */
static void deck_warm_park_all(int keep, int leaving)
{
    int i;

    for (i = 1; i < g_page_cnt; i++)
    {
        if (i != keep && i != leaving)
        {
            deck_warm_park(i);
        }
    }
}

/* ---------------------------------------------------------------------------
 * deck_warm_evict_far
 * ------------------------------------------------------------------------- */
/* 预加载起来的应用只在相邻的两页上才有意义：滑到远处之后，不再相邻的那
 * 一页真正结束（界面的内存跟着还回去）。相邻按环形算 —— 主界面的左右就是
 * 最后一页和第一页。 */
void deck_warm_evict_far(void)
{
    int i;

    for (i = 1; i < g_page_cnt; i++)
    {
        const char *path;
        int         dist = i - g_ink_page;

        if (dist < 0)
        {
            dist = -dist;
        }
        if (dist > g_page_cnt - dist)
        {
            dist = g_page_cnt - dist;
        }
        if (dist <= DECK_WARM_RADIUS || !g_deck_warm[i])
        {
            continue;
        }
        path = sys_deck_path_at(i);
        g_deck_fresh[i] = 0;
        g_deck_warm[i]  = 0;
        if (path != NULL)
        {
            bg_exit_path(path);
        }
    }
}

/* ---------------------------------------------------------------------------
 * deck_settle
 * ------------------------------------------------------------------------- */
/* 落定到第 @p idx 页：只有真的换页才做进入 / 离开。 */
void deck_settle(int idx)
{
    int old = g_ink_page;

    g_deck_idle_ms = SYS_HAL->now_ms();

    /* 手指改变了主意：为别的页预加载起来的应用重新挂起（界面留着，帧与
     * 声音停），下一次滑过去还是同一份界面。 */
    deck_warm_park_all(idx, old);

    if (idx == old)
    {
        return;
    }

    /* 离开第 0 页：JS 主界面脚本在运行时独占 UI 任务，主循环停在它里面，
     * 到不了「启动一级页面应用」那一步。请它停下（回到第 0 页时框架按常规
     * 重新物化它）。C 主界面不阻塞，这个调用什么也不做。 */
    if (old == 0)
    {
        (void)home_defer_leave(HOME_PEND_NONE);
    }

    deck_page_leave(old);
    g_ink_page = idx;

    deck_page_enter(idx);
}

/* ---------------------------------------------------------------------------
 * deck_after_settle
 * ------------------------------------------------------------------------- */
/* 分页器停下来之后：真的换了页才进入 / 离开那一页。顺带在第 0 页把主界面
 * 重新物化（分页器离开期间它一直留着）。边缘页面打开时不这么做：把那个
 * 页面拉入的左边缘拖动也会让分页器停在第 0 页，在它底下物化的主界面会一
 * 直待在第 0 页上，直到任务被交还。 */
void deck_after_settle(int idx)
{
    deck_settle(idx);

    if (idx == 0 && home_available() && g_home_live == NULL &&
        !home_view_is_js() && home_in_sight())
    {
        home_view_request_start();
    }
}

/* ---------------------------------------------------------------------------
 * deck_pager_rebuild
 * ------------------------------------------------------------------------- */
/* 一级页面变了：整块重建分页器。只在主循环里调用（绝不在 LVGL 回调内），
 * 而且必须在所有以分页器页面为宿主的应用都退出之后 —— 下面的
 * lv_obj_clean() 会删掉它们的控件。 */
void deck_pager_rebuild(void)
{
    int i;

    sys_apps_deck_stop_all();
    bg_pump((uint32_t)SYS_HAL->now_ms());

    for (i = 0; i < PAGES_MAX; i++)
    {
        g_deck_js[i].body    = NULL;
        g_deck_js[i].app_scr = NULL;
        g_deck_js[i].view    = DECK_VIEW_NONE;
        g_deck_built[i] = 0;
        g_deck_fresh[i] = 0;
        g_deck_warm[i]  = 0;
    }

    home_teardown();
    lv_obj_clean(g_pager);
    g_home_layer = NULL;
    g_home_empty = NULL;
    g_home_clean_pending = 0;

    g_deck_enter   = -1;
    g_ink_page     = 0;
    g_page_idx     = 0;
    g_page_anim    = 0;
    g_deck_idle_ms = SYS_HAL->now_ms();

    build_pages();

    if (home_available())
    {
        home_view_request_start();
    }
    pager_go(0, LV_ANIM_OFF);
    SYS_HAL->log("[deck] pager rebuilt: %d page(s)\r\n", g_page_cnt);
}

/* ---------------------------------------------------------------------------
 * deck_changed
 * ------------------------------------------------------------------------- */
/* sys_deck.c 的回调：链表被增删调序了。JS 主界面脚本运行时不能碰分页器
 * （它正画在第 0 页的内容层里），所以先请它停下，等它结束后再重建。 */
void deck_changed(void)
{
    if (home_defer_leave(HOME_PEND_DECK))
    {
        return;
    }
    g_deck_rebuild_req = 1;
}

/* ---------------------------------------------------------------------------
 * deck_js_index
 * ------------------------------------------------------------------------- */
/*----------------------------------------------------------------------------
 * JS 一级页面：同一份应用，两种视图
 *
 * body 永远承载应用的控件树（脚本在启动时就把父节点交给了它），这里只把
 * body 在「分页器第 i 页」和「带标题栏的全屏屏幕」之间搬 —— 应用不重启，
 * JS 端句柄全程有效。从应用网格打开永远是全屏这一种，左右滑到它则是页
 * 里那一种；两者的底层是同一个正在运行的应用。
 *--------------------------------------------------------------------------*/
int deck_js_index(const char *path)
{
    int i;

    if (path == NULL || path[0] == '\0')
    {
        return -1;
    }
    for (i = 1; i < g_page_cnt; i++)
    {
        const char *p = sys_deck_path_at(i);

        if (p != NULL && strcmp(p, path) == 0)
        {
            return i;
        }
    }
    return -1;
}

/* ---------------------------------------------------------------------------
 * deck_js_attach_app
 * ------------------------------------------------------------------------- */
/* 把第 @p i 页的 body 搬进带标题栏的全屏屏幕。 */
static void deck_js_attach_app(int i, const char *title)
{
    deck_js_t *slot = &g_deck_js[i];
    lv_obj_t  *scr;

    if (slot->body == NULL)
    {
        return;
    }

    g_on_back = sys_apps_request_exit;
    sys_ui_app_ask_close();
    sys_overlay_toast_clear();
    edges_park();
    home_teardown();

    scr = make_screen();
    /* body 先放进去（全屏），标题栏后建，于是标题栏落在上面一层，返回按钮
     * 始终可点。一级页面应用因此要避开顶部那条标题栏。 */
    lv_obj_set_parent(slot->body, scr);
    lv_obj_set_pos(slot->body, 0, 0);
    app_chrome(scr, title);

    slot->app_scr = scr;
    slot->view    = DECK_VIEW_APP;

    ui_mem("deck_js_app");
    g_view = VIEW_APP;
    lv_screen_load(scr);
}

/* ---------------------------------------------------------------------------
 * deck_js_attach_page
 * ------------------------------------------------------------------------- */
/* 把第 @p i 页的 body 从全屏屏幕搬回它在分页器里的那一页，并删掉那个
 * 屏幕。用户在整屏看过这个应用、又左右滑到它那一页时走这里：仍然是同一个
 * 应用、同一棵控件树，只是换了个呈现方式。 */
void deck_js_attach_page(int i)
{
    deck_js_t *slot = &g_deck_js[i];
    lv_obj_t  *page = sys_deck_page_at(i);

    if (slot->body == NULL || page == NULL)
    {
        return;
    }
    if (slot->view == DECK_VIEW_PAGE && slot->app_scr == NULL)
    {
        return;                 /* 已经在页里了 */
    }

    if (slot->app_scr != NULL && lv_screen_active() == slot->app_scr)
    {
        /* 正整屏显示着它：先把框架的屏幕装回去，再搬 body。 */
        g_on_back = NULL;
        sys_ui_app_ask_close();
        sys_ui_show_home_screen();
    }

    lv_obj_set_parent(slot->body, page);
    lv_obj_set_pos(slot->body, 0, 0);

    if (slot->app_scr != NULL)
    {
        lv_obj_delete(slot->app_scr);   /* body 已经搬走，删屏幕不连带它 */
        slot->app_scr = NULL;
    }
    slot->view = DECK_VIEW_PAGE;
    sys_overlay_toast_clear();
    sys_ui_bg_refresh();
}

/* ---------------------------------------------------------------------------
 * sys_ui_deck_js_begin
 * ------------------------------------------------------------------------- */
lv_obj_t *sys_ui_deck_js_begin(const char *path, const char *title, int as_page)
{
    int        i = deck_js_index(path);
    lv_obj_t  *page;
    deck_js_t *slot;
    lv_obj_t  *body;

    if (i < 0)
    {
        return NULL;            /* 不是一级页面：调用方走普通应用屏幕 */
    }
    slot = &g_deck_js[i];
    if (slot->body != NULL)
    {
        return slot->body;
    }
    page = sys_deck_page_at(i);
    if (page == NULL)
    {
        return NULL;
    }

    body = make_layer(page);
    slot->body    = body;
    slot->app_scr = NULL;
    slot->view    = DECK_VIEW_PAGE;

    if (!as_page)
    {
        /* 从应用网格打开：照旧整屏直接打开。 */
        deck_js_attach_app(i, title);
    }
    return body;
}

/* ---------------------------------------------------------------------------
 * sys_ui_deck_js_view_app
 * ------------------------------------------------------------------------- */
void sys_ui_deck_js_view_app(const char *path, const char *title)
{
    int i = deck_js_index(path);

    if (i < 0)
    {
        return;
    }
    /* 用户真的把它当应用打开了（应用网格 / 控制中心恢复）：这一页不再
     * "拥有"它 —— 之后从这一页滑走时按「本来就在跑」处理（收回后台、
     * chip 留着），而不是当成预加载起来的页应用挂起。 */
    g_deck_fresh[i] = 0;
    g_deck_warm[i]  = 0;

    if (g_deck_js[i].view == DECK_VIEW_APP && g_deck_js[i].app_scr != NULL)
    {
        sys_ui_app_screen_show(g_deck_js[i].app_scr, title);
        return;
    }
    deck_js_attach_app(i, title);
}

/* ---------------------------------------------------------------------------
 * sys_ui_deck_js_show
 * ------------------------------------------------------------------------- */
/* 应用回到前台（bg_show 的宿主回调）：按它此刻的视图显示。 */
void sys_ui_deck_js_show(const char *path, const char *title)
{
    int        i = deck_js_index(path);
    deck_js_t *slot;

    if (i < 0)
    {
        return;
    }
    slot = &g_deck_js[i];

    if (slot->view == DECK_VIEW_APP && slot->app_scr != NULL)
    {
        sys_ui_app_screen_show(slot->app_scr, title);
        return;
    }
    /* PAGE 视图：body 就在它的页里，把分页器滑到那一页（已经在就别再滑，
     * 免得绕回来重入）。手指正按在分页器上时不动手 —— 用户正在把它滑进
     * 来，不能把页面从手指底下拽走。 */
    if (slot->view == DECK_VIEW_PAGE && g_ink_page != i &&
        !sys_input_pressed())
    {
        sys_ui_deck_goto(i);
    }
}

/* ---------------------------------------------------------------------------
 * sys_ui_deck_js_hidden
 * ------------------------------------------------------------------------- */
void sys_ui_deck_js_hidden(const char *path)
{
    int i = deck_js_index(path);

    if (i < 0)
    {
        return;
    }
    if (g_deck_js[i].view != DECK_VIEW_APP || g_deck_js[i].app_scr == NULL)
    {
        return;                 /* 页里的应用没有"屏幕"可收 */
    }
    sys_ui_app_screen_hide(g_deck_js[i].app_scr);
}

/* ---------------------------------------------------------------------------
 * sys_ui_deck_js_delete
 * ------------------------------------------------------------------------- */
void sys_ui_deck_js_delete(const char *path)
{
    int        i = deck_js_index(path);
    deck_js_t *slot;
    lv_obj_t  *scr;

    if (i < 0)
    {
        return;
    }
    slot = &g_deck_js[i];
    scr  = slot->app_scr;

    slot->app_scr = NULL;
    slot->view    = DECK_VIEW_NONE;
    g_deck_fresh[i] = 0;

    if (scr != NULL && lv_screen_active() == scr)
    {
        /* 应用结束时正显示着它：先离开这个屏幕（回到进来之前的地方）再删。 */
        g_on_back = NULL;
        sys_ui_app_ask_close();
        app_origin_restore(0);
    }
    if (slot->body != NULL)
    {
        lv_obj_delete(slot->body);      /* 应用的控件树跟着 body 一起没 */
        slot->body = NULL;
    }
    if (scr != NULL)
    {
        lv_obj_delete(scr);
    }
    sys_ui_bg_refresh();
}

/* ---------------------------------------------------------------------------
 * sys_ui_deck_js_view
 * ------------------------------------------------------------------------- */
int sys_ui_deck_js_view(const char *path)
{
    int i = deck_js_index(path);

    return (i >= 0) ? g_deck_js[i].view : DECK_VIEW_NONE;
}

/* ---------------------------------------------------------------------------
 * sys_ui_deck_tick_pending
 * ------------------------------------------------------------------------- */
/* 主循环：把一级页面的事件补上（重建分页器、启动页里的 JS 应用）。 */
void sys_ui_deck_tick_pending(void)
{
    int idx;

    if (g_deck_rebuild_req)
    {
        g_deck_rebuild_req = 0;
        deck_pager_rebuild();
        return;
    }

    idx = g_deck_enter;
    g_deck_enter = -1;

    /* 三条都要满足才算"还停在这一页"：落定页、分页器实时位置（SCROLL 里
     * 更新的 g_page_idx）、以及当前视图。用户松手后又滑走、或分页器弹回
     * 别的页时，就不该再启动这个应用。 */
    if (idx > 0 && idx < g_page_cnt && idx == g_ink_page && idx == g_page_idx &&
        g_view == VIEW_HOME)
    {
        const char *path = sys_deck_path_at(idx);

        if (path != NULL)
        {
            /* 之前是整屏打开过这个应用（比如从应用网格）并隐藏到后台：现在
             * 是用户滑到了它那一页，所以他看到的是页里那个视图，不是整屏。 */
            if (g_deck_js[idx].view == DECK_VIEW_APP)
            {
                deck_js_attach_page(idx);
            }
            if (bg_find(path) >= 0)
            {
                (void)bg_show(path); /* 宿主回调会按视图把它显示出来 */
            }
            else
            {
                sys_apps_run_path_as_page(path);
            }
        }
    }

    /* 停稳了、没事干了：把相邻两页的界面先建好（一次一页）。 */
    deck_warm_idle();
}

/* ---------------------------------------------------------------------------
 * sys_ui_deck_goto
 * ------------------------------------------------------------------------- */
void sys_ui_deck_goto(int idx)
{
    if (idx < 0 || idx >= g_page_cnt)
    {
        return;
    }
    g_deck_enter = -1;
    if (g_page_idx == idx && lv_screen_active() == g_scr_root)
    {
        deck_settle(idx);
        return;
    }
    goto_page(idx, LV_SCREEN_LOAD_ANIM_NONE);
}

#endif /* CONFIG_LVGL && CONFIG_JS */
