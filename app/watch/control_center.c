/**
 * @file control_center.c
 * 控制中心 - 从顶部边缘滑入的页面（SYS_PAGE_EDGE_TOP）。
 *
 * 属于手表产品，不属于 sys_framework：六个开关、亮度滑块（以及它驱动的
 * 变暗层）、手电筒、一排隐藏应用以及一个时钟。
 *
 * 页面用框架的控件包（sys_interface.h）绘制，并通过 sys_page_t 接入框架：
 * 亮度滑块是必须跟着手指走的控件，因此它用 sys_ui_on_touch() 注册自己的
 * 触摸回调（返回 0 = 这一下归我）。其余都是普通的 LVGL。
 *
 * 变暗层和手电筒的白色层位于 lv_layer_top() 上：它们必须覆盖下面的
 * 任何内容（主界面、某个应用），而不仅仅是本页面。它们随页面只创建一次，
 * 并在手表运行期间一直存在。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"      /* 框架：页面、控件包、会话 */

#include "watch_settings.h"

#include "wsn_api.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* 框架调色板（sys_interface.h）。 */
#define C_BG_TOP        SYS_UI_COL_BG_TOP
#define C_BG_BOT        SYS_UI_COL_BG_BOT
#define C_CARD          0xffffffffu   /* 浅色材质：白卡片 */
#define C_CARD_HI       0xe8ecf3u
#define C_TEXT          0x14171cu
#define C_MUTED         0x5d6470u
#define C_CARD_OPA      170            /* 卡片的不透明度（0..255）：也透一点 */
#define C_ACCENT        SYS_UI_COL_ACCENT
#define C_GREEN         SYS_UI_COL_GREEN
#define C_BACK          SYS_UI_COL_BACK
#define C_TRACK         0xc6cbd3u
#define C_DOT           SYS_UI_COL_DOT

#define SYS_BG_CHIP       46          /* chip 边长，px */
#define SYS_BG_CHIP_GAP   12          /* chip 之间的间距，px */

/* 前五个是开关，第六个是「找手机」，最后一个是「设置」入口。 */
#define TILE_COUNT        7
#define BRIGHT_MIN        20          /* 面板永不调暗到全黑 */
#define BRIGHT_MAX        100

/*----------------------------------------------------------------------------
 * 状态
 *--------------------------------------------------------------------------*/
static lv_obj_t *g_dim;                 /* 黑色遮罩：亮度                  */
static lv_obj_t *g_torch;               /* 白色图层：手电筒                */
static int       g_brightness = 85;
static int       g_torch_on;

static lv_obj_t *g_cc_time;
static lv_obj_t *g_cc_slider;
static lv_obj_t *g_cc_bright_lbl;
static lv_obj_t *g_cc_tile[TILE_COUNT];
static int       g_cc_dnd;
static int       g_cc_airplane;
static int       g_cc_bt = 1;
static int       g_cc_mute;

static lv_obj_t *g_bg_row;
static uint32_t  g_bg_sig;

/*----------------------------------------------------------------------------
 * 磁贴
 *--------------------------------------------------------------------------*/
static void cc_tile_style(int i)
{
    int active = 0;

    switch (i)
    {
        case 0: active = g_cc_dnd;        break;
        case 1: active = g_torch_on;      break;
        case 2: active = g_cc_airplane;   break;
        case 3: active = g_cc_bt;         break;
        case 4: active = g_cc_mute;       break;
        default: break;
    }

    if (g_cc_tile[i] != NULL)
    {
        /* 浅色材质上的"开启"态：淡蓝填充 + 强调色描边（深色填充会让
         * 深色文字读不出来）。 */
        lv_obj_set_style_bg_color(g_cc_tile[i],
                                  lv_color_hex(active ? 0xdbe6ffu : C_CARD), 0);
        lv_obj_set_style_border_width(g_cc_tile[i], active ? 1 : 0, 0);
        lv_obj_set_style_border_color(g_cc_tile[i], lv_color_hex(C_ACCENT), 0);
    }
}

static void torch_set(int on)
{
    g_torch_on = on;
    if (g_torch == NULL)
    {
        return;
    }
    if (on)
    {
        lv_obj_set_hidden(g_torch, false);
        lv_obj_move_foreground(g_torch);
    }
    else
    {
        lv_obj_set_hidden(g_torch, true);
    }
    cc_tile_style(1);
}

