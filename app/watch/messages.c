/**
 * @file messages.c
 * 通知 (messages) - 从底部边缘滑入的页面
 * (SYS_PAGE_EDGE_BOTTOM)。
 *
 * 属于手表产品，不属于 sys_framework：通知列表、点击某行打开的
 * 详情卡片、全部清除，以及空状态。
 *
 * 页面用 shell 的控件工具集 (sys_interface.h) 绘制，并通过 sys_page_t
 * 接入 shell。触摸手势它自己不管：列表自己处理纵向拖动，而在列表
 * 最顶端时下拉会收起页面 —— 这条由框架按几何判断（容器已经滚到头就
 * 归框架，见 sys_ui.c 的 scroll_owns_drag()）。
 *
 * 表冠（旋转编码器）通过 sys_page_t.encoder 接进来：转动一格 = 列表滚
 * 一行，页面把转动消费掉（返回 0），框架因此不会拿它去翻一级界面。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"      /* shell：页面、控件工具集、会话 */

#include "wsn_api.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define C_CARD          0xffffffffu
#define C_CARD_HI       0xe8ecf3u
#define C_TEXT          0x14171cu
#define C_MUTED         0x5d6470u
#define C_CARD_OPA      170            /* 卡片的不透明度（0..255）：也透一点 */
#define C_ACCENT        SYS_UI_COL_ACCENT
#define C_BACK          0xe3e7eeu   /* 浅色次要按钮底 */

#define NOTIF_COUNT     12
#define NOTIF_ROW_STEP  58          /* 一行高 52 + 行距 6（表冠一格一行） */

typedef struct
{
    const char *icon;
    uint32_t    color;
    const char *title;
    const char *body;
    const char *detail;         /* 点击该行时显示的完整文本 */
    const char *time;
    int         read;
    lv_obj_t   *row;
    lv_obj_t   *dot;
} watch_notif_t;

static watch_notif_t g_notifs[NOTIF_COUNT] = {
    { "日", 0x3d8bfdu, "日程提醒",   "19:00 健身时间", "19:00 健身时间，记得换上运动服再出门。地点在楼下，迟到十分钟内都可以进。", "11:05", 0, NULL, NULL },
    { "天", 0x34d399u, "空气质量",   "今日空气良，适合出门走走", "今日空气质量良，适合出门走走。下午有风，记得加一件外套。", "10:40", 0, NULL, NULL },
    { "微", 0x07c160u, "张伟",       "晚上一起吃饭吗？", "晚上一起吃饭吗？老地方，七点见。到了给我发消息，我提前占位。", "10:24", 0, NULL, NULL },
    { "会", 0xa78bfau, "周会提醒",   "明天 10:00 例会", "明天 10:00 例会，请提前准备周报和上周数据。", "10:05", 0, NULL, NULL },
    { "日", 0x3d8bfdu, "产品评审会", "14:00 开始，3F 会议室", "14:00 开始，3F 会议室 A。请带上最新原型和测试数据，会议预计一小时。", "09:50", 0, NULL, NULL },
    { "费", 0x6b7c96u, "话费提醒",   "本月话费 38 元已交", "本月话费 38 元已自动交费，余额充足，不用处理。", "09:30", 1, NULL, NULL },
    { "运", 0xff9f43u, "今日步数",   "已走 4236 步，还差 3764 步", "已走 4236 步，还差 3764 步达标。晚饭后散步 40 分钟就差不多了。", "09:12", 1, NULL, NULL },
    { "件", 0x2f7cf6u, "取件提醒",   "快件已到，凭取件码领取", "快件已到小区门口，凭取件码领取。超过三天会退回。", "08:45", 0, NULL, NULL },
    { "天", 0x34d399u, "阵雨提醒",   "15:00 后有阵雨，记得带伞", "15:00 后有阵雨，记得带伞。降雨持续到 18:00，气温下降 4 度。", "08:30", 0, NULL, NULL },
    { "邮", 0xa78bfau, "邮件提醒",   "Q3 设计评审纪要已发送", "Q3 设计评审纪要已发送，请在本周五前回复确认，逾期自动归档。", "08:12", 0, NULL, NULL },
    { "短", 0x6b7c96u, "中国移动",   "您本月流量已使用 80%", "您本月流量已使用 80%，剩余 4.2GB。可发送短信查询套餐余量。", "07:58", 1, NULL, NULL },
    { "运", 0xff9f43u, "运动目标",   "已连续达标 4 天，继续保持", "已连续达标 4 天，继续保持！今天还差 3764 步，晚上可以去跑步。", "07:30", 1, NULL, NULL },
};

