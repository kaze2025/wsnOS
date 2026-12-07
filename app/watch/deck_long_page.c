/**
 * @file deck_long_page.c
 * 手表内置的 C 一级页面：长页。
 *
 * 和 deck_apps.c 的计时器同一层东西（sys_deck_app_t）。这一页不是列表，
 * 就是一张比屏幕高得多的"文章页"：标题、段落、色块卡片排在同一条长页上。
 * 它演示三条输入路径：
 *
 *   手指拖动      LVGL 的滚动容器自己跟手，松手带惯性、慢慢停（默认配置，
 *                 不需要任何代码）；
 *   表冠          .encoder 里调用 sys_ui_encoder_scroll()：有界（到顶 / 底
 *                 停住，不会滚出内容留下空白）+ 缓停动画；
 *   步进配置      LP_STEP / LP_REVERSE 是这一页自己的选择 —— 一格滚多少
 *                 像素、正转是往下还是往上。每个列表 / 长页各选各的。
 *
 * 表冠转动被本页消费（返回 0），不会交给框架去翻一级界面。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"

#include "watch_deck.h"

#include "wsn_api.h"

#include <stdint.h>

#define C_TEXT      SYS_UI_COL_TEXT
#define C_MUTED     SYS_UI_COL_MUTED
#define C_CARD      SYS_UI_COL_CARD
#define C_CARD_HI   SYS_UI_COL_CARD_HI

/* 这个页面的表冠配置：一格滚多少像素、方向正反。 */
#define LP_STEP     120     /* 步进速度：一格 120 px */
#define LP_REVERSE  0       /* 0 = 正转往下滚；1 = 反向（正转往上滚） */

static lv_obj_t *g_scroll;

/* 表冠：把转动按本页配置交给框架的步进接口。 */
static int lp_encoder(int type, int32_t delta, uint32_t held_ms)
{
    (void)held_ms;

    if (type != SYS_ENCODER_ROTATE)
    {
        return 1;               /* 单击 / 长按本页不用，交还框架 */
    }
    if (delta != 0)
    {
        (void)sys_ui_encoder_scroll(g_scroll, delta, LP_STEP, LP_REVERSE);
    }
    return 0;                   /* 转动归本页 */
}

/* 一张卡片：标题 + 一段会换行的正文。 */
static void lp_card(lv_obj_t *parent, int32_t y, int32_t h, uint32_t color,
                    const char *title, const char *body)
{
    lv_obj_t *card = sys_ui_panel(parent, 0, y, 340, h, color, 18);
    lv_obj_t *t    = sys_ui_label(card, title, &lv_font_sys_22, C_TEXT);
    lv_obj_t *b    = sys_ui_label(card, body, &lv_font_sys_16, C_MUTED);

    lv_obj_set_pos(t, 18, 14);
    lv_obj_set_pos(b, 18, 54);
    lv_obj_set_width(b, 304);
    lv_label_set_long_mode(b, LV_LABEL_LONG_MODE_WRAP);
}

static void lp_build(lv_obj_t *page)
{
    lv_obj_t *lbl;
    lv_obj_t *hero;
    lv_obj_t *strip;

    /* 旧对象可能已经被框架清掉了：句柄一律重新赋值。 */
    g_scroll = NULL;

    lbl = sys_ui_text(page, "长页 · C", &lv_font_sys_22, C_TEXT, 0, 0);
    lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, 56);

    lbl = sys_ui_text(page, "拖动滚动 · 表冠步进", &lv_font_sys_16, C_MUTED,
                      0, 0);
    lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, 86);

    /* 滚动容器：内容比它高得多，LVGL 自己跟手、松手带惯性。 */
    g_scroll = lv_obj_create(page);
    lv_obj_remove_style_all(g_scroll);
    lv_obj_set_pos(g_scroll, 63, 112);
    lv_obj_set_size(g_scroll, 340, 292);
    lv_obj_set_style_pad_all(g_scroll, 0, 0);
    lv_obj_set_style_bg_opa(g_scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_scroll, 0, 0);
    lv_obj_set_scroll_dir(g_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(g_scroll, true);

    /* 头图：一整块渐变，长页的"封面"。 */
    hero = sys_ui_panel(g_scroll, 0, 0, 340, 230, 0x1a2a4a, 22);
    lv_obj_set_style_bg_grad_color(hero, lv_color_hex(0x2f5f9e), 0);
    lv_obj_set_style_bg_grad_dir(hero, LV_GRAD_DIR_VER, 0);

    lbl = sys_ui_label(hero, "长页", &lv_font_sys_22, C_TEXT);
    lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, 22, 104);

    lbl = sys_ui_label(hero, "一整页内容 · 上下滚动", &lv_font_sys_16,
                       0xcddcffu);
    lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, 22, 140);

    lp_card(g_scroll, 246, 176, C_CARD, "关于这一页",
            "这不是列表，而是一整页内容：标题、段落、色块都排在同一条长页上。"
            "手指拖动它，松手后会带着惯性慢慢停下。");

    lp_card(g_scroll, 438, 176, C_CARD_HI, "表冠怎么用",
            "滚轮转一格，页面就前进一格的距离。步进速度由页面自己定（这里 "
            "120 像素），滚到顶或底会停住，不会出现空白。");

    /* 一条色带，长页滚动时给个明显的参照。 */
    strip = sys_ui_panel(g_scroll, 0, 630, 340, 110, 0x1d3a2eu, 22);
    lv_obj_set_style_bg_grad_color(strip, lv_color_hex(0x2f7a56), 0);
    lv_obj_set_style_bg_grad_dir(strip, LV_GRAD_DIR_HOR, 0);

    lbl = sys_ui_label(strip, "步进速度 · 方向都可以改", &lv_font_sys_16,
                       C_TEXT);
    lv_obj_center(lbl);

    lp_card(g_scroll, 756, 176, C_CARD, "方向可以反过来",
            "把 reverse 参数设成 1，正转就变成往上滚。每个列表和长页各选"
            "各的。");

    lbl = sys_ui_label(g_scroll, "到底了 · 反向再转回去", &lv_font_sys_16,
                       C_MUTED);
    lv_obj_set_pos(lbl, 18, 950);
}

const sys_deck_app_t watch_deck_long_page =
{
    .id      = "longpage",
    .name    = "长页",
    .icon    = "长",
    .color   = SYS_UI_COL_GREEN,

    .build   = lp_build,
    .show    = NULL,
    .hide    = NULL,
    .tick    = NULL,
    .encoder = lp_encoder,
};

#endif /* CONFIG_LVGL */
