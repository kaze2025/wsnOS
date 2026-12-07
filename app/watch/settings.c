/**
 * @file settings.c
 * 设置列表 + 一级页面编辑器（控制中心里「设置」磁贴点开的卡片）。
 *
 * 属于手表产品，不属于 sys_framework：「设置」只是一个入口，和手电筒
 * 一样是控制中心上的一块磁贴，点开后是一张盖在控制中心页面上的卡片。
 *
 * 卡片里唯一的实质功能是「一级页面」：
 *
 *   - 第一行固定是主界面（框架保证它在链表第一个，不可删不可移）；
 *   - 下面是候选应用 —— 框架注册的内置 C 应用页 + 已安装的常驻小程序。
 *     点一行就在一级页面里加上 / 去掉它，右边的 上 / 下 调整顺序；
 *   - 每次改动由框架立即落盘（home.cfg），并重建分页器。
 *
 * 行的重建永远推迟到下一个 LVGL 定时器周期：点击回调正在遍历的控件不能
 * 在自己的事件里被删掉。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"      /* 框架：控件包、一级界面 API */

#include "watch_settings.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define C_CARD          SYS_UI_COL_CARD
#define C_CARD_HI       SYS_UI_COL_CARD_HI
#define C_TEXT          SYS_UI_COL_TEXT
#define C_MUTED         SYS_UI_COL_MUTED
#define C_ACCENT        SYS_UI_COL_ACCENT
#define C_BACK          SYS_UI_COL_BACK
#define C_DOT           SYS_UI_COL_DOT

/* 卡片几何：与通知详情卡同款（圆屏上 340 宽在 y ≈ 88..388 内完整可见）。 */
#define CARD_X          63
#define CARD_Y          88
#define CARD_W          340
#define CARD_H          300

#define ROW_W           316
#define ROW_H           44
#define LIST_X          12
#define LIST_Y          110
#define LIST_W          316
#define LIST_H          168

/* 候选行：C 应用页 8 个 + 小程序 24 个，够用了。 */
#define CAND_MAX        24

static lv_obj_t *g_root;                /* 控制中心页面根（卡片挂在这里） */
static lv_obj_t *g_list_card;           /* 「设置」列表 */
static lv_obj_t *g_deck_card;           /* 「一级页面」编辑器 */
static lv_obj_t *g_deck_list;           /* 编辑器里的候选行容器 */

/* 候选快照：只在重建时刷新，点击回调里的下标指向它。 */
static sys_deck_cand_t g_cands[CAND_MAX];
static int             g_cand_count;

/*----------------------------------------------------------------------------
 * 小工具
 *--------------------------------------------------------------------------*/
/* 行重建推迟到下一个定时器周期（见文件头）。 */
static void list_rebuild(void);

static void rebuild_later_cb(lv_timer_t *t)
{
    (void)t;
    list_rebuild();
}

static void defer_rebuild(void)
{
    lv_timer_t *t = lv_timer_create(rebuild_later_cb, 20, NULL);

    if (t != NULL)
    {
        lv_timer_set_repeat_count(t, 1);
    }
    else
    {
        list_rebuild();
    }
}

static void card_hide_all(void)
{
    if (g_list_card != NULL)
    {
        lv_obj_set_hidden(g_list_card, true);
    }
    if (g_deck_card != NULL)
    {
        lv_obj_set_hidden(g_deck_card, true);
    }
}

/* 右上角的小按钮（关闭 / 返回）。 */
static lv_obj_t *card_button(lv_obj_t *card, const char *text,
                             lv_event_cb_t cb)
{
    return sys_ui_button(card, text, CARD_W - 96, 12, 76, 34, C_BACK, C_TEXT,
                         cb, NULL);
}

/*----------------------------------------------------------------------------
 * 一级页面编辑器
 *--------------------------------------------------------------------------*/