static lv_obj_t *g_notif_list;
static lv_obj_t *g_notif_empty;
static lv_obj_t *g_notif_clear_btn;
static lv_obj_t *g_notif_hint;      /* "点击查看详情 · 下滑收起" */

/* 点击某行打开的详情视图（覆盖列表，占据同一位置）。 */
static lv_obj_t *g_notif_detail;
static lv_obj_t *g_notif_d_icon;
static lv_obj_t *g_notif_d_glyph;
static lv_obj_t *g_notif_d_title;
static lv_obj_t *g_notif_d_time;
static lv_obj_t *g_notif_d_body;
static int       g_notif_detail_idx = -1;

static void notif_refresh(void);

static void notif_detail_close(void)
{
    if (g_notif_detail != NULL)
    {
        lv_obj_set_hidden(g_notif_detail, true);
    }
    if (g_notif_hint != NULL)
    {
        lv_obj_set_hidden(g_notif_hint, false);
    }
    g_notif_detail_idx = -1;
}

static void notif_detail_open(int idx)
{
    watch_notif_t *n;

    if (idx < 0 || idx >= NOTIF_COUNT || g_notifs[idx].row == NULL ||
        g_notif_detail == NULL)
    {
        return;
    }

    n = &g_notifs[idx];
    g_notif_detail_idx = idx;

    lv_obj_set_style_bg_color(g_notif_d_icon, lv_color_hex(n->color), 0);
    sys_ui_set_text(g_notif_d_glyph, n->icon);
    sys_ui_set_text(g_notif_d_title, n->title);
    sys_ui_set_text(g_notif_d_time, n->time);
    sys_ui_set_text(g_notif_d_body, (n->detail != NULL) ? n->detail : n->body);

    lv_obj_set_hidden(g_notif_detail, false);
    lv_obj_move_foreground(g_notif_detail);
    if (g_notif_hint != NULL)
    {
        lv_obj_set_hidden(g_notif_hint, true);
    }
}

static void cb_notif_detail_close(lv_event_t *e)
{
    (void)e;

    if (sys_ui_click_blocked())
    {
        return;
    }
    notif_detail_close();
}

static void cb_notif_delete(lv_event_t *e)
{
    int idx = g_notif_detail_idx;

    (void)e;

    if (sys_ui_click_blocked())
    {
        return;
    }
    if (idx < 0 || idx >= NOTIF_COUNT)
    {
        return;
    }

    if (g_notifs[idx].row != NULL)
    {
        lv_obj_set_hidden(g_notifs[idx].row, true);
        g_notifs[idx].row = NULL;
        g_notifs[idx].dot = NULL;
    }
    g_notifs[idx].read = 1;

    notif_detail_close();
    notif_refresh();
    sys_ui_toast("通知已删除");
}

static void cb_notif_row(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);

    if (sys_ui_click_blocked())
    {
        return;
    }
    if (idx < 0 || idx >= NOTIF_COUNT)
    {
        return;
    }

    g_notifs[idx].read = 1;
    if (g_notifs[idx].row != NULL)
    {
        lv_obj_set_style_bg_color(g_notifs[idx].row, lv_color_hex(C_CARD), 0);
    }
    if (g_notifs[idx].dot != NULL)
    {
        lv_obj_set_hidden(g_notifs[idx].dot, true);
    }

    notif_detail_open(idx);
}

/* 空状态标签和全部清除按钮的显隐取决于是否还有行存在；
 * 行只会被全部清除移除。 */
