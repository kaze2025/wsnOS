/**
 * @file sys_overlay.c
 * 浮层：Toast 与「结束应用 / 隐藏后台」对话框（见 sys_overlay.h）。
 *
 * 两者都挂在 `lv_layer_top()` 上：它会画在活动屏幕的一切之上，所以不管
 * 底下是主界面、一级页面还是全屏应用，浮层都在正确的位置。
 *
 * 只用框架的公共控件工具与调色板（sys_interface.h），因此这一层对"下面是
 * 谁"一无所知；框架在换页 / 进应用时调用 clear 把它们收起来。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_overlay.h"

#include "sys_interface.h"
#include "sys_framework.h"      /* sys_panel_round() */

#include "sys_fonts.h"          /* lvgl.h + lv_font_sys_16 / _22 */

#include "sys_os_hal.h"

#define OVERLAY_TOAST_MS    2500

static lv_obj_t   *g_toast;
static lv_timer_t *g_toast_timer;

static lv_obj_t   *g_ask;
static void      (*g_ask_exit)(void);
static void      (*g_ask_bg)(void);

/*----------------------------------------------------------------------------
 * Toast
 *--------------------------------------------------------------------------*/
void sys_overlay_toast_clear(void)
{
    if (g_toast_timer != NULL)
    {
        lv_timer_delete(g_toast_timer);
        g_toast_timer = NULL;
    }
    if (g_toast != NULL)
    {
        lv_obj_delete(g_toast);
        g_toast = NULL;
    }
}

static void toast_timer_cb(lv_timer_t *timer)
{
    lv_obj_t *obj = (lv_obj_t *)lv_timer_get_user_data(timer);

    g_toast_timer = NULL;
    g_toast = NULL;
    if (obj != NULL)
    {
        lv_obj_delete(obj);
    }
}

void sys_overlay_toast(const char *text)
{
    lv_obj_t *lbl;

    if (text == NULL || text[0] == '\0')
    {
        return;
    }

    sys_overlay_toast_clear();

    g_toast = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_toast);
    lv_obj_set_size(g_toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(g_toast, lv_color_hex(SYS_UI_COL_CARD_HI), 0);
    lv_obj_set_style_bg_opa(g_toast, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_toast, 22, 0);
    lv_obj_set_style_pad_hor(g_toast, 24, 0);
    lv_obj_set_style_pad_ver(g_toast, 10, 0);
    lv_obj_set_scrollable(g_toast, false);
    lv_obj_set_clickable(g_toast, false);     /* never eat a click */
    lv_obj_align(g_toast, LV_ALIGN_TOP_MID, 0, 96);

    lbl = sys_ui_label(g_toast, text, &lv_font_sys_16, SYS_UI_COL_TEXT);
    lv_obj_center(lbl);

    g_toast_timer = lv_timer_create(toast_timer_cb, OVERLAY_TOAST_MS, g_toast);
    lv_timer_set_repeat_count(g_toast_timer, 1);
}

/*----------------------------------------------------------------------------
 * 「结束应用 / 隐藏后台」对话框
 *--------------------------------------------------------------------------*/
void sys_overlay_ask_close(void)
{
    if (g_ask != NULL)
    {
        lv_obj_delete(g_ask);
        g_ask = NULL;
    }
    g_ask_exit = NULL;
    g_ask_bg   = NULL;
}

static void ask_answer(void (*action)(void))
{
    if (g_ask != NULL)
    {
        lv_obj_add_flag(g_ask, LV_OBJ_FLAG_HIDDEN);   /* 见下 */
    }
    if (action != NULL)
    {
        action();
    }
}

static void cb_ask_exit(lv_event_t *e)
{
    (void)e;

    if (sys_ui_click_blocked())
    {
        return;
    }
    ask_answer(g_ask_exit);
}

static void cb_ask_bg(lv_event_t *e)
{
    (void)e;

    if (sys_ui_click_blocked())
    {
        return;
    }
    ask_answer(g_ask_bg);
}

static void cb_ask_cancel(lv_event_t *e)
{
    (void)e;

    if (sys_ui_click_blocked())
    {
        return;
    }
    if (g_ask != NULL)
    {
        lv_obj_add_flag(g_ask, LV_OBJ_FLAG_HIDDEN);   /* 保持应用运行 */
    }
}

void sys_overlay_ask(const char *title, void (*on_exit)(void),
                     void (*on_background)(void))
{
    int32_t    w     = sys_ui_panel_w();
    int32_t    h     = sys_ui_panel_h();
    lv_obj_t  *scrim;
    lv_obj_t  *panel;

    sys_overlay_ask_close();

    g_ask_exit = on_exit;
    g_ask_bg   = on_background;

    scrim = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(scrim);
    lv_obj_set_pos(scrim, 0, 0);
    lv_obj_set_size(scrim, w, h);
    lv_obj_set_style_bg_color(scrim, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scrim, LV_OPA_70, 0);
    lv_obj_set_style_radius(scrim, sys_ui_panel_radius(), 0);
    lv_obj_set_style_clip_corner(scrim, sys_panel_round() != 0, 0);
    lv_obj_set_style_text_font(scrim, &lv_font_sys_16, 0);
    lv_obj_set_scrollable(scrim, false);
    lv_obj_add_flag(scrim, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_event_cb(scrim, cb_ask_cancel, LV_EVENT_CLICKED, NULL);

    /* 窄到适合圆屏标题栏开始的位置。 */
    panel = sys_ui_panel(scrim, 93, 110, 280, 250, SYS_UI_COL_CARD_HI, 26);
    /* 面板可点击，所以它内部的轻点不会传到遮罩并取消对话框。 */

    {
        lv_obj_t *t = sys_ui_text(panel, (title != NULL) ? title : "",
                                  &lv_font_sys_22, SYS_UI_COL_TEXT, 0, 0);

        lv_obj_set_width(t, 240);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 18);
    }

    {
        lv_obj_t *t = sys_ui_text(panel, "结束应用会停止所有功能",
                                  &lv_font_sys_16, SYS_UI_COL_MUTED, 0, 0);

        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 58);
    }

    sys_ui_button(panel, "隐藏后台", 20, 96, 240, 52, SYS_UI_COL_ACCENT,
                  0xffffffffu, cb_ask_bg, NULL);
    sys_ui_button(panel, "结束应用", 20, 158, 240, 52, SYS_UI_COL_BACK,
                  0xff9aa8u, cb_ask_exit, NULL);

    {
        lv_obj_t *t = sys_ui_text(panel, "点击空白处取消", &lv_font_sys_16,
                                  SYS_UI_COL_MUTED, 0, 0);

        lv_obj_align(t, LV_ALIGN_BOTTOM_MID, 0, -14);
    }

    g_ask = scrim;
    lv_obj_move_foreground(scrim);
}

#endif /* CONFIG_LVGL && CONFIG_JS */