static void deck_row_icon(lv_obj_t *row, const sys_deck_cand_t *c)
{
    /* 小程序用它自己的 res/logo.png，内置 C 应用页用彩色圆盘 + 字形。 */
    if (strncmp(c->key, "js:", 3) == 0)
    {
        char logo[SYS_APP_LOGO_MAX];

        if (sys_apps_logo(c->key + 3, logo, sizeof(logo)))
        {
            sys_ui_image(row, logo, 6, 6, 32, 32, 10);
            return;
        }
    }

    {
        lv_obj_t *disc = sys_ui_panel(row, 6, 6, 32, 32,
                                      c->color != 0 ? c->color : C_DOT, 16);
        lv_obj_t *glyph = sys_ui_label(disc,
                                       (c->icon[0] != '\0') ? c->icon : "?",
                                       &lv_font_sys_16, 0xffffffffu);

        lv_obj_set_clickable(disc, false);   /* 由整行接收点击 */
        lv_obj_center(glyph);
    }
}

/* 点行：在一级页面里加上 / 去掉它。 */
static void cb_row_toggle(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);

    if (sys_ui_click_blocked() || idx < 0 || idx >= g_cand_count)
    {
        return;
    }
    if (g_cands[idx].in_deck)
    {
        if (sys_deck_del(g_cands[idx].key) == 0)
        {
            char msg[64];

            snprintf(msg, sizeof(msg), "已移除 %s", g_cands[idx].name);
            sys_ui_toast(msg);
            defer_rebuild();
        }
    }
    else
    {
        if (sys_deck_add(g_cands[idx].key) > 0)
        {
            char msg[64];

            snprintf(msg, sizeof(msg), "已添加 %s", g_cands[idx].name);
            sys_ui_toast(msg);
            defer_rebuild();
        }
        else
        {
            sys_ui_toast("放不下了");
        }
    }
}

/* 点 上 / 下：只调顺序，主界面永远在第一页。 */
static void cb_row_move(lv_event_t *e)
{
    int          idx  = (int)(intptr_t)lv_event_get_user_data(e);
    lv_obj_t    *btn  = lv_event_get_current_target(e);
    const char  *dir  = (const char *)lv_obj_get_user_data(btn);   /* "上"/"下" */
    int          step = (dir != NULL && strcmp(dir, "上") == 0) ? -1 : 1;
    int          from;
    int          to;

    if (sys_ui_click_blocked() || idx < 0 || idx >= g_cand_count)
    {
        return;
    }
    from = g_cands[idx].deck_index;
    if (from < 1)
    {
        return;
    }
    to = from + step;
    if (to < 1 || to >= sys_deck_count())
    {
        return;                 /* 已经在头 / 尾 */
    }
    if (sys_deck_move(from, to) == 0)
    {
        sys_ui_toast("顺序已调整");
        defer_rebuild();
    }
}

