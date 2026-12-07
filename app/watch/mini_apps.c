/**
 * @file mini_apps.c
 * 应用 - 从左侧边缘滑入的页面 (SYS_PAGE_EDGE_LEFT)。
 *
 * 属于手表产品，不属于 sys_framework：已安装小程序
 * (sys_apps_scan()) 的网格、每个应用一个磁贴、空状态，以及无需
 * 重启即可把新放入/已删除的应用显示到屏幕上的热重载。
 *
 * 点击磁贴在这里不会启动任何东西——shell 拥有 UI 任务，由主
 * 循环启动脚本——所以点击通过 sys_ui_launch_app() 转发。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"      /* shell：页面、控件工具集、会话 */

#include "fs.h"
#include "wsn_api.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define C_CARD          0xffffffffu
#define C_TEXT          0x14171cu
#define C_MUTED         0x5d6470u
#define C_CARD_OPA      170            /* 磁贴的不透明度（0..255）：也透一点 */

static lv_obj_t *g_grid;

/* apps 目录内容的指纹：一次目录读取得到的名称和大小，不含文件内容。
 * 页面在屏幕上时会轮询它，这样新放入——或已删除——的应用无需重启
 * 系统即可显示出来。
 * （文件本身在小程序启动时才读取，所以编辑过的脚本会运行其新内容。） */
static uint32_t g_apps_sig     = 1;      /* 1: 与任何真实扫描结果都不相等 */
static uint32_t g_apps_poll_ms;

static uint32_t sig_str(uint32_t h, const char *s)
{
    while (*s != '\0')
    {
        h = (h ^ (uint8_t)*s++) * 16777619u;
    }
    return h;
}

static uint32_t apps_dir_sig(void)
{
    fs_entry_t  entries[SYS_APP_MAX * 2];
    const char *apps_dir = sys_apps_dir();
    uint32_t    h = 2166136261u;         /* FNV-1a */
    int         count;
    int         i;

    if (!fs_is_mounted())
    {
        (void)fs_mount(NULL);
    }
    count = fs_list(apps_dir, entries,
                    (int)(sizeof(entries) / sizeof(entries[0])));
    h = (h ^ (uint32_t)(count + 1)) * 16777619u;
    for (i = 0; i < count; i++)
    {
        h = sig_str(h, entries[i].name);
        if (!entries[i].is_dir)
        {
            h = (h ^ entries[i].size) * 16777619u;
            continue;
        }

        /* 文件夹应用：页面显示的内容来自其中的文件，因此对这些文件
         * 做哈希。文件夹自身的大小没有意义——NTFS 上是 0，其他文件
         * 系统是块大小——而且 main.js 变化时它也不会变。 */
        {
            char       sub[FS_MAX_PATH];
            fs_entry_t inner[SYS_APP_MAX];
            size_t     dir_len  = strlen(apps_dir);
            size_t     name_len = strlen(entries[i].name);
            int        n;
            int        k;

            if (dir_len + 1 + name_len >= sizeof(sub))
            {
                continue;
            }
            memcpy(sub, apps_dir, dir_len);
            sub[dir_len] = '/';
            memcpy(sub + dir_len + 1, entries[i].name, name_len + 1);

            n = fs_list(sub, inner, (int)(sizeof(inner) / sizeof(inner[0])));
            for (k = 0; k < n; k++)
            {
                h = sig_str(h, inner[k].name);
                h = (h ^ inner[k].size) * 16777619u;
            }
        }
    }
    return h;
}

static void cb_tile(lv_event_t *e)
{
    int index = (int)(intptr_t)lv_event_get_user_data(e);

    if (sys_ui_click_blocked())
    {
        return;
    }
    /* 页面绘制在主界面之上，所以主界面脚本可能仍持有 UI 任务。
     * shell 会交还该任务，由主循环启动程序，因此这里只是发出请求。 */
    sys_ui_launch_app(index);
}

/* 一个应用的图标：有 res/logo.png 就用它（每个 JS 应用都必须有），没有
 * 才退回 "彩色圆盘 + @icon 字形"。 */
static void make_app_icon(lv_obj_t *tile, const sys_app_t *app)
{
    char logo[SYS_APP_LOGO_MAX];

    if (sys_apps_logo(app->path, logo, sizeof(logo)))
    {
        sys_ui_image(tile, logo, 17, 8, 52, 52, 12);
        return;
    }

    {
        lv_obj_t *disc = sys_ui_panel(tile, 17, 8, 52, 52, app->color, 26);
        lv_obj_t *glyph = sys_ui_label(disc, app->icon, &lv_font_sys_22,
                                       0xffffffffu);

        lv_obj_set_clickable(disc, false);   /* 让磁贴接收点击 */
        lv_obj_center(glyph);
    }
}