static void notif_refresh(void)
{
    int any = 0;
    int i;

    for (i = 0; i < NOTIF_COUNT; i++)
    {
        if (g_notifs[i].row != NULL)
        {
            any = 1;
        }
    }

    if (g_notif_empty != NULL)
    {
        if (any)
        {
            lv_obj_set_hidden(g_notif_empty, true);
        }
        else
        {
            lv_obj_set_hidden(g_notif_empty, false);
        }
    }

    if (g_notif_clear_btn != NULL)
    {
        if (any)
        {
            lv_obj_set_hidden(g_notif_clear_btn, false);
        }
        else
        {
            lv_obj_set_hidden(g_notif_clear_btn, true);
        }
    }
}

static void cb_notif_clear(lv_event_t *e)
{
    int i;

    (void)e;

    if (sys_ui_click_blocked())
    {
        return;
    }

    notif_detail_close();

    for (i = 0; i < NOTIF_COUNT; i++)
    {
        if (g_notifs[i].row != NULL)
        {
            lv_obj_set_hidden(g_notifs[i].row, true);
            g_notifs[i].row = NULL;
            g_notifs[i].dot = NULL;
            g_notifs[i].read = 1;
        }
    }
    notif_refresh();
    sys_ui_toast("通知已全部清除");
}

/*----------------------------------------------------------------------------
 * 页面
 *--------------------------------------------------------------------------*/
static void msgs_build(lv_obj_t *root)
{
    int     i;
    int32_t y = 0;

    sys_ui_style_glass(root);

    sys_ui_text(root, "通知", &lv_font_sys_22, C_TEXT, 100, 50);
    g_notif_clear_btn = sys_ui_button(root, "全部清除", 250, 46, 100, 36,
                                      C_BACK, C_TEXT, cb_notif_clear, NULL);

    /* 列表随手指滚动，标题保持不动。圆角容器会裁剪行，
     * 使行贴合主界面边缘。 */
    g_notif_list = lv_obj_create(root);
    lv_obj_remove_style_all(g_notif_list);
    lv_obj_set_pos(g_notif_list, 63, 96);
    lv_obj_set_size(g_notif_list, 340, 296);
    lv_obj_set_style_bg_opa(g_notif_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(g_notif_list, 0, 0);
    lv_obj_set_style_pad_row(g_notif_list, 0, 0);
    lv_obj_set_style_border_width(g_notif_list, 0, 0);
    lv_obj_set_style_radius(g_notif_list, 0, 0);
    lv_obj_set_scroll_dir(g_notif_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_notif_list, LV_SCROLLBAR_MODE_OFF);

    for (i = 0; i < NOTIF_COUNT; i++)
    {
        watch_notif_t *n = &g_notifs[i];
        lv_obj_t *row = sys_ui_panel(g_notif_list, 0, y, 340, 52,
                                     n->read ? C_CARD : C_CARD_HI, 16);

        lv_obj_set_style_bg_opa(row, C_CARD_OPA, 0);
        lv_obj_t *icon = sys_ui_panel(row, 8, 11, 30, 30, n->color, 15);
        lv_obj_t *glyph = sys_ui_label(icon, n->icon, &lv_font_sys_16,
                                       0xffffffffu);
        lv_obj_t *title = sys_ui_label(row, n->title, &lv_font_sys_16, C_TEXT);
        lv_obj_t *body = sys_ui_label(row, n->body, &lv_font_sys_16, C_MUTED);
        lv_obj_t *dot = sys_ui_panel(row, 318, 8, 10, 10, C_ACCENT, 5);
        lv_obj_t *tm = sys_ui_label(row, n->time, &lv_font_sys_16, C_MUTED);

        lv_obj_set_clickable(icon, false);
        lv_obj_center(glyph);
        lv_obj_set_pos(title, 50, 4);
        lv_obj_set_pos(body, 50, 26);
        lv_obj_align(tm, LV_ALIGN_TOP_RIGHT, -8, 30);
        lv_obj_set_width(body, 220);
        lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_DOTS);
        if (n->read)
        {
            lv_obj_set_hidden(dot, true);
        }

        lv_obj_add_event_cb(row, cb_notif_row, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
        n->row = row;
        n->dot = dot;
        y += NOTIF_ROW_STEP;
    }

    g_notif_empty = sys_ui_text(root, "暂无通知", &lv_font_sys_22, C_MUTED,
                                0, 0);
    lv_obj_align(g_notif_empty, LV_ALIGN_TOP_MID, 0, 210);
    lv_obj_set_hidden(g_notif_empty, true);

    /* 详情卡片：与列表占据同一位置，点击某行时显示。 */
    g_notif_detail = sys_ui_panel(root, 63, 96, 340, 296, C_CARD_HI, 20);
    g_notif_d_icon = sys_ui_panel(g_notif_detail, 16, 16, 40, 40,
                                  0x3d8bfdu, 20);
    g_notif_d_glyph = sys_ui_label(g_notif_d_icon, "微", &lv_font_sys_16,
                                   0xffffffffu);
    lv_obj_center(g_notif_d_glyph);
    lv_obj_set_clickable(g_notif_d_icon, false);

    g_notif_d_title = sys_ui_text(g_notif_detail, "", &lv_font_sys_22, C_TEXT,
                                  68, 14);
    lv_obj_set_width(g_notif_d_title, 240);
    lv_label_set_long_mode(g_notif_d_title, LV_LABEL_LONG_MODE_DOTS);

    g_notif_d_time = sys_ui_text(g_notif_detail, "", &lv_font_sys_16, C_MUTED,
                                 68, 46);

    g_notif_d_body = sys_ui_text(g_notif_detail, "", &lv_font_sys_16, C_TEXT,
                                 16, 80);
    lv_obj_set_size(g_notif_d_body, 308, 128);
    lv_obj_set_style_text_line_space(g_notif_d_body, 4, 0);
    lv_label_set_long_mode(g_notif_d_body, LV_LABEL_LONG_MODE_WRAP);

    sys_ui_button(g_notif_detail, "删除", 16, 232, 140, 46, 0xffe6eau,
                  0xc0304au, cb_notif_delete, NULL);
    sys_ui_button(g_notif_detail, "关闭", 184, 232, 140, 46, C_BACK, C_TEXT,
                  cb_notif_detail_close, NULL);

    lv_obj_set_hidden(g_notif_detail, true);

    {
        lv_obj_t *t = sys_ui_text(root, "点击查看详情 · 下滑收起", &lv_font_sys_16,
                                  C_MUTED, 0, 0);

        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 398);
        g_notif_hint = t;
    }
}