static void deck_list_rebuild(void)
{
    int i;

    if (g_deck_list == NULL)
    {
        return;
    }
    lv_obj_clean(g_deck_list);

    g_cand_count = sys_deck_candidates(g_cands, CAND_MAX);

    for (i = 0; i < g_cand_count; i++)
    {
        const sys_deck_cand_t *c = &g_cands[i];
        lv_obj_t *row = sys_ui_panel(g_deck_list, 0, 0, ROW_W, ROW_H,
                                     c->in_deck ? 0x24406eu : C_CARD, 12);
        lv_obj_t *name;
        int bound;

        deck_row_icon(row, c);

        name = sys_ui_label(row, c->name, &lv_font_sys_16, C_TEXT);
        lv_obj_set_pos(name, 48, 12);
        lv_obj_set_width(name, 140);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);

        if (!c->resident)
        {
            /* 阻塞式脚本当不了活页：置灰并说明原因。 */
            lv_obj_t *t = sys_ui_label(row, "不支持", &lv_font_sys_16, C_MUTED);

            lv_obj_align(t, LV_ALIGN_RIGHT_MID, -12, 0);
            continue;
        }

        lv_obj_add_event_cb(row, cb_row_toggle, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);

        if (!c->in_deck)
        {
            lv_obj_t *plus = sys_ui_label(row, "+", &lv_font_sys_22, C_ACCENT);

            lv_obj_align(plus, LV_ALIGN_RIGHT_MID, -14, 0);
            lv_obj_set_clickable(plus, false);
            continue;
        }

        /* 已在一级页面里：右边给它 上 / 下 两个按钮。 */
        bound = c->deck_index;
        {
            lv_obj_t *up   = sys_ui_button(row, "上", ROW_W - 76, 8, 30, 28,
                                           C_BACK, C_TEXT, cb_row_move,
                                           (void *)(intptr_t)i);
            lv_obj_t *down = sys_ui_button(row, "下", ROW_W - 42, 8, 30, 28,
                                           C_BACK, C_TEXT, cb_row_move,
                                           (void *)(intptr_t)i);

            lv_obj_set_user_data(up, (void *)"上");
            lv_obj_set_user_data(down, (void *)"下");
            if (bound <= 1)
            {
                lv_obj_set_style_bg_opa(up, LV_OPA_30, 0);      /* 第一个 */
            }
            if (bound >= sys_deck_count() - 1)
            {
                lv_obj_set_style_bg_opa(down, LV_OPA_30, 0);    /* 最后一个 */
            }
        }
    }

    /* 一个候选都没有时给个提示，免得空卡看起来像坏了。 */
    if (g_cand_count == 0)
    {
        lv_obj_t *t = sys_ui_text(g_deck_list, "没有可以添加的应用",
                                  &lv_font_sys_16, C_MUTED, 0, 0);

        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 40);
    }
}

/* 「一级页面」编辑器的行重建（对外名字）。 */
static void list_rebuild(void)
{
    deck_list_rebuild();
}

static void cb_deck_back(lv_event_t *e)
{
    (void)e;
    if (sys_ui_click_blocked())
    {
        return;
    }
    lv_obj_set_hidden(g_deck_card, true);
    lv_obj_set_hidden(g_list_card, false);
}

static void cb_open_deck(lv_event_t *e)
{
    (void)e;
    if (sys_ui_click_blocked())
    {
        return;
    }
    lv_obj_set_hidden(g_list_card, true);
    lv_obj_set_hidden(g_deck_card, false);
    deck_list_rebuild();
}

/*----------------------------------------------------------------------------
 * 设置列表
 *--------------------------------------------------------------------------*/
static void cb_about(lv_event_t *e)
{
    const sys_framework_config_t *cfg = sys_framework_config();

    (void)e;
    if (sys_ui_click_blocked())
    {
        return;
    }
    sys_ui_toast((cfg != NULL && cfg->title != NULL) ? cfg->title
                                                     : "wsnOS");
}

static void cb_settings_close(lv_event_t *e)
{
    (void)e;
    if (sys_ui_click_blocked())
    {
        return;
    }
    card_hide_all();
}

static void card_row(lv_obj_t *card, int32_t y, const char *title,
                     const char *value, lv_event_cb_t cb)
{
    lv_obj_t *row = sys_ui_panel(card, 12, y, ROW_W, 56, C_CARD, 14);
    lv_obj_t *t   = sys_ui_label(row, title, &lv_font_sys_16, C_TEXT);

    lv_obj_set_pos(t, 16, 18);

    if (value != NULL)
    {
        lv_obj_t *v = sys_ui_label(row, value, &lv_font_sys_16, C_MUTED);

        lv_obj_align(v, LV_ALIGN_RIGHT_MID, -34, 0);
        lv_obj_set_width(v, 150);
        lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
    }

    {
        lv_obj_t *arrow = sys_ui_label(row, ">", &lv_font_sys_22, C_MUTED);

        lv_obj_align(arrow, LV_ALIGN_RIGHT_MID, -12, 0);
        lv_obj_set_clickable(arrow, false);
    }

    if (cb != NULL)
    {
        lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, NULL);
    }
}

