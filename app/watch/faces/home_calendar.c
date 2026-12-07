/**
 * @file home_calendar.c
 * 手表的第三个内置 C 主界面：日历。
 *
 * 上面是大号日期和星期，下面是当月的月历（7 列 × 最多 6 行），今天用
 * 配色圆底标出来。日期全部来自 sys_time_now()，不额外占用固件里的数据。
 *
 * 月历的 42 个格子只在 build() 里建一次；tick() 每天跨过 0 点时才重排
 * 一遍（g_ymd 记住上次画的是哪一天），其余时间只做几次文本比较，不搅动
 * LVGL 的堆。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"

#include "watch_homes.h"

#include <stdio.h>

/* 框架调色板（sys_interface.h）。 */
#define C_TEXT      SYS_UI_COL_TEXT
#define C_MUTED     SYS_UI_COL_MUTED
#define C_ACCENT    SYS_UI_COL_ACCENT

#define CAL_HINT    "长按切换主界面"

/* 月历网格：7 列 × 6 行，按 466 宽居中。 */
#define CAL_COLS    7
#define CAL_ROWS    6
#define CAL_CELLS   (CAL_COLS * CAL_ROWS)
#define CELL_W      40
#define CELL_H      34
#define GRID_X      (((int32_t)466 - CAL_COLS * CELL_W) / 2)
#define HEAD_Y      150         /* 星期一行 */
#define ROW0_Y      176         /* 第一周 */
#define TEXT_DY     9           /* 格子里文字垂直居中：(CELL_H-16)/2 */
#define MARK_D      34          /* 今天的高亮圆 */

static lv_obj_t *g_title;               /* 2026年11月 */
static lv_obj_t *g_day;                 /* 大号日 */
static lv_obj_t *g_wd;                  /* 星期三 */
static lv_obj_t *g_cell[CAL_CELLS];     /* 月历格子 */
static lv_obj_t *g_mark;                /* 今天的高亮圆 */
static int       g_ymd;                 /* 上次画的是哪一天，YYYYMMDD */

static const char *const WD_LONG[7] =
{
    "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"
};

static const char *const WD_SHORT[7] = { "日", "一", "二", "三", "四", "五", "六" };

static int days_in_month(int year, int month)
{
    static const int DIM[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int              leap;

    if (month < 1 || month > 12)
    {
        return 30;
    }
    if (month != 2)
    {
        return DIM[month - 1];
    }

    leap = ((year % 4 == 0) && (year % 100 != 0)) || (year % 400 == 0);
    return 28 + leap;
}

/* 按 @p t 重排月历：1 号落在哪一列、当月几天、今天高亮在哪一格。 */
static void grid_fill(const sys_time_t *t)
{
    int first_wd = (t->weekday - ((t->day - 1) % 7) + 7) % 7;
    int days     = days_in_month(t->year, t->month);
    int idx      = first_wd + t->day - 1;
    int i;

    for (i = 0; i < CAL_CELLS; i++)
    {
        char buf[8];
        int  d   = i - first_wd + 1;
        int  col = i % CAL_COLS;

        if (d < 1 || d > days)
        {
            buf[0] = '\0';
        }
        else
        {
            snprintf(buf, sizeof(buf), "%d", d);
        }
        sys_ui_set_text(g_cell[i], buf);

        /* 周末和本月之前 / 之后的空格用弱色，今天在圆底上写字。 */
        lv_obj_set_style_text_color(g_cell[i],
                                    lv_color_hex((i == idx) ? 0xffffffu :
                                                 ((col == 0) || (col == 6))
                                                     ? C_MUTED : C_TEXT), 0);
    }

    lv_obj_set_pos(g_mark,
                   GRID_X + (idx % CAL_COLS) * CELL_W + (CELL_W - MARK_D) / 2,
                   ROW0_Y + (idx / CAL_COLS) * CELL_H);
}

static void calendar_tick(void)
{
    sys_time_t t;
    char       buf[48];
    int        wd;
    int        ymd;

    if (g_day == NULL)
    {
        return;                 /* 还没物化（或刚被拆掉） */
    }

    sys_time_now(&t);
    wd = (t.weekday >= 0 && t.weekday < 7) ? t.weekday : 0;

    snprintf(buf, sizeof(buf), "%d年%d月", t.year, t.month);
    sys_ui_set_text(g_title, buf);

    snprintf(buf, sizeof(buf), "%d", t.day);
    sys_ui_set_text(g_day, buf);

    sys_ui_set_text(g_wd, WD_LONG[wd]);

    /* 同一天里 tick 只做几次字符串比较；跨天才重排月历。 */
    ymd = t.year * 10000 + t.month * 100 + t.day;
    if (ymd != g_ymd)
    {
        g_ymd = ymd;
        grid_fill(&t);
    }
}

static void calendar_build(lv_obj_t *root)
{
    lv_obj_t *lbl;
    int       i;

    /* 旧对象可能已经被框架清掉了：句柄一律重新赋值。 */
    g_title = NULL;
    g_day   = NULL;
    g_wd    = NULL;
    g_mark  = NULL;
    for (i = 0; i < CAL_CELLS; i++)
    {
        g_cell[i] = NULL;
    }

    sys_ui_style_panel(root);

    /* 先建高亮圆，后建的格子文字才压在它上面。 */
    g_mark = sys_ui_panel(root, 0, 0, MARK_D, MARK_D, C_ACCENT,
                          LV_RADIUS_CIRCLE);

    g_title = sys_ui_text(root, "", &lv_font_sys_16, C_MUTED, 0, 0);
    lv_obj_align(g_title, LV_ALIGN_CENTER, 0, -190);

    g_day = sys_ui_text(root, "", &lv_font_montserrat_48, C_TEXT, 0, 0);
    lv_obj_align(g_day, LV_ALIGN_CENTER, 0, -146);

    g_wd = sys_ui_text(root, "", &lv_font_sys_16, C_ACCENT, 0, 0);
    lv_obj_align(g_wd, LV_ALIGN_CENTER, 0, -108);

    for (i = 0; i < CAL_COLS; i++)
    {
        lbl = sys_ui_text(root, WD_SHORT[i], &lv_font_sys_16, C_MUTED,
                          GRID_X + i * CELL_W, HEAD_Y);
        lv_obj_set_width(lbl, CELL_W);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    }

    for (i = 0; i < CAL_CELLS; i++)
    {
        g_cell[i] = sys_ui_text(root, "", &lv_font_sys_16, C_TEXT,
                                GRID_X + (i % CAL_COLS) * CELL_W,
                                ROW0_Y + (i / CAL_COLS) * CELL_H + TEXT_DY);
        lv_obj_set_width(g_cell[i], CELL_W);
        lv_obj_set_style_text_align(g_cell[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_clickable(g_cell[i], false);
    }

    lbl = sys_ui_text(root, CAL_HINT, &lv_font_sys_16, C_MUTED, 0, 0);
    lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -50);

    g_ymd = 0;
    calendar_tick();
}

const sys_home_t watch_home_calendar =
{
    .kind   = SYS_HOME_C,
    .id     = "calendar",       /* 持久化身份：改显示文案不会丢选择 */
    .name   = "日历(内置)",
    .icon   = "历",
    .color  = SYS_UI_COL_ORANGE,
    .script = NULL,

    .build  = calendar_build,
    .show   = calendar_tick,    /* 重新进入视野时立刻校正日期 */
    .hide   = NULL,
    .tick   = calendar_tick,
};

#endif /* CONFIG_LVGL && CONFIG_JS */