static void cb_torch_off(lv_event_t *e)
{
    (void)e;
    torch_set(0);
}

static void cb_cc_item(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);

    if (sys_ui_click_blocked())
    {
        return;
    }

    switch (idx)
    {
        case 0:
            g_cc_dnd = !g_cc_dnd;
            sys_ui_toast(g_cc_dnd ? "勿扰模式已开启" : "勿扰模式已关闭");
            break;
        case 1:
            torch_set(1);
            break;
        case 2:
            g_cc_airplane = !g_cc_airplane;
            sys_ui_toast(g_cc_airplane ? "飞行模式已开启" : "飞行模式已关闭");
            break;
        case 3:
            g_cc_bt = !g_cc_bt;
            sys_ui_toast(g_cc_bt ? "蓝牙已连接" : "蓝牙已断开");
            break;
        case 4:
            g_cc_mute = !g_cc_mute;
            sys_ui_toast(g_cc_mute ? "已静音" : "已取消静音");
            break;
        case 5:
            sys_ui_toast("正在查找手机…");
            break;
        case 6:
            /* 「设置」不是开关，只是另一个入口：点开是一张设置列表卡。 */
            watch_settings_open();
            return;
        default:
            break;
    }

    cc_tile_style(idx);
}

/*----------------------------------------------------------------------------
 * 亮度
 *--------------------------------------------------------------------------*/
static void bright_apply(int percent)
{
    char buf[16];

    if (percent < BRIGHT_MIN)
    {
        percent = BRIGHT_MIN;
    }
    if (percent > BRIGHT_MAX)
    {
        percent = BRIGHT_MAX;
    }
    g_brightness = percent;

    if (g_dim != NULL)
    {
        /* 20 % 的面板已经非常暗，100 % 则完全不影响主界面。 */
        lv_opa_t opa = (lv_opa_t)((BRIGHT_MAX - g_brightness) * 2);

        lv_obj_set_style_bg_opa(g_dim, opa, 0);
    }
    if (g_cc_slider != NULL)
    {
        lv_slider_set_value(g_cc_slider, g_brightness, LV_ANIM_OFF);
    }
    if (g_cc_bright_lbl != NULL)
    {
        snprintf(buf, sizeof(buf), "%d%%", g_brightness);
        sys_ui_set_text(g_cc_bright_lbl, buf);
    }
}

/* 滑块仅用于显示：否则 LVGL 会把旋钮跳到手指落下的位置，并在松开时
 * 反复重新应用该值，从而吞掉从滑轨上开始的向上滑动。按下 / 拖动改由
 * 触摸回调驱动（sys_ui_on_touch → cc_bright_touch）。 */
static void bright_set_from_x(int32_t x)
{
    lv_area_t a;
    int32_t   v;

    if (g_cc_slider == NULL)
    {
        return;
    }
    lv_obj_get_coords(g_cc_slider, &a);
    if (a.x2 <= a.x1)
    {
        return;
    }
    v = BRIGHT_MIN +
        ((x - a.x1) * (BRIGHT_MAX - BRIGHT_MIN)) / (a.x2 - a.x1);
    bright_apply((int)v);
}

/*----------------------------------------------------------------------------
 * 隐藏应用
 *--------------------------------------------------------------------------*/
/* 这一行所显示内容的签名：会话的顺序以及每个会话是否仍在播放。只有
 * 签名变化时才重建该行，这样自行结束的隐藏片段就能去掉其绿点，而不会
 * 每个 tick 都重置整行（以及用户在其中的滚动位置）。 */
static uint32_t bg_sessions_sig(void)
{
    uint32_t h = 2166136261u;
    int      i;
    int      n = sys_sessions_count();

    h = (h ^ (uint32_t)n) * 16777619u;
    for (i = 0; i < n; i++)
    {
        const sys_bg_session_t *s = sys_sessions_at(i);
        const char             *p;

        if (s == NULL)
        {
            break;
        }
        for (p = s->path; *p != '\0'; p++)
        {
            h = (h ^ (uint32_t)(unsigned char)*p) * 16777619u;
        }
        h = (h ^ (uint32_t)(s->playing ? 1u : 0u)) * 16777619u;
        h = (h ^ (uint32_t)(s->media ? 2u : 0u)) * 16777619u;
    }
    return h;
}