static void build_cards(lv_obj_t *root)
{
    /*** 设置列表 ***/
    g_list_card = sys_ui_panel(root, CARD_X, CARD_Y, CARD_W, CARD_H,
                               C_CARD_HI, 20);
    sys_ui_text(g_list_card, "设置", &lv_font_sys_22, C_TEXT, 20, 14);
    card_button(g_list_card, "关闭", cb_settings_close);

    card_row(g_list_card, 64, "一级页面", NULL, cb_open_deck);
    card_row(g_list_card, 128, "关于", "版本 1.0", cb_about);

    {
        lv_obj_t *t = sys_ui_text(g_list_card, "上滑收起控制中心",
                                  &lv_font_sys_16, C_MUTED, 0, 0);

        lv_obj_align(t, LV_ALIGN_BOTTOM_MID, 0, -18);
    }

    /*** 一级页面编辑器 ***/
    g_deck_card = sys_ui_panel(root, CARD_X, CARD_Y, CARD_W, CARD_H,
                               C_CARD_HI, 20);
    sys_ui_text(g_deck_card, "一级页面", &lv_font_sys_22, C_TEXT, 20, 14);
    card_button(g_deck_card, "返回", cb_deck_back);

    /* 第一行固定是主界面：框架保证它在链表第一个，不可删不可移。 */
    {
        lv_obj_t *row = sys_ui_panel(g_deck_card, 12, 58, ROW_W, 44,
                                     0x24406eu, 12);
        lv_obj_t *t   = sys_ui_label(row, "主界面", &lv_font_sys_16, C_TEXT);
        lv_obj_t *fix = sys_ui_label(row, "固定第一页", &lv_font_sys_16,
                                     C_MUTED);

        lv_obj_set_pos(t, 14, 12);
        lv_obj_align(fix, LV_ALIGN_RIGHT_MID, -14, 0);
    }

    /* 候选行容器：纵向滚动，放不下时自己滚。 */
    g_deck_list = lv_obj_create(g_deck_card);
    lv_obj_remove_style_all(g_deck_list);
    lv_obj_set_pos(g_deck_list, LIST_X, LIST_Y);
    lv_obj_set_size(g_deck_list, LIST_W, LIST_H);
    lv_obj_set_style_bg_opa(g_deck_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(g_deck_list, 0, 0);
    lv_obj_set_style_pad_row(g_deck_list, 8, 0);
    lv_obj_set_flex_flow(g_deck_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(g_deck_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(g_deck_list, LV_DIR_VER);

    {
        lv_obj_t *t = sys_ui_text(g_deck_card, "点一行添加 / 移除",
                                  &lv_font_sys_16, C_MUTED, 0, 0);

        lv_obj_align(t, LV_ALIGN_BOTTOM_MID, 0, -18);
    }

    card_hide_all();
}

/*----------------------------------------------------------------------------
 * 对外
 *--------------------------------------------------------------------------*/
void watch_settings_open(void)
{
    if (g_root == NULL)
    {
        return;
    }
    if (g_list_card == NULL)
    {
        build_cards(g_root);
    }
    if (g_list_card == NULL)
    {
        return;
    }
    card_hide_all();
    lv_obj_set_hidden(g_list_card, false);
    lv_obj_move_foreground(g_list_card);
    lv_obj_move_foreground(g_deck_card);
}

void watch_settings_close(void)
{
    card_hide_all();
}

/** 控制中心页面建好之后把卡片挂上去（由 control_center.c 调用）。 */
void watch_settings_attach(lv_obj_t *root)
{
    g_root = root;
}

#endif /* CONFIG_LVGL && CONFIG_JS */
