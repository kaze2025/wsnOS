/**
 * @file deck_apps.c
 * 手表内置的 C 一级页面：计时器。
 *
 * 它和内置主界面是同一层东西（一个 build / show / hide / tick 的结构），
 * 只是挂在一级界面链表的某一页上，而不是第 0 页（sys_interface.h 第 7
 * 节）。框架保证：
 *
 *   - build(page) 在第一次进入这一页时画一次，设备重新建页时会再画；
 *   - tick() 只在用户正看着这一页时调用，所以计时器不用管自己是否可见。
 *
 * 时间基准是 SYS_HAL->now_ms()：页面被滑走再滑回来时，"已走"的时长仍然连续
 * —— 是否继续走由用户按下 开始 / 暂停 决定，与页面是否可见无关。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"

#include "watch_deck.h"

#include "wsn_api.h"

#include <stdint.h>
#include <stdio.h>

#define C_TEXT      SYS_UI_COL_TEXT
#define C_MUTED     SYS_UI_COL_MUTED
#define C_ACCENT    SYS_UI_COL_ACCENT
#define C_BACK      SYS_UI_COL_BACK
#define C_GREEN     SYS_UI_COL_GREEN
#define C_ORANGE    SYS_UI_COL_ORANGE

static lv_obj_t *g_clock;               /* mm:ss.cc */
static lv_obj_t *g_state;               /* 计时中 / 已暂停 */
static lv_obj_t *g_toggle;              /* 开始 / 暂停 */
static lv_obj_t *g_toggle_lbl;

static uint32_t g_accum_ms;             /* 之前各段累计 */
static uint32_t g_started_ms;           /* 本段开始时刻 */
static int      g_running;

/* 现在应该显示多少毫秒。 */
static uint32_t timer_now(void)
{
    if (!g_running)
    {
        return g_accum_ms;
    }
    return g_accum_ms + (uint32_t)(SYS_HAL->now_ms() - g_started_ms);
}

static void timer_paint(void)
{
    uint32_t ms = timer_now();
    uint32_t cs = (ms / 10u) % 100u;
    uint32_t s  = (ms / 1000u) % 60u;
    uint32_t m  = (ms / 60000u) % 100u;
    char     buf[24];

    snprintf(buf, sizeof(buf), "%02u:%02u.%02u", (unsigned)m, (unsigned)s,
             (unsigned)cs);
    sys_ui_set_text(g_clock, buf);
    sys_ui_set_text(g_state, g_running ? "计时中" : "已暂停");
    sys_ui_set_text(g_toggle_lbl, g_running ? "暂停" : "开始");

    if (g_toggle != NULL)
    {
        lv_obj_set_style_bg_color(g_toggle,
                                  lv_color_hex(g_running ? C_ORANGE : C_GREEN),
                                  0);
    }
}

static void timer_tick(void)
{
    if (g_clock == NULL)
    {
        return;                 /* 还没物化（或刚被拆掉） */
    }
    timer_paint();
}

static void timer_show(void)
{
    timer_paint();
}

static void cb_toggle(lv_event_t *e)
{
    (void)e;
    if (sys_ui_click_blocked())
    {
        return;
    }
    if (g_running)
    {
        g_accum_ms  = timer_now();
        g_running   = 0;
    }
    else
    {
        g_started_ms = (uint32_t)SYS_HAL->now_ms();
        g_running    = 1;
    }
    timer_paint();
}

static void cb_reset(lv_event_t *e)
{
    (void)e;
    if (sys_ui_click_blocked())
    {
        return;
    }
    g_accum_ms = 0;
    g_running  = 0;
    timer_paint();
}

static void timer_build(lv_obj_t *page)
{
    lv_obj_t *lbl;

    /* 旧对象可能已经被框架清掉了：句柄一律重新赋值。 */
    g_clock      = NULL;
    g_state      = NULL;
    g_toggle     = NULL;
    g_toggle_lbl = NULL;

    lbl = sys_ui_text(page, "计时器", &lv_font_sys_22, C_TEXT, 0, 0);
    lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, 74);

    g_clock = sys_ui_text(page, "00:00.00", &lv_font_montserrat_48, C_TEXT,
                          0, 0);
    lv_obj_align(g_clock, LV_ALIGN_CENTER, 0, -30);

    g_state = sys_ui_text(page, "", &lv_font_sys_16, C_MUTED, 0, 0);
    lv_obj_align(g_state, LV_ALIGN_CENTER, 0, 26);

    g_toggle = sys_ui_button(page, "开始", 93, 336, 130, 50, C_GREEN, C_TEXT,
                             cb_toggle, NULL);
    sys_ui_button(page, "复位", 243, 336, 130, 50, C_BACK, C_TEXT, cb_reset,
                  NULL);

    /* 按钮里的文字由 sys_ui_button 建好；拿到它好改 开始 / 暂停。 */
    g_toggle_lbl = lv_obj_get_child(g_toggle, 0);

    lbl = sys_ui_text(page, "左右滑动切换页面", &lv_font_sys_16, C_MUTED, 0, 0);
    lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -58);

    /* 第一次进来：把当前状态画出来。 */
    timer_paint();
}

const sys_deck_app_t watch_deck_timer =
{
    .id    = "timer",
    .name  = "计时器",
    .icon  = "时",
    .color = SYS_UI_COL_ORANGE,

    .build = timer_build,
    .show  = timer_show,
    .hide  = NULL,
    .tick  = timer_tick,
};

#endif /* CONFIG_LVGL && CONFIG_JS */