static void cb_bg_chip(lv_event_t *e)
{
    int                     idx = (int)(intptr_t)lv_event_get_user_data(e);
    const sys_bg_session_t *s;
    char                    path[128];

    if (sys_ui_click_blocked())
    {
        return;
    }
    s = sys_sessions_at(idx);
    if (s == NULL)
    {
        return;     /* 手指下方的列表已发生变化 */
    }
    memcpy(path, s->path, sizeof(path) - 1);
    path[sizeof(path) - 1] = '\0';

    /* 框架收起本页面，并以该应用隐藏前发布的状态把它带回
     * （sys.background() / sys.resume()）。 */
    sys_ui_open_app_path(path);
}

static void chips_rebuild(void)
{
    int i;
    int count;

    if (g_bg_row == NULL)
    {
        return;
    }

    lv_obj_clean(g_bg_row);

    count = sys_sessions_count();
    for (i = 0; i < count; i++)
    {
        const sys_bg_session_t *s = sys_sessions_at(i);
        char      logo[SYS_APP_LOGO_MAX];
        lv_obj_t *chip;
        lv_obj_t *glyph;

        if (s == NULL)
        {
            break;
        }

        /* 图标和应用列表里是同一张（那个应用的 res/logo.png）；没有 logo
         * 的应用退回彩色圆盘 + 字形。 */
        if (sys_apps_logo(s->path, logo, sizeof(logo)))
        {
            chip = sys_ui_panel(g_bg_row, 0, 0, SYS_BG_CHIP, SYS_BG_CHIP,
                                C_CARD, 12);
            lv_obj_set_style_bg_opa(chip, C_CARD_OPA, 0);
            sys_ui_image(chip, logo, 3, 3, SYS_BG_CHIP - 6, SYS_BG_CHIP - 6,
                         10);
        }
        else
        {
            chip = sys_ui_panel(g_bg_row, 0, 0, SYS_BG_CHIP, SYS_BG_CHIP,
                                s->color, SYS_BG_CHIP / 2);
            glyph = sys_ui_label(chip, s->icon, &lv_font_sys_16, 0xffffffffu);
            lv_obj_center(glyph);
            lv_obj_set_clickable(glyph, false); /* 由 chip 接收点击 */
        }

        if (s->playing)
        {
            /* 圆点表示“这个应用当前占用扬声器”：音频被前台应用
             * 抢走的 chip 仍保留其占位，但在重新排到队首之前
             * 不再显示圆点。 */
            lv_obj_t *dot = sys_ui_panel(chip, 34, 34, 10, 10, C_GREEN, 5);

            lv_obj_set_clickable(dot, false);
        }

        lv_obj_add_event_cb(chip, cb_bg_chip, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
    }

    /* 一两个 chip 贴在圆形面板左侧显得很空荡：放得下时让它们居中，
     * 一旦整行需要滚动就退回 START。（在 LVGL 中，溢出的居中 flex 行
     * 会把靠前的项推到负坐标，因此这两种情况不能共用一个设置。） */
    {
        lv_coord_t content = lv_obj_get_content_width(g_bg_row);
        lv_coord_t need    = (count > 0)
                             ? (lv_coord_t)(count * SYS_BG_CHIP +
                                            (count - 1) * SYS_BG_CHIP_GAP)
                             : 0;

        lv_obj_set_flex_align(g_bg_row,
                              (need > content) ? LV_FLEX_ALIGN_START
                                               : LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        if (need <= content)
        {
            lv_obj_scroll_to_x(g_bg_row, 0, LV_ANIM_OFF);
        }
    }

    g_bg_sig = bg_sessions_sig();
}

/*----------------------------------------------------------------------------
 * 页面
 *--------------------------------------------------------------------------*/
/* 亮度条的触摸区：滑轨只有 10 px 高，盖一块手指大小的透明面板接触摸。
 * 它用 sys_ui_on_touch() 注册自己的触摸回调并返回 0（"归我"）—— 触摸从
 * 这里开始就不再往上冒泡，框架不会翻页，控制中心也不会被拉回去。 */
static lv_obj_t *g_cc_bright_hit;

static int cc_bright_touch(lv_obj_t *obj, int ev, int32_t x, int32_t y)
{
    (void)obj;
    (void)y;

    if (ev == SYS_TOUCH_PRESS || ev == SYS_TOUCH_MOVE)
    {
        bright_set_from_x(x);
    }
    return 0;                   /* 到了我这儿为止 */
}

static void cc_build(lv_obj_t *root)
{
    static const char *const icons[TILE_COUNT] = { "勿", "灯", "飞", "蓝",
                                                   "静", "找", "设" };
    static const char *const names[TILE_COUNT] = { "勿扰模式", "手电筒",
                                                   "飞行模式", "蓝牙",
                                                   "静音", "找手机", "设置" };
    int i;

    /* 使用框架惯用的深色渐变，而不是该槽位初始的纯黑。 */
    sys_ui_style_glass(root);

    /* 亮度遮罩与手电筒，位于所有屏幕之上。两者都贴合主界面：
     * 变暗层是一个圆盘，因此调暗屏幕永远不会调暗其周围的白色区域。 */
    g_dim = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_dim);
    lv_obj_set_pos(g_dim, 0, 0);
    lv_obj_set_size(g_dim, sys_ui_panel_w(), sys_ui_panel_h());
    lv_obj_set_style_bg_color(g_dim, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_dim, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(g_dim, sys_ui_panel_radius(), 0);
    lv_obj_set_style_clip_corner(g_dim, sys_ui_panel_radius() != 0, 0);
    lv_obj_set_clickable(g_dim, false);
    lv_obj_set_ignore_layout(g_dim, true);

    /* 手电筒照亮整个面板，因此它把屏幕涂白。对象本身保持透明以露出
     * 圆盘，并接收再次关闭手电筒的点击。 */
    g_torch = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_torch);
    lv_obj_set_pos(g_torch, 0, 0);
    lv_obj_set_size(g_torch, sys_ui_panel_w(), sys_ui_panel_h());
    lv_obj_set_style_bg_opa(g_torch, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(g_torch, 0, 0);
    lv_obj_set_ignore_layout(g_torch, true);
    lv_obj_set_hidden(g_torch, true);
    lv_obj_add_event_cb(g_torch, cb_torch_off, LV_EVENT_CLICKED, NULL);
    {
        /* 白色圆盘，使点亮区域与面板一样是圆形。 */
        lv_obj_t *disc = sys_ui_panel(g_torch, 0, 0, sys_ui_panel_w(),
                                      sys_ui_panel_h(), 0xffffffu,
                                      sys_ui_panel_radius());

        lv_obj_center(disc);
        lv_obj_set_clickable(disc, false);
    }

    {
        lv_obj_t *t = sys_ui_text(root, "控制中心", &lv_font_sys_22, C_TEXT,
                                  0, 0);

        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 50);
    }
    g_cc_time = sys_ui_text(root, "09:41", &lv_font_sys_22, C_MUTED, 0, 0);
    lv_obj_align(g_cc_time, LV_ALIGN_TOP_RIGHT, -88, 50);

    for (i = 0; i < TILE_COUNT; i++)
    {
        /* 第一行四个磁贴，其余居中排在它们下面
         * （不完整的一行居中，与应用网格一致）。 */
        const int row = i / 4;
        const int per = (row == 0) ? 4 : (TILE_COUNT - 4);
        int32_t   x   = 77 + ((4 - per) / 2) * 80 + (i % 4) * 80;
        int32_t   y   = 104 + row * 80;
        lv_obj_t *tile = sys_ui_panel(root, x, y, 72, 72, C_CARD, 16);

        /* 卡片也透一点：背后的浅灰玻璃在卡片上也看得见。 */
        lv_obj_set_style_bg_opa(tile, C_CARD_OPA, 0);
        lv_obj_t *icon = sys_ui_panel(tile, 22, 6, 28, 28, C_DOT, 14);
        lv_obj_t *glyph = sys_ui_label(icon, icons[i], &lv_font_sys_16,
                                       0xffffffffu);
        lv_obj_t *name;

        lv_obj_set_clickable(icon, false);   /* 由磁贴接收点击 */
        lv_obj_center(glyph);
        name = sys_ui_label(tile, names[i], &lv_font_sys_16, C_TEXT);
        lv_obj_align(name, LV_ALIGN_TOP_MID, 0, 40);

        lv_obj_add_event_cb(tile, cb_cc_item, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
        g_cc_tile[i] = tile;
        cc_tile_style(i);
    }

    sys_ui_text(root, "亮度", &lv_font_sys_16, C_MUTED, 63, 258);
    g_cc_slider = lv_slider_create(root);
    lv_obj_set_pos(g_cc_slider, 63, 286);
    lv_obj_set_size(g_cc_slider, 340, 10);
    lv_slider_set_range(g_cc_slider, BRIGHT_MIN, BRIGHT_MAX);
    lv_obj_set_style_bg_color(g_cc_slider, lv_color_hex(C_TRACK), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_cc_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_cc_slider, lv_color_hex(C_ACCENT),
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_cc_slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_cc_slider, lv_color_hex(0xffffffu), LV_PART_KNOB);
    lv_obj_set_style_pad_all(g_cc_slider, 6, LV_PART_KNOB);
    lv_obj_set_clickable(g_cc_slider, false);

    g_cc_bright_hit = sys_ui_panel(root, 47, 266, 372, 50, 0x000000, 0);
    lv_obj_set_style_bg_opa(g_cc_bright_hit, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(g_cc_bright_hit, true);
    sys_ui_on_touch(g_cc_bright_hit, cc_bright_touch);

    g_cc_bright_lbl = sys_ui_text(root, "85%", &lv_font_sys_16, C_TEXT, 0, 0);
    lv_obj_align(g_cc_bright_lbl, LV_ALIGN_TOP_RIGHT, -70, 258);

    {
        lv_obj_t *t = sys_ui_text(root, "上滑收起控制中心", &lv_font_sys_16,
                                  C_MUTED, 0, 0);

        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 316);
    }

    /* 后台应用：一行，最近打开的在前，放不下时可横向拖动。后台没有
     * 内容时它是空的——而且不可见；由 chips_rebuild() 填充。 */
    g_bg_row = lv_obj_create(root);
    lv_obj_remove_style_all(g_bg_row);
    lv_obj_set_pos(g_bg_row, 60, 344);
    lv_obj_set_size(g_bg_row, 346, 52);
    lv_obj_set_style_bg_opa(g_bg_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(g_bg_row, 3, 0);
    lv_obj_set_style_pad_column(g_bg_row, SYS_BG_CHIP_GAP, 0);
    lv_obj_set_flex_flow(g_bg_row, LV_FLEX_FLOW_ROW);
    /* chips_rebuild() 会根据 chip 的数量在主轴的 CENTER 与 START 之间
     * 切换。 */
    lv_obj_set_flex_align(g_bg_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(g_bg_row, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(g_bg_row, LV_DIR_HOR);

    bright_apply(g_brightness);
    chips_rebuild();

    /* 设置卡片挂在本页根上，与其他内容一样跟随页面收起。 */
    watch_settings_attach(root);
}

/* 页面收起：手电筒与变暗层留在顶层（全局设置），但设置卡片属于页面。 */
static void cc_hide(void)
{
    watch_settings_close();
}

static void cc_show(void)
{
    sys_time_t now;
    char       buf[16];

    sys_time_now(&now);
    snprintf(buf, sizeof(buf), "%02d:%02d", now.hour, now.minute);
    sys_ui_set_text(g_cc_time, buf);

    /* 页面不在时可能有片段已经结束。 */
    if (bg_sessions_sig() != g_bg_sig)
    {
        chips_rebuild();
    }
}

static void cc_tick(void)
{
    /* 只有用户能看见的内容才值得刷新；整行会在页面回来时
     * （cc_show）刷新。 */
    if (!sys_ui_page_visible(SYS_PAGE_EDGE_TOP))
    {
        return;
    }

    {
        sys_time_t now;
        char       buf[16];

        sys_time_now(&now);
        snprintf(buf, sizeof(buf), "%02d:%02d", now.hour, now.minute);
        sys_ui_set_text(g_cc_time, buf);
    }

    if (bg_sessions_sig() != g_bg_sig)
    {
        chips_rebuild();
    }
}

static void cc_refresh(void)
{
    chips_rebuild();
}

const sys_page_t watch_control_center_page = {
    .kind       = SYS_PAGE_C,
    .name       = "watch/control_center",
    .build      = cc_build,
    .on_show    = cc_show,
    .on_hide    = cc_hide,
    .tick       = cc_tick,
    .refresh    = cc_refresh,
    .ctx        = NULL,
};

#endif /* CONFIG_LVGL && CONFIG_JS */