static void msgs_show(void)
{
    /* 上次可能删除过某行：列表从顶部开始，
     * 详情卡片不会跨次访问保留。 */
    notif_detail_close();
    lv_obj_scroll_to_y(g_notif_list, 0, LV_ANIM_OFF);
    notif_refresh();
}

static void msgs_hide(void)
{
    notif_detail_close();
}

/* 表冠：转一格滚一行。详情卡片盖着列表时不滚（用户在看那一条），但转动
 * 仍然归本页 —— 返回 0，框架不拿它去翻一级界面。单击 / 连击 / 长按本页
 * 没有含义，交还框架（返回 1）。
 *
 * 滚动交给框架的 sys_ui_encoder_scroll()：有界（到顶 / 底停住，不会滚出
 * 内容留下空白）+ 缓停动画。步进速度和方向是本页自己的选择 —— 想一格
 * 滚两行就传 NOTIF_ROW_STEP * 2，想反向就把最后一个参数改成 1。 */
static int msgs_encoder(int type, int32_t delta, uint32_t held_ms)
{
    (void)held_ms;

    if (type != SYS_ENCODER_ROTATE)
    {
        return 1;
    }

    if (delta != 0 && (g_notif_detail == NULL ||
                       lv_obj_has_flag(g_notif_detail, LV_OBJ_FLAG_HIDDEN)))
    {
        (void)sys_ui_encoder_scroll(g_notif_list, delta, NOTIF_ROW_STEP, 0);
    }
    return 0;
}

const sys_page_t watch_messages_page = {
    .kind       = SYS_PAGE_C,
    .name       = "watch/messages",
    .build      = msgs_build,
    .on_show    = msgs_show,
    .on_hide    = msgs_hide,
    .tick       = NULL,
    .refresh    = NULL,
    .ctx        = NULL,
    .encoder    = msgs_encoder,
};

#endif /* CONFIG_LVGL && CONFIG_JS */
