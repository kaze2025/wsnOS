/**
 * @file home_clock.c
 * 手表的内置 C 主界面：时钟。
 *
 * 放在 app/watch/faces/ 下：一个主界面一个 .c，和文件系统里
 * watch/faces/<名字>/main.js 的 JS 主界面一一对应（只是这里是编进固件的
 * C 实现）。新增一个内置主界面就是往这个目录加一个 .c，再注册一次。
 *
 * 框架把整屏内容层交给这里的 build() 画一次；之后框架空闲时约 100 ms 调
 * 一次 tick()，时间只在分钟变化时才重写标签（每次改文本都会搅动 LVGL 的
 * 堆）。这个主界面从不阻塞 —— 主循环照常跑，窗口可拖动、toast 正常。
 *
 * 生命周期由 sys_interface.h 的主界面章节规定：进入视野物化一次，离开
 * 视野时框架只 hide + 标记待清理，真正清空发生在下一次物化之前。所以
 * build() 可以再次被调用，控件句柄必须在开头重新赋值。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"

#include "watch_homes.h"
#include "watch_sensors.h"

#include <stdio.h>

/* 框架调色板（sys_interface.h）。 */
#define C_TEXT      SYS_UI_COL_TEXT
#define C_MUTED     SYS_UI_COL_MUTED
#define C_ACCENT    SYS_UI_COL_ACCENT

#define CLOCK_HINT  "长按切换主界面"

/* 物化后的控件；teardown 之后失效，build() 会重新赋值。 */
static lv_obj_t *g_time;
static lv_obj_t *g_date;
static lv_obj_t *g_stats;

static const char *const WEEKDAY_ZH[7] =
{
    "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"
};

static void clock_tick(void)
{
    sys_time_t t;
    char       buf[64];
    int        wd;

    if (g_time == NULL || g_date == NULL || g_stats == NULL)
    {
        return;                 /* 还没物化（或刚被拆掉） */
    }

    sys_time_now(&t);
    wd = (t.weekday >= 0 && t.weekday < 7) ? t.weekday : 0;

    snprintf(buf, sizeof(buf), "%02d:%02d", t.hour, t.minute);
    sys_ui_set_text(g_time, buf);

    snprintf(buf, sizeof(buf), "%d月%d日 %s", t.month, t.day, WEEKDAY_ZH[wd]);
    sys_ui_set_text(g_date, buf);

    snprintf(buf, sizeof(buf), "步数 %d · 电量 %d%%",
             (int)watch_sensors_steps(), (int)watch_sensors_battery());
    sys_ui_set_text(g_stats, buf);
}

static void clock_build(lv_obj_t *root)
{
    lv_obj_t *lbl;

    /* 旧对象可能已经被框架清掉了：句柄一律重新赋值。 */
    g_time  = NULL;
    g_date  = NULL;
    g_stats = NULL;

    sys_ui_style_panel(root);

    g_date = sys_ui_text(root, "", &lv_font_sys_22, C_MUTED, 0, 0);
    lv_obj_align(g_date, LV_ALIGN_CENTER, 0, -122);

    g_time = sys_ui_text(root, "", &lv_font_montserrat_48, C_TEXT, 0, 0);
    lv_obj_align(g_time, LV_ALIGN_CENTER, 0, -42);

    g_stats = sys_ui_text(root, "", &lv_font_sys_16, C_ACCENT, 0, 0);
    lv_obj_align(g_stats, LV_ALIGN_CENTER, 0, 56);

    lbl = sys_ui_text(root, CLOCK_HINT, &lv_font_sys_16, C_MUTED, 0, 0);
    lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -72);

    clock_tick();
}

const sys_home_t watch_home_clock =
{
    .kind   = SYS_HOME_C,
    .id     = "clock",          /* 持久化身份：改显示文案不会丢选择 */
    .name   = "时钟(内置)",
    .icon   = "钟",
    .color  = SYS_UI_COL_ACCENT,
    .script = NULL,

    .build  = clock_build,
    .show   = clock_tick,       /* 重新进入视野时立刻校正时间 */
    .hide   = NULL,
    .tick   = clock_tick,
};

#endif /* CONFIG_LVGL && CONFIG_JS */