static lv_obj_t *make_app_tile(lv_obj_t *parent, const sys_app_t *app, int data)
{
    lv_obj_t *tile = sys_ui_panel(parent, 0, 0, 86, 100, C_CARD, 20);
    lv_obj_t *lbl;

    lv_obj_set_style_bg_opa(tile, C_CARD_OPA, 0);

    make_app_icon(tile, app);
    lbl = sys_ui_label(tile, app->name, &lv_font_sys_16, C_TEXT);
    lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -10);

    lv_obj_add_event_cb(tile, cb_tile, LV_EVENT_CLICKED, (void *)(intptr_t)data);
    return tile;
}

static void tiles_rebuild(void)
{
    sys_app_t apps[SYS_APP_MAX];
    int       count;
    int       i;

    lv_obj_clean(g_grid);

    count = sys_apps_scan(apps, SYS_APP_MAX);
    for (i = 0; i < count; i++)
    {
        make_app_tile(g_grid, &apps[i], i);
    }

    if (count == 0)
    {
        lv_obj_t *lbl = sys_ui_label(g_grid, "还没有安装小程序",
                                     &lv_font_sys_22, C_TEXT);
        char      hint_text[96];
        lv_obj_t *hint;

        snprintf(hint_text, sizeof(hint_text), "把小程序目录放到 %s/apps",
                 sys_fs_root());
        hint = sys_ui_label(g_grid, hint_text, &lv_font_sys_16, C_MUTED);
        lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, 20);
        lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 60);
        lv_obj_set_width(hint, 320);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    }

    /* 网格是本屏幕上唯一的纵向滚动区域；离开前拖动了它的手势
     * 不能导致下次打开列表时第一行被截掉。 */
    lv_obj_scroll_to_y(g_grid, 0, LV_ANIM_OFF);

    /* 记住构建时的状态，使轮询只在真正变化时重建。 */
    g_apps_sig     = apps_dir_sig();
    g_apps_poll_ms = SYS_HAL->now_ms();
}

/* 仅在目录真正变化时重建（或尚未构建过任何内容：
 * 首次构建后 g_apps_sig 等于扫描结果，因此没有任何应用的空网格
 * 不能被误判为“已是最新”）。 */
static void tiles_maybe_rebuild(void)
{
    if (g_apps_sig != apps_dir_sig())
    {
        /* 有意不只用于 debug：否则热重载是静默的，盯着
           未变化磁贴的用户需要知道原因。 */
        SYS_HAL->log("[page] %s changed, rebuilding the app grid\r\n",
                   sys_apps_dir());
        tiles_rebuild();
    }
}

static void mini_build(lv_obj_t *root)
{
    sys_ui_style_glass(root);

    {
        lv_obj_t *t = sys_ui_text(root, "应用", &lv_font_sys_22, C_TEXT, 0, 0);

        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 50);
    }
    {
        lv_obj_t *t = sys_ui_text(root, "小程序 · 左滑收起", &lv_font_sys_16,
                                  C_MUTED, 0, 0);

        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 76);
    }

    g_grid = lv_obj_create(root);
    lv_obj_remove_style_all(g_grid);
    lv_obj_set_pos(g_grid, 45, 100);
    lv_obj_set_size(g_grid, 376, 300);
    lv_obj_set_style_bg_opa(g_grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(g_grid, 0, 0);
    lv_obj_set_style_pad_row(g_grid, 8, 0);
    lv_obj_set_style_pad_column(g_grid, 8, 0);
    lv_obj_set_flex_flow(g_grid, LV_FLEX_FLOW_ROW_WRAP);
    /* 均匀间距让最后一行（可能不满）在圆形面板上居中。 */
    lv_obj_set_flex_align(g_grid, LV_FLEX_ALIGN_SPACE_EVENLY,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scroll_dir(g_grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_grid, LV_SCROLLBAR_MODE_OFF);

    tiles_rebuild();
}

static void mini_show(void)
{
    /* 页面离开过，期间目录可能已经变化。 */
    tiles_maybe_rebuild();
    lv_obj_scroll_to_y(g_grid, 0, LV_ANIM_OFF);
}

static void mini_tick(void)
{
    /* 只在页面显示期间，且每秒最多一次。绝不在手指按下时：
     * 重建会删除按压所在的控件，LVGL 将丢失松开事件——shell
     * 在按下时已经跳过 tick()，这里是该保护的另一半。 */
    if (!sys_ui_page_visible(SYS_PAGE_EDGE_LEFT))
    {
        return;
    }
    if ((uint32_t)(SYS_HAL->now_ms() - g_apps_poll_ms) < 1000u)
    {
        return;
    }
    g_apps_poll_ms = SYS_HAL->now_ms();
    tiles_maybe_rebuild();
}

const sys_page_t watch_mini_apps_page = {
    .kind       = SYS_PAGE_C,
    .name       = "watch/mini_apps",
    .build      = mini_build,
    .on_show    = mini_show,
    .on_hide    = NULL,
    .tick       = mini_tick,
    .refresh    = NULL,
    .ctx        = NULL,
};

#endif /* CONFIG_LVGL && CONFIG_JS */
