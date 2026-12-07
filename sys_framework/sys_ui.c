/**
 * @file sys_ui.c
 * 用 LVGL 绘制的系统框架。
 *
 * 框架认识三类表面，对产品在上面放什么一无所知：
 *
 *   +--------------------------------------------------------------+
 *   |                                                              |
 *   |                  (主界面，全屏)                               |  主界面
 *   |                                                              |
 *   +--------------------------------------------------------------+
 *
 *   <-------- 从左边缘拉入   （向右拖）
 *   -----------> 从上边缘拉入（向下拖）
 *   <----------- 从下边缘拉入（向上拖）
 *   长按主界面 主界面选择器（链表里的全部节点，重载后才打开）
 *
 * 主界面是链表表头（sys_home.h）：C 内置 UI 或索引目录里的 JS 程序。链表
 * 为空、节点加载失败或 JS 脚本自行退出时显示提示 —— 不自动换一个节点。
 *
 * 三个边缘页面就是 sys_page.h 的槽位：产品在框架启动之前注册一个页面
 * —— C 控件，或一个已安装的小程序 —— 本文件只移动那个页面绘制进去的空
 * 容器。未注册的槽位保持黑色页面；这里的一切都不依赖产品决定放什么。
 *
 * 手势在指针输入设备（lv_port_pointer()）上识别，而不是在单个对象上，
 * 所以滑动在按钮、标签或可滚动列表上都有效 —— 就像真实的触摸面板。有
 * 手指必须能拖动的控件（滑块之类）的页面通过 sys_page_t 的钩子说明这一
 * 点；框架从不窥视页面内部。
 *
 * 只有框架任务会进入本文件；LVGL 移植层是单任务的，所以没有锁，也没有
 * 跨任务控件访问。
 */

#include "wsn_config.h"

#include "wsn_api.h"            /* wsn_mem_alloc / wsn_mem_free（内核堆） */

#if (CONFIG_LVGL > 0)


#include "sys_apps.h"
#include "sys_bindings.h"
#include "sys_deck.h"
#include "sys_home.h"
#include "sys_fonts.h"
#include "sys_framework.h"
#include "sys_page.h"
#include "sys_sessions.h"
#include "sys_time.h"

#include "sys_input.h"
#include "sys_overlay.h"

#include "fs.h"
#if (CONFIG_JS > 0)
#include "js_app.h"
#include "js_background_service.h"
#include "js_bindings_audio.h"
#include "js_bindings_video.h"
#include "js_engine.h"
#endif
#include "js_bindings_lvgl.h"   /* JS_TOUCH_* 常量：和 JS 运行时无关 */

#include "lv_port.h"
#include "sys_os_hal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sys_ui_internal.h"
#include "sys_edge.h"

/* 面板尺寸（在 sys_ui_init() 里从显示设备读取；分页器也用它算槽位）。 */
int32_t g_scr_w;
int32_t g_scr_h;

/* 运行期的调试开关（见 sys_ui_internal.h）：环境变量 WSN_UI_DBG 为非 0
 * 时打开。只在第一次查询时读一次；板子上没有环境变量，就是 0。 */
int sys_ui_dbg_enabled(void)
{
    static int on = -1;

    if (on < 0)
    {
        const char *v = getenv("WSN_UI_DBG");

        on = (v != NULL && v[0] != '\0' && v[0] != '0');
    }
    return on;
}


/* 主界面和三个边缘页面在同一屏幕上，这样拖动可以让页面跟着手指；每个页面
 * 在拉入之前都是停在面板外侧的普通对象。 */
 lv_obj_t *g_scr_root;
 lv_obj_t *g_pager;
 lv_obj_t *g_home_empty;      /* "没有主界面"提示 */
 lv_obj_t *g_home_layer;      /* 主界面绘制进去的内容层：C 与 JS 共用 */


 lv_obj_t *g_page[PAGES_MAX];

/* 一级页面：分页器的页数在运行时由链表决定。 */
 int       g_page_cnt = 1;

/* 分页器是环形的：物理槽位 k 上摆的是第 (k + g_page_off) % g_page_cnt 页。
 * 链表顺序本身不动，只是整套页面在槽位上转了一格。它是「最后一页左滑回到
 * 主界面、主界面右滑到最后一页」的实现方式 —— 滚动容器在两端没有地方可
 * 去了，所以在按下那一刻先把另一头的页面挪到这一头（deck_rotate），越过的
 * 方向就又有了一页。 */
 int       g_page_off;
 int       g_pager_laying;    /* 正在换槽位：分页器事件都是过场，别理 */

 deck_js_t g_deck_js[PAGES_MAX];

/* g_ink_page 是「已经落定」的那一页：进入 / 离开一级页面只在它变化时执行，
 * 所以拖到一半越过中点不会启动应用。g_page_idx 仍然在拖动中实时更新（边缘
 * 手势与 home_in_sight() 依赖它）。 */
 int       g_ink_page;
 int       g_deck_enter = -1;     /* 主循环要在这一页启动 JS 应用 */
 int       g_deck_rebuild_req;    /* 一级页面变了，主循环重建分页器 */
 int       g_deck_fresh[PAGES_MAX];   /* JS 页：本次才启动（去掉就结束） */
 int       g_deck_built[PAGES_MAX];   /* C 页：build() 已经画过 */
 int       g_deck_warm[PAGES_MAX];    /* 这一页的应用是预加载起来的 */

/* 预加载：用户停在某一页的时候，主循环就把相邻的几页界面先建好 ——
 * C 页 build()，JS 页以「只跑界面」的方式启动（控件树画在这一页里，帧不
 * 泵、不出声）。滑动时页面已经画在那儿了，拖动过程中再没有启动脚本的阻塞；
 * 页面露出一部分时（deck_wake_peeking）才恢复帧、开始跑数据与逻辑 ——
 * 音乐就是在这时才开始出声。 */
#define DECK_WARM_DELAY_MS 30       /* 落定后让这一帧先画出来，紧接着就动手 */
/* 预加载半径：紧挨着的两页一定备好；再往外一页也备着，手指连着划（主界面
 * →1→2→3）时下一页才不会是一张空页。扇区按环形算，半径 2 最多四页。 */
#define DECK_WARM_RADIUS   2
 uint32_t  g_deck_idle_ms;            /* 上一次落定/重建的时刻 */

static lv_obj_t *g_scr_app;
static lv_obj_t *g_scr_home_select;     /* 主界面选择器 */
static lv_obj_t *g_home_grid;

/* 正在被手指拖着的那块页面（SYS_PAGE_NONE = 没有）。位置与动画在
 * sys_edge.c，这里只记"谁在跟着这根手指"。 */
 int       g_edge_drag = SYS_PAGE_NONE;

/* VIEW_EDGE 指的是哪个页面（SYS_PAGE_NONE：没有页面在前）。 */
static int       g_edge_view = SYS_PAGE_NONE;
/* 上次页面移动的时间，以及是哪个页面。页面刚离开后，在主界面上的滑动是
 * 那次手势的尾巴，而不是请求另一个页面。 */
static uint32_t  g_edge_ms;
static int       g_edge_last = SYS_PAGE_NONE;

/* 应用接管面板之前，用户站在哪儿 —— 返回（隐藏后台 / 结束应用）要回到的
 * 就是那里。分页器的某一页回那一页；从边缘页面（小程序网格 / 控制中心 /
 * 通知）启动的回主界面：它们只是从主界面拉下来的临时层，应用结束后再把那
 * 层留在面前，看起来就像根本没退出。产品想换"没有来源"时的落点用
 * sys_page_set_return() 指定。 */
static int       g_back_page = -1;              /* 回分页器的这一页     */
static int       g_back_from_edge;              /* 来源是边缘页面：回主界面 */

/* 主界面的状态机（见 docs/ARCHITECTURE.md "主界面视图"）。
 *
 *   g_home_view     主界面此刻是什么形态：
 *                     IDLE  什么也没物化（空状态提示可见）
 *                     C     C 内置主界面画进了内容层（g_home_live 指向节点）
 *                     JS    JS 主界面脚本正在跑，独占 UI 任务
 *   g_home_start_req 请求（重新）物化一次：进入视野、选择完成、页面收回时置位。
 *                   它可能和 JS 运行同时为真（HOME_PEND_LAUNCH 会保留它），
 *                   所以不并进状态里。
 *   g_home_pending   JS 脚本停下来之后主循环该做什么（HOME_PEND_*）。
 *   g_home_live      已经物化的 C 节点（NULL = 没有 C 内容）。
 *   g_home_clean_pending  下次物化前要先清空内容层。
 *
 * **所有写入都经过下面三个函数**（sys_pager.c 也一样），状态变化会打
 * `[ui] home view` 日志 —— 这一块以前是散在三个文件里的布尔值，出问题时
 * 只能靠猜。 */
static home_view_t g_home_view = HOME_VIEW_IDLE;
 int           g_home_start_req;
static int           g_home_pending = HOME_PEND_NONE;
 const sys_home_t *g_home_live;
 int           g_home_clean_pending;

void home_view_set(home_view_t view)
{
    if (view == g_home_view)
    {
        return;
    }
    UI_DBG("[ui] home view %d -> %d (page %d)\r\n", (int)g_home_view,
           (int)view, g_page_idx);
    g_home_view = view;
}

int home_view_is_js(void)
{
    return g_home_view == HOME_VIEW_JS;
}

void home_view_request_start(void)
{
    g_home_start_req = 1;
}

 int           g_page_idx;
 sys_view_t  g_view = VIEW_HOME;

/* 主界面就是用户正在看的东西：第 0 页，或滑到它上面的边缘页面。只有在这个
 * 条件成立时才能启动 JS 主界面 —— 它绘制在主界面页上并独占任务，所以在
 * 应用（或选择器）背后启动它，只会画出看不见的控件，并让主循环永远拿不
 * 回任务。 */
int home_in_sight(void)
{
    return (g_view == VIEW_HOME || g_view == VIEW_EDGE) && g_page_idx == 0;
}

/* 结束应用 / 隐藏后台 对话框（在顶层 —— 见
 * sys_ui_app_ask_background()）。 */
static char          g_app_title[40];   /* 标题栏所属的应用 */
static void        (*g_bg_open_cb)(const char *path);

static sys_ui_launch_cb_t g_on_launch;
void (*g_on_back)(void);

static lv_indev_t   *g_indev;
/* 一次按下的全部事实（起点、当前点、归属判定）在 sys_input.c 里；分页器
 * 自己的位置在 sys_pager.c 里。 */

static uint32_t      g_gesture_ms;
static uint32_t      g_nav_ms;

/* 前向声明：下面的导航辅助函数会被文件中更早定义的回调使用。 */
void goto_page(int idx, lv_screen_load_anim_t anim);
static void edge_open(int id);
static void edge_close(void);
static void show_home_picker(void);
int home_defer_leave(int pending);
void home_teardown(void);
static void home_show_empty(void);
void app_origin_restore(int app_alive);

/*----------------------------------------------------------------------------
 * 小型控件辅助函数
 *--------------------------------------------------------------------------*/
/* 框架外观：裁剪成面板形状的深色渐变。全屏（应用宿主、选择器）、
 * 分页器页面和页面容器都使用它。 */
void sys_ui_style_panel(lv_obj_t *obj)
{
    if (obj == NULL)
    {
        return;
    }
    lv_obj_set_style_bg_color(obj, lv_color_hex(C_BG_TOP), 0);
    lv_obj_set_style_bg_grad_color(obj, lv_color_hex(C_BG_BOT), 0);
    lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
}

/* 磨砂面板：**纯色**的浅灰半透底（无渐变、无背景截图），加一圈浅色描边，
 * 给边缘页面用。半透让底下的主界面留一点点影子，但主要观感是干净的浅灰
 * 材质 —— iOS 控制中心那种"雾面玻璃"，只是不做背景模糊。
 *
 * 页面拿到的是边缘容器本身（sys_page_bind_root()），所以直接对它生效。 */
void sys_ui_style_glass(lv_obj_t *obj)
{
    if (obj == NULL)
    {
        return;
    }
    lv_obj_set_style_bg_color(obj, lv_color_hex(0xd8dce2), 0);
    lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_bg_opa(obj, 176, 0);        /* ~69%：浅灰半透，底下界面透得比较明显 */
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_white(), 0);
    lv_obj_set_style_border_opa(obj, 150, 0);    /* 浅色材质的边缘 */
}

void style_round(lv_obj_t *obj)
{
    lv_obj_remove_style_all(obj);
    /* remove_style_all() 还会丢掉主题字体，而 text_font 缺失时会回退到
     * LV_FONT_DEFAULT（只有拉丁字符的 Montserrat），这会让小程序绘制的
     * 每个中文字符串都变成方块。text_font 是可继承的，所以在容器上设置
     * 它就为整棵树提供了 CJK 字体。 */
    lv_obj_set_style_text_font(obj, &lv_font_sys_16, 0);
    lv_obj_set_size(obj, SCREEN_W, SCREEN_H);
    sys_ui_style_panel(obj);
    /* 圆屏：圆盘之外绘制的一切都被裁掉，角落透出 lv_layer_bottom() 上的
     * 背景。方屏则从边到边填满。 */
    lv_obj_set_style_radius(obj, PANEL_RADIUS, 0);
    lv_obj_set_style_clip_corner(obj, sys_panel_round() != 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
}

lv_obj_t *make_screen(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);

    style_round(scr);
    return scr;
}





/* 透明的整页容器：空状态提示和主界面内容各有一个，这样可以在不碰页面
 * 本身的情况下互换。内容层是 C 与 JS 共用的：C 的 build() 画进来，JS 用
 * js_bindings_lvgl_set_parent() 把它交给脚本。 */
lv_obj_t *make_layer(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);

    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, 0, 0);
    lv_obj_set_size(obj, SCREEN_W, SCREEN_H);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

/* 边缘页面容器：停在面板外侧的整面板对象，拉入它只需要把它移到手指下。
 * 它是黑色且空的 —— 里面放的是产品为该槽位注册的东西（sys_page.h），
 * 未注册任何东西的槽位保持原样。 */
static lv_obj_t *make_edge(int id)
{
    lv_obj_t *page = lv_obj_create(g_scr_root);
    int32_t   x    = 0;
    int32_t   y    = 0;

    style_round(page);
    /* 黑色而不是渐变：想要通常外观的页面自己请求
     * （在 build() 里调用 sys_ui_style_panel()）。 */
    lv_obj_set_style_bg_color(page, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_dir(page, LV_GRAD_DIR_NONE, 0);

    switch (id)
    {
        case SYS_PAGE_EDGE_LEFT:    x = -SCREEN_W;  break;
        case SYS_PAGE_EDGE_TOP:     y = -SCREEN_H;  break;
        default:                    y =  SCREEN_H;  break;     /* bottom */
    }
    lv_obj_set_pos(page, x, y);
    edge_attach(id, page);
    return page;
}

/* 链表里至少有一个节点时非零。空表时 g_page[0] 显示"没有主界面"提示。 */
int home_available(void)
{
    return sys_home_first() != NULL;
}


static lv_obj_t *make_panel(lv_obj_t *parent, int32_t x, int32_t y,
                            int32_t w, int32_t h, uint32_t color, int32_t radius)
{
    lv_obj_t *obj = lv_obj_create(parent);

    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
    return obj;
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text,
                            const lv_font_t *font, uint32_t color)
{
    lv_obj_t *lbl = lv_label_create(parent);

    lv_label_set_text(lbl, text);
    if (font != NULL)
    {
        lv_obj_set_style_text_font(lbl, font, 0);
    }
    lv_obj_set_style_text_color(lbl, lv_color_hex(color), 0);
    return lbl;
}

static lv_obj_t *make_text(lv_obj_t *parent, const char *text,
                           const lv_font_t *font, uint32_t color,
                           int32_t x, int32_t y)
{
    lv_obj_t *lbl = make_label(parent, text, font, color);

    lv_obj_set_pos(lbl, x, y);
    return lbl;
}

static lv_obj_t *make_button(lv_obj_t *parent, const char *text,
                             int32_t x, int32_t y, int32_t w, int32_t h,
                             uint32_t bg, uint32_t fg, lv_event_cb_t cb,
                             void *data)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_t *lbl;

    lv_obj_remove_style_all(btn);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_radius(btn, 14, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x3a4f7du), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);

    lbl = make_label(btn, text, &lv_font_sys_16, fg);
    lv_obj_center(lbl);

    if (cb != NULL)
    {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, data);
    }
    return btn;
}

/* 只在文本确实变化时才动标签。lv_label_set_text() 会重新分配文本缓冲，
 * 否则 100 ms 的定时器每秒会搅动内核堆好几次 —— 正是它把池碎片化到
 * LVGL 拿不到连续的绘图层缓冲。 */
static void set_label_text(lv_obj_t *lbl, const char *text)
{
    if (lbl == NULL || text == NULL)
    {
        return;
    }
    if (strcmp(lv_label_get_text(lbl), text) == 0)
    {
        return;
    }
    lv_label_set_text(lbl, text);
}

/* 滑动之后紧接着的点击不能激活停在手指下的东西。即使指针移动了几百像素，
 * LVGL 仍会在 RELEASED 之后发送 CLICKED，而慢速拖动永远到不了滑动识别
 * 器，所以按下本身也被测量（CLICK_SLOP_PX）。 */
#define CLICK_SLOP_PX   10

static int click_blocked(void)
{
    return (uint32_t)(SYS_HAL->now_ms() - g_gesture_ms) < CLICK_BLOCK_MS ||
           lv_port_pointer_dragged(CLICK_SLOP_PX);
}

static int nav_busy(void)
{
    return (uint32_t)(SYS_HAL->now_ms() - g_nav_ms) < NAV_MS + NAV_SETTLE_MS;
}

/*----------------------------------------------------------------------------
 * 页面绘制所用的工具集（sys_interface.h）
 *--------------------------------------------------------------------------*/
int32_t sys_ui_panel_w(void)
{
    return SCREEN_W;
}

int32_t sys_ui_panel_h(void)
{
    return SCREEN_H;
}

int32_t sys_ui_panel_radius(void)
{
    return PANEL_RADIUS;
}

lv_obj_t *sys_ui_panel(lv_obj_t *parent, int32_t x, int32_t y, int32_t w,
                       int32_t h, uint32_t color, int32_t radius)
{
    return make_panel(parent, x, y, w, h, color, radius);
}

/* 设备文件系统路径 -> LVGL 的路径：调用方写的是相对路径（和 JS 里一样），
 * LVGL 需要它自己的盘符，所以补上 "A:"（见 lv_port_fs.c；已经是
 * "X:…" 的保持原样）。 */
static void dev_src_path(const char *path, char *out, size_t out_len)
{
    size_t len = strlen(path);

    if (len >= 2 && path[1] == ':')
    {
        snprintf(out, out_len, "%s", path);
    }
    else
    {
        snprintf(out, out_len, "A:%s", path);
    }
}

/* 图片（应用图标、封面……）。路径是设备文件系统里的路径，LVGL 通过它
 * 自己的 'A:' 盘读取（lv_port_fs.c）。w/h 为 0 时用图片自己的像素尺寸；
 * radius > 0 时裁成圆角。文件打不开时 LVGL 只是不画任何东西，布局不受
 * 影响 —— 调用方可以把它当成"透明占位"继续摆别的控件。 */
lv_obj_t *sys_ui_image(lv_obj_t *parent, const char *path,
                       int32_t x, int32_t y, int32_t w, int32_t h,
                       int32_t radius)
{
    lv_obj_t *img;
    char      src[SYS_APP_LOGO_MAX + 4];

    if (path == NULL)
    {
        return NULL;
    }

    dev_src_path(path, src, sizeof(src));

    img = lv_image_create(parent);
    lv_image_set_src(img, src);
    lv_obj_set_pos(img, x, y);
    if (w > 0 && h > 0)
    {
        lv_obj_set_size(img, w, h);
        lv_image_set_inner_align(img, LV_IMAGE_ALIGN_STRETCH);
    }
    if (radius > 0)
    {
        lv_obj_set_style_radius(img, radius, 0);
        lv_obj_set_style_clip_corner(img, true, 0);
    }
    lv_obj_set_clickable(img, false);   /* 让磁贴/按钮接收点击 */
    return img;
}

/* GIF 动画（CONFIG_GIF）。路径规则和 sys_ui_image() 完全一样；w/h 给 0 时
 * 用 GIF 自己的画布尺寸，否则拉伸到该尺寸（lv_gif 继承 lv_image，拉伸 /
 * 圆角走的是同一套）；radius > 0 裁圆角。
 *
 * 内存：每个 gif 控件给自己开一块帧缓冲，默认 ARGB8888 —— 176x176 就是
 * 124 KB。不需要透明背景的话，拿着返回的控件调一次
 * lv_gif_set_color_format(obj, LV_COLOR_FORMAT_RGB565) 可以减半，但必须在
 * 设置源之前（框架这里是设完源再返回的，所以产品要换格式得自己
 * lv_gif_set_src() 重来一次）。帧率由 GIF 自己的每帧延时决定。
 *
 * CONFIG_GIF = 0 时这里是一个返回 NULL 的空壳，调用方的代码不用改。 */
#if (CONFIG_GIF > 0)
lv_obj_t *sys_ui_gif(lv_obj_t *parent, const char *path,
                     int32_t x, int32_t y, int32_t w, int32_t h,
                     int32_t radius)
{
    lv_obj_t *obj;
    char      src[SYS_APP_LOGO_MAX + 4];

    if (path == NULL)
    {
        return NULL;
    }

    dev_src_path(path, src, sizeof(src));

    obj = lv_gif_create(parent);
    lv_gif_set_src(obj, src);
    lv_obj_set_pos(obj, x, y);
    if (w > 0 && h > 0)
    {
        lv_obj_set_size(obj, w, h);
        lv_image_set_inner_align(obj, LV_IMAGE_ALIGN_STRETCH);
    }
    if (radius > 0)
    {
        lv_obj_set_style_radius(obj, radius, 0);
        lv_obj_set_style_clip_corner(obj, true, 0);
    }
    lv_obj_set_clickable(obj, false);
    return obj;
}
#else
lv_obj_t *sys_ui_gif(lv_obj_t *parent, const char *path,
                     int32_t x, int32_t y, int32_t w, int32_t h,
                     int32_t radius)
{
    (void)parent; (void)path; (void)x; (void)y; (void)w; (void)h; (void)radius;
    return NULL;
}
#endif /* CONFIG_GIF */

lv_obj_t *sys_ui_label(lv_obj_t *parent, const char *text,
                       const lv_font_t *font, uint32_t color)
{
    return make_label(parent, text, font, color);
}

lv_obj_t *sys_ui_text(lv_obj_t *parent, const char *text,
                      const lv_font_t *font, uint32_t color,
                      int32_t x, int32_t y)
{
    return make_text(parent, text, font, color, x, y);
}

lv_obj_t *sys_ui_button(lv_obj_t *parent, const char *text,
                        int32_t x, int32_t y, int32_t w, int32_t h,
                        uint32_t bg, uint32_t fg, lv_event_cb_t cb, void *data)
{
    return make_button(parent, text, x, y, w, h, bg, fg, cb, data);
}

void sys_ui_set_text(lv_obj_t *lbl, const char *text)
{
    set_label_text(lbl, text);
}

/*----------------------------------------------------------------------------
 * 表冠（旋转编码器）
 *--------------------------------------------------------------------------*/
/* 框架接住之前的一层：当前页面自己的 encoder 回调。
 *
 * 冒泡的顺序和触摸一样 —— 里面先表态，返回非零交还外层：
 *
 *   小程序 -> 框架（由 sys_framework.c 先问 js_bg，再来这里）
 *   边缘页面（C） / 一级界面（C 页） / 主界面（C） -> 框架
 *
 * 同一时刻屏幕上只有其中一种页面，所以这里按视图挑一个问。
 *
 * @return 1 = 页面消费了；0 = 交给框架。 */
static int page_encoder(int type, int32_t delta, uint32_t held_ms)
{
    const sys_page_t *page;

    if (g_view == VIEW_EDGE && g_edge_view != SYS_PAGE_NONE)
    {
        page = sys_page_get((sys_page_id_t)g_edge_view);
        if (page != NULL && page->encoder != NULL)
        {
            return (page->encoder(type, delta, held_ms) == 0) ? 1 : 0;
        }
        return 0;
    }

    if (g_view == VIEW_HOME && g_page_idx == 0)
    {
        /* 主界面自己也是"当前页面"（只有 C 主界面能注册：JS 主界面脚本
         * 独占任务时根本轮不到轮询）。 */
        if (g_home_live != NULL && g_home_live->kind == SYS_HOME_C &&
            g_home_live->encoder != NULL)
        {
            return (g_home_live->encoder(type, delta, held_ms) == 0) ? 1 : 0;
        }
        return 0;
    }

    if (g_view == VIEW_HOME && g_ink_page > 0 && g_ink_page < g_page_cnt)
    {
        const sys_deck_app_t *app = sys_deck_app_at(g_ink_page);

        if (app != NULL && app->encoder != NULL)
        {
            return (app->encoder(type, delta, held_ms) == 0) ? 1 : 0;
        }
    }
    return 0;
}

/* 框架接住的一次转动：翻到相邻的一级界面（右转下一页，左转上一页）。
 *
 * 分页器是环形的，和手指滑动走同一条路：在最右（左）一格朝外转时先
 * deck_rotate() 把另一头的页面挪过来，再 pager_go() 落点 —— 于是越过
 * 末端也能继续翻，而不是卡住。
 *
 * 对手指、落点动画、屏幕切换期间到来的一格一律忽略：那些瞬间分页器的
 * 位置不是"停在某一页"，这时候挪它会让画面跳一下。 */
static void encoder_turn(int32_t detents)
{
    int dir  = (detents > 0) ? 1 : -1;
    int slot;

    if (g_view != VIEW_HOME || lv_screen_active() != g_scr_root)
    {
        UI_DBG("[ui] enc skip: view %d\r\n", (int)g_view);
        return;                 /* 应用 / 选择器 / 边缘页在前面：不归分页器 */
    }
    if (g_page_cnt < 1 || pager_busy() || nav_busy() || g_pager_laying ||
        sys_input_pressed())
    {
        UI_DBG("[ui] enc skip: busy anim=%d nav=%d lay=%d touch=%d\r\n",
               pager_busy(), nav_busy(), g_pager_laying, sys_input_pressed());
        return;
    }

    slot = slot_of_deck(g_page_idx);
    if (slot < 0 || slot >= g_page_cnt)
    {
        return;
    }

    if (dir > 0)
    {
        if (slot == g_page_cnt - 1)
        {
            deck_rotate(1);
            slot = slot_of_deck(g_page_idx);
        }
        if (slot + 1 < g_page_cnt)
        {
            UI_DBG("[ui] encoder turn +1: page %d -> %d\r\n", g_page_idx,
                   deck_of_slot(slot + 1));
            pager_go(deck_of_slot(slot + 1), LV_ANIM_ON);
        }
    }
    else
    {
        if (slot == 0)
        {
            deck_rotate(-1);
            slot = slot_of_deck(g_page_idx);
        }
        if (slot > 0)
        {
            UI_DBG("[ui] encoder turn -1: page %d -> %d\r\n", g_page_idx,
                   deck_of_slot(slot - 1));
            pager_go(deck_of_slot(slot - 1), LV_ANIM_ON);
        }
    }
}

void sys_ui_encoder_event(int type, int32_t delta, uint32_t held_ms)
{
    /* 当前页面先表态（返回非零 = 交还）。 */
    if (page_encoder(type, delta, held_ms))
    {
        return;
    }

    /* 框架：转动 = 左右切换一级界面。按下 / 单击 / 连击 / 长按目前没有
     * 系统级含义，页面不要就丢掉。 */
    if (type == SYS_ENCODER_ROTATE && delta != 0)
    {
        UI_DBG("[ui] enc rotate %d\r\n", (int)delta);
        encoder_turn(delta);
    }
}

int sys_ui_click_blocked(void)
{
    return click_blocked();
}



/*----------------------------------------------------------------------------
 * 主界面（第 0 页）
 *--------------------------------------------------------------------------*/
/* 这一页只有两层：空状态提示（链表为空、节点加载失败或 JS 脚本自行退出
 * 时显示）和内容层（C 主界面画进去，JS 主界面也画进去）。任何时刻恰好
 * 一层可见。 */
void build_home(void)
{
    lv_obj_t *page = make_page(0);
    lv_obj_t *lbl;

    g_home_layer = make_layer(page);
    lv_obj_add_flag(g_home_layer, LV_OBJ_FLAG_HIDDEN);

    g_home_empty = make_layer(page);
    make_panel(g_home_empty, 0, 0, SCREEN_W, SCREEN_H, C_BG_BOT, 0);

    lbl = make_label(g_home_empty, "没有主界面", &lv_font_sys_22, C_TEXT);
    lv_obj_align(lbl, LV_ALIGN_CENTER, 0, -34);

    {
        char        hint[96];
        const char *dir = sys_home_dir();

        /* 目录由产品给出，框架不知道它叫什么。 */
        if (dir[0] != '\0')
        {
            snprintf(hint, sizeof(hint), "把主界面脚本放到\n%s\n后重新启动",
                     dir);
        }
        else
        {
            snprintf(hint, sizeof(hint), "产品没有注册主界面");
        }
        lbl = make_label(g_home_empty, hint, &lv_font_sys_16, C_MUTED);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(lbl, LV_ALIGN_CENTER, 0, 26);
        lv_obj_set_width(lbl, 360);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_WRAP);
    }
}


/*----------------------------------------------------------------------------
 * 主界面选择器（长按主界面）
 *--------------------------------------------------------------------------*/
/* 选中一个节点：链表把它摘到表头（sys_home_select），然后回到第 0 页 ——
 * 主循环在那里物化新的表头节点。 */
static void cb_home_tile(lv_event_t *e)
{
    const sys_home_t *h = (const sys_home_t *)lv_event_get_user_data(e);

    if (click_blocked())
    {
        return;
    }
    if (h == NULL || sys_home_select(h) != 0)
    {
        sys_ui_toast("主界面已不存在");
        return;
    }
    sys_ui_show_home_screen();
    sys_ui_toast("已切换主界面");
}

/* 磁贴遍历整条链（以 next == NULL 结束）；当前的表头带描边。磁贴自己持有
 * 节点指针 —— 链表只在选择器打开时重载，那时磁贴已经没了。 */
static void build_home_tiles(void)
{
    const sys_home_t *head  = sys_home_first();
    int               count = sys_home_count();
    int               i;

    lv_obj_clean(g_home_grid);

    for (i = 0; i < count; i++)
    {
        const sys_home_t *h     = sys_home_at(i);
        lv_obj_t         *tile  = make_panel(g_home_grid, 0, 0, 110, 116,
                                             C_CARD, 20);
        lv_obj_t         *lbl   = make_label(tile,
                                             (h->name != NULL) ? h->name : "",
                                             &lv_font_sys_16, C_TEXT);
        char              logo[SYS_APP_LOGO_MAX];

        /* JS 主界面和 JS 小程序一样：目录里有 res/logo.png 就用它当图标，
         * 内置 C 节点（没有脚本路径）和没带 logo 的主界面用彩色圆盘 + 字形。 */
        if (h->script == NULL ||
            !sys_apps_logo(h->script, logo, sizeof(logo)))
        {
            lv_obj_t *disc  = make_panel(tile, 27, 14, 56, 56, h->color, 28);
            lv_obj_t *glyph = make_label(disc,
                                         (h->icon != NULL) ? h->icon : "",
                                         &lv_font_sys_22, 0xffffffffu);

            lv_obj_set_clickable(disc, false);
            lv_obj_center(glyph);
        }
        else
        {
            sys_ui_image(tile, logo, 29, 16, 52, 52, 12);
        }

        lv_obj_set_width(lbl, 100);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -12);

        if (h == head)
        {
            lv_obj_set_style_border_width(tile, 2, 0);
            lv_obj_set_style_border_color(tile, lv_color_hex(C_ACCENT), 0);
        }
        lv_obj_add_event_cb(tile, cb_home_tile, LV_EVENT_CLICKED, (void *)h);
    }

    if (count == 0)
    {
        lv_obj_t *lbl  = make_label(g_home_grid, "还没有主界面",
                                    &lv_font_sys_22, C_TEXT);
        lv_obj_t *hint = make_label(g_home_grid, "产品没有注册主界面",
                                    &lv_font_sys_16, C_MUTED);

        lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, 40);
        lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 84);
        lv_obj_set_width(hint, 320);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    }
}

static void build_home_picker(void)
{
    lv_obj_t *scr = make_screen();
    lv_obj_t *t;

    g_scr_home_select = scr;

    t = make_text(scr, "主界面", &lv_font_sys_22, C_TEXT, 0, 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 50);
    t = make_text(scr, "点击切换 · 右滑返回主界面", &lv_font_sys_16, C_MUTED,
                  0, 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 78);

    g_home_grid = lv_obj_create(scr);
    lv_obj_remove_style_all(g_home_grid);
    lv_obj_set_pos(g_home_grid, 60, 104);        /* 3 x 110 + 2 x 8，居中 */
    lv_obj_set_size(g_home_grid, 346, 252);
    lv_obj_set_style_bg_opa(g_home_grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(g_home_grid, 0, 0);
    lv_obj_set_style_pad_row(g_home_grid, 8, 0);
    lv_obj_set_style_pad_column(g_home_grid, 8, 0);
    lv_obj_set_flex_flow(g_home_grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(g_home_grid, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollbar_mode(g_home_grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(g_home_grid, LV_DIR_VER);
}

/*----------------------------------------------------------------------------
 * 应用外框（小程序）
 *--------------------------------------------------------------------------*/
static void cb_back(lv_event_t *e)
{
    (void)e;

    UI_DBG("[ui] back btn blocked=%d cb=%p view=%d\r\n", click_blocked(),
           (void *)g_on_back, (int)g_view);
    if (click_blocked())
    {
        return;
    }
    if (g_on_back != NULL)
    {
        g_on_back();
    }
}

/*----------------------------------------------------------------------------
 * 导航
 *--------------------------------------------------------------------------*/
/* JS 主界面脚本在返回之前独占 UI 任务。它运行期间发生的导航记录在这里，
 * 由 sys_ui_home_start() 在脚本停止后执行。C 主界面从不阻塞，返回 0。 */
int home_defer_leave(int pending)
{
    if (!home_view_is_js())
    {
        return 0;
    }
    g_home_pending = pending;
    /* 两条退出路径，和小程序一样：脚本在 sys.exited() 上循环并在本轮迭代
     * 结束时离开；引擎停止是给无视它的脚本的兜底（虚拟机只在每
     * JS_HALT_INTERVAL 次后向分支时检查一次，每轮睡眠 200 ms 的循环会
     * 比较慢）。 */
    sys_apps_force_exit();
#if (CONFIG_JS > 0)
    js_engine_request_stop();
#endif
    return 1;
}

/* 主界面是分页器的第 0 页 —— 也是唯一的页。只要框架没有被要求做别的，
 * 它就保留表头节点，所以从页面返回时主界面绝不会被换成空状态提示。 */

/* 已安装应用的入口路径属于 @p name 吗？文件夹应用是
 * "watch/apps/<name>/main.js"，单文件应用是 "watch/apps/<name>.js"。 */
static int app_path_named(const char *path, const char *name)
{
    const char *base = strrchr(path, '/');
    size_t      len;
    size_t      name_len = strlen(name);

    base = (base != NULL) ? base + 1 : path;
    len  = strlen(base);

    /* 文件夹应用的入口叫 "main.js"：用户说的名字是文件夹名，即它前面
     * 那一段。 */
    if (strcmp(base, "main.js") == 0)
    {
        const char *dir_end = base - 1;         /* "main.js" 前面的 '/' */
        const char *p;

        if (dir_end <= path)
        {
            return 0;
        }
        p = dir_end;
        while (p > path && p[-1] != '/')
        {
            p--;
        }
        return (size_t)(dir_end - p) == name_len &&
               strncmp(p, name, name_len) == 0;
    }
    if (len > 3 && strcmp(base + len - 3, ".js") == 0)
    {
        len -= 3;
    }
    return len == name_len && strncmp(base, name, name_len) == 0;
}

/* JS 主界面脚本里的 sys.open(name)：主界面的快应用图标。"apps" 打开产品
 * 指定为落点的页面（sys_page_set_return()）；其他名字按文件夹名
 * （"music"、"map"……）匹配已安装的小程序，并以页面磁贴相同的方式启动
 * 它。脚本独占 UI 任务，所以这里只记录要做的事并请求脚本停止；之后由
 * sys_ui_home_start() / 主循环执行。
 *
 * @return 成功 0，名字未知时 -1，没有 JS 主界面在运行时 -2（此时调用没有
 *         意义）。 */
int sys_ui_home_open(const char *name)
{
    sys_app_t apps[SYS_APP_MAX];
    int         count;
    int         i;

    if (name == NULL)
    {
        return -1;
    }
    if (!home_view_is_js())
    {
        return -2;
    }

    UI_DBG("[ui] home open '%s'\r\n", name);

    if (strcmp(name, "apps") == 0)
    {
        home_defer_leave(HOME_PEND_RETURN);
        return 0;
    }

    count = sys_apps_scan(apps, SYS_APP_MAX);
    for (i = 0; i < count; i++)
    {
        if (app_path_named(apps[i].path, name))
        {
            if (g_on_launch != NULL)
            {
                g_on_launch(i);
            }
            home_defer_leave(HOME_PEND_LAUNCH);
            return 0;
        }
    }
    return -1;
}

/* 回到空状态提示：链表为空、节点加载失败，或 JS 脚本自行退出。不自动
 * 换成链表里的另一个节点 —— 用户的选择必须可预测。
 *
 * 这里不改 g_view：边缘页面打开时脚本自行退出，路由仍属于那个页面。 */
static void home_show_empty(void)
{
    UI_DBG("[ui] home -> empty (page %d)\r\n", g_page_idx);
    lv_obj_add_flag(g_home_layer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_home_empty, LV_OBJ_FLAG_HIDDEN);
    g_home_start_req = 0;
}



/*----------------------------------------------------------------------------
 * 一级页面的预加载
 *
 * 「先建界面、后跑逻辑」分成两步：
 *
 *   预加载（空闲时）  用户停在某一页不动，主循环把左右相邻两页的界面建好。
 *                     C 页直接 build()；JS 页以「只跑界面」的方式启动 ——
 *                     脚本顶层照常把控件树建到那一页里，然后被挂起：帧不
 *                     泵、扬声器不给、也不挤掉屏幕上正在跑的应用。界面是
 *                     真实的 LVGL 对象，摆在那两页里，随分页器一起被画。
 *   唤醒（露出时）    页面被手指拉出来一点（甚至 1 像素），才恢复帧、开始
 *                     跑数据与逻辑。音乐就是在这时才开始出声。
 *
 * 于是滑动过程中一次启动脚本的阻塞都没有；落定时那一页也早就画好了。
 * 预加载起来的应用归这一页管：滑走时挂起（界面留着、帧与声音停），滑回来
 * 立刻是它；一直滑到离它两页以外，空闲时再结束它。用户要是从应用网格
 * 真的把它打开了，它就转成普通的后台应用，离开这一页时按「本来就在跑」
 * 收回后台（控制中心留 chip），不再归这一页管。
 *--------------------------------------------------------------------------*/














/*----------------------------------------------------------------------------
 * 边缘页面：策略
 *--------------------------------------------------------------------------*/
/* 应用要接管面板了：记下它来临之前用户站在哪儿。 */
static void app_origin_capture(void)
{
    if (g_view == VIEW_APP)
    {
        return;                 /* 已经在应用里：这不是新的来源 */
    }
    if (g_view == VIEW_EDGE)
    {
        /* 启动分两步（先让页面归位，主循环才真正拉起应用），第二步时页面
         * 已经收起 —— 别把第一步记下的来源冲掉。 */
        if (g_back_from_edge)
        {
            return;
        }
        g_back_from_edge = 1;
        g_back_page      = g_page_idx;
        return;
    }
    g_back_from_edge = 0;
    g_back_page      = g_page_idx;
}

void edges_park(void)
{
    app_origin_capture();

    g_edge_drag = SYS_PAGE_NONE;
    if (g_edge_view != SYS_PAGE_NONE)
    {
        sys_page_hide((sys_page_id_t)g_edge_view);
        g_edge_view = SYS_PAGE_NONE;
    }
    edge_park_all();
}

/* 把 @p id 拉到前面。拖动可能已把它拉出一部分；只为剩下的部分做动画。 */
static void edge_open(int id)
{
    int other;

    if (id < 0 || id >= SYS_PAGE_COUNT || !edge_exists(id))
    {
        return;
    }

    /* 已经开着了就别再开一次：sys_page_show() 是"页面重新进入视野"的信号，
     * C 页面在其中重置自己的状态（通知列表回到顶部）。在列表滚到头继续
     * 拉、松手弹回这类"本来就是开着"的收尾里，重新 show 会把用户刚滚到
     * 的位置丢掉。 */
    if (g_view == VIEW_EDGE && g_edge_view == id && edge_cur(id) == 0)
    {
        return;
    }

    /* 一次一个页面：另一个页面正在做的事先归位。 */
    for (other = 0; other < SYS_PAGE_COUNT; other++)
    {
        if (other != id && edge_target(other) != edge_parked(other))
        {
            if (g_edge_view == other)
            {
                sys_page_hide((sys_page_id_t)other);
                g_edge_view = SYS_PAGE_NONE;
            }
            edge_slide(other, edge_parked(other), 0);
        }
    }

    sys_overlay_toast_clear();
    UI_DBG("[ui] open edge %d (page %d view %d)\r\n", id, g_page_idx,
           (int)g_view);
    g_view    = VIEW_EDGE;
    g_edge_view = id;
    g_nav_ms  = SYS_HAL->now_ms();
    g_edge_ms = g_nav_ms;
    g_edge_last = id;
    edge_raise(id);
    sys_page_show((sys_page_id_t)id);
    edge_slide(id, 0, (edge_cur(id) != edge_parked(id)) ? EDGE_SLIDE_PART_MS
                                                       : EDGE_SLIDE_MS);
}

/* 把前面的页面收回去。只有页面能被关闭：其他东西（应用、选择器）保持它
 * 所在的视图。 */
static void edge_close(void)
{
    int was = g_edge_view;

    if (g_view != VIEW_EDGE || was == SYS_PAGE_NONE)
    {
        return;
    }

    UI_DBG("[ui] close edge %d (page %d slot %d off %d)\r\n", was, g_page_idx,
           (int)(lv_obj_get_scroll_x(g_pager) / SCREEN_W), g_page_off);
    sys_overlay_toast_clear();
    g_view      = VIEW_HOME;
    g_edge_view = SYS_PAGE_NONE;
    g_nav_ms    = SYS_HAL->now_ms();
    g_edge_ms   = g_nav_ms;
    g_edge_last = was;
    edge_slide(was, edge_parked(was), NAV_MS);
    sys_page_hide((sys_page_id_t)was);

    /* 主界面即将重新进入视野：如果它的内容被拆掉了就重新物化（打开页面
     * 会拆掉它，关闭页面不经过 goto_page()，所以别的路径不会重启它）。 */
    if (g_page_idx == 0 && home_available() && g_home_live == NULL &&
        !home_view_is_js())
    {
        home_view_request_start();
    }
}

void goto_page(int idx, lv_screen_load_anim_t anim)
{
    int id;

    if (idx < 0)
    {
        idx = g_page_cnt - 1;
    }
    if (idx >= g_page_cnt)
    {
        idx = 0;
    }

    sys_overlay_toast_clear();
    /* 页面覆盖主界面；去某个页面时先把它们收起来。 */
    for (id = 0; id < SYS_PAGE_COUNT; id++)
    {
        if (edge_exists(id) && edge_on_screen(id))
        {
            if (g_edge_view == id)
            {
                sys_page_hide((sys_page_id_t)id);
                g_edge_view = SYS_PAGE_NONE;
            }
            edge_slide(id, edge_parked(id), 0);
        }
    }
    UI_DBG("[ui] goto page %d (from %d)\r\n", idx, g_page_idx);
    g_page_idx = idx;
    g_view = VIEW_HOME;
    g_nav_ms = SYS_HAL->now_ms();
    deck_settle(idx);

    if (lv_screen_active() != g_scr_root)
    {
        /* 从应用或选择器返回：整个分页器滑入，所以先把它放到正确的页面
         * 再出现。anim 为 NONE 时必须真的立刻切过去：调用方往往紧接着就
         * 删掉应用屏幕，而 lv_screen_load_anim() 在 time 非 0 时会把切屏
         * 排进动画，屏幕删掉时就没有活动屏幕了。 */
        pager_go(idx, LV_ANIM_OFF);
        if (anim == LV_SCREEN_LOAD_ANIM_NONE)
        {
            lv_screen_load(g_scr_root);
        }
        else
        {
            lv_screen_load_anim(g_scr_root, anim, NAV_MS, 0, false);
        }
    }
    else
    {
        pager_go(idx, (anim == LV_SCREEN_LOAD_ANIM_NONE) ? LV_ANIM_OFF
                                                        : LV_ANIM_ON);
    }
}

/* 长按主界面。JS 主界面脚本运行时与其他导航一样延迟处理，因为脚本独占
 * 屏幕；C 主界面立即继续。 */
static void show_home_picker(void)
{
    if (home_defer_leave(HOME_PEND_PICKER))
    {
        return;
    }

    /* 主界面让开（只 hide + 标记待清理，见 home_teardown()）。 */
    home_teardown();
    /* 「链表重新加载」：内置节点 + 重扫产品的索引目录，尾节点重新以 NULL
     * 收尾，再按 home_cfg 把选中的节点摘到表头。 */
    sys_home_reload();

    build_home_tiles();
    sys_overlay_toast_clear();
    UI_DBG("[ui] open home picker\r\n");
    g_view = VIEW_HOME_SELECT;
    g_nav_ms = SYS_HAL->now_ms();
    lv_screen_load_anim(g_scr_home_select, LV_SCREEN_LOAD_ANIM_MOVE_LEFT,
                        NAV_MS, 0, false);
}

static void app_back(void)
{
    if (g_on_back != NULL)
    {
        g_on_back();
    }
}

/*----------------------------------------------------------------------------
 * 主界面
 *--------------------------------------------------------------------------*/
/* 让主界面让开：C 节点收起，内容层待清理。不在这里 lv_obj_clean()：这根
 * 手指可能正按在内容层的某个控件上，LVGL 还在处理它的事件树。真正清空
 * 延到下一次物化（home_content_begin()）。 */
void home_teardown(void)
{
    if (g_home_live == NULL)
    {
        return;
    }
    if (g_home_live->kind == SYS_HOME_C && g_home_live->hide != NULL)
    {
        g_home_live->hide();
    }
    g_home_live = NULL;
    g_home_clean_pending = 1;
    if (g_home_view == HOME_VIEW_C)
    {
        home_view_set(HOME_VIEW_IDLE);
    }
}

/* 内容层准备给主界面用：需要时先清空，然后露出内容层、收起空提示。 */
static void home_content_begin(void)
{
    if (g_home_clean_pending)
    {
        lv_obj_clean(g_home_layer);
        g_home_clean_pending = 0;
    }
    lv_obj_remove_flag(g_home_layer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_home_empty, LV_OBJ_FLAG_HIDDEN);
}

int sys_ui_home_needs_start(void)
{
    /* g_home_start_req 的生命期超过在主界面上启动的应用（HOME_PEND_LAUNCH
     * 会保留它，让主界面在应用关闭后回来）；视图决定那一刻何时到来。
     * 它只由「进入视野 / 选择完成」置位，所以脚本自行退出后不会无限
     * 重启。 */
    return g_home_start_req && g_home_live == NULL && !home_view_is_js() &&
           home_in_sight() && sys_home_first() != NULL;
}



#if (CONFIG_JS > 0)
/* JS 主界面：索引目录里的阻塞脚本，运行到框架要求它停止。从主循环调用，
 * 绝不在 LVGL 回调内部调用，因为只要它在屏幕上，脚本就会阻塞任务。 */
static void home_start_js(const sys_home_t *h)
{
    char     path[128];
    char     name[40];
    js_app_t js;
    int      pending;
    int      rc;
    int      fresh;

    /* 先拷一份：下面的字符串属于链表里的扫描节点。 */
    snprintf(path, sizeof(path), "%s", (h->script != NULL) ? h->script : "");
    snprintf(name, sizeof(name), "%.*s", (int)sizeof(name) - 1,
             (h->name != NULL) ? h->name : path);

    if (path[0] == '\0' || js_app_load(&js, path, path, NULL) != 0)
    {
        SYS_HAL->log("[sys] home %s unreadable, showing the hint\r\n", path);
        home_show_empty();
        return;
    }

    SYS_HAL->log("[sys] home %s (%u bytes)\r\n", name, (unsigned)js.length);

    lv_obj_clean(g_home_layer);
    g_home_clean_pending = 0;
    lv_obj_remove_flag(g_home_layer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_home_empty, LV_OBJ_FLAG_HIDDEN);

    /* 常驻小程序可能正在后台运行并持有引用：此时引擎已经起来，只需清掉
     * 主界面自己的残留。 */
    fresh = !js_engine_up();
    if (js_engine_init() != 0)
    {
        js_app_free(&js);
        home_show_empty();
        return;
    }
    if (fresh)
    {
        (void)sys_bindings_init();
    }
    else
    {
        sys_bindings_ctx_reset(JS_ENGINE_OWNER_SYSTEM);
    }

    /* 脚本绘制在分页器的主界面页上，而不是屏幕上：边缘页面共用那个屏幕。 */
    js_bindings_lvgl_set_parent(g_home_layer);

    home_view_set(HOME_VIEW_JS);
    sys_apps_reset_exit();
    /* 没有看门狗：主界面在屏幕上多久就运行多久。脚本在 sys.exited() 上
     * 循环；js_engine_request_stop() 作为兜底中止它。 */
    rc = js_engine_run(js.data, js.length, 0);
    home_view_set(HOME_VIEW_IDLE);
    sys_apps_reset_exit();
    js_bindings_lvgl_set_parent(NULL);

    /* 只清理主界面自己的值：常驻小程序在同一个引擎里，保留它们自己的。 */
    sys_bindings_deinit_app(JS_ENGINE_OWNER_SYSTEM);
    /* 主界面从不占用扬声器或视频设备，但隐藏的小程序可能占用：拆除主界面
     * 引擎不能停掉它的曲目或卸载它的片段。 */
    js_bindings_audio_keep_alive(sys_sessions_media_active());
    js_bindings_video_keep_alive(sys_sessions_video_active());
    js_engine_deinit();
    js_app_free(&js);

    /* 主界面的控件即将消失：丢弃指向它们的句柄（后面的应用可能仍让引擎
     * 保持运行）。 */
    js_bindings_lvgl_forget_app(JS_ENGINE_OWNER_SYSTEM);
    lv_obj_clean(g_home_layer);
    lv_obj_add_flag(g_home_layer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_home_empty, LV_OBJ_FLAG_HIDDEN);

    pending = g_home_pending;
    g_home_pending = HOME_PEND_NONE;

    if (pending == HOME_PEND_NONE)
    {
        /* 脚本没有被要求就结束了 —— 运行时错误或显式退出。显示提示而不是
         * 留下空白页面，也不自动换一个节点。 */
        SYS_HAL->log("[sys] home ended on its own (rc %d)\r\n", rc);
        home_show_empty();
        return;
    }

    UI_DBG("[ui] home stopped -> pending %d\r\n", pending);

    switch (pending)
    {
        case HOME_PEND_LAUNCH:
            /* 在页面上选了某个小程序。UI 任务回来后主循环会启动它；主界面
             * 保持就绪，等应用关闭后再回来。 */
            home_view_request_start();
            break;
        case HOME_PEND_RETURN:
            sys_ui_show_return_page();
            break;
        case HOME_PEND_PICKER:
            show_home_picker();
            break;
        case HOME_PEND_DECK:
            /* 用户在一级页面编辑器里改了链表：现在脚本已经停了，重建。 */
            deck_pager_rebuild();
            break;
        default:
            break;
    }
}

#else /* !CONFIG_JS */
/* 没有 JS：主界面只能是 C 节点（扫描时 js: 行会被丢掉）。走到这里说明
 * 链表里出现了不该有的节点，显示提示而不是空白页。 */
static void home_start_js(const sys_home_t *h)
{
    (void)h;
    home_show_empty();
}
#endif

/* 物化表头节点。C 节点画完就返回（主循环继续）；JS 节点阻塞到它被停止。 */
void sys_ui_home_start(void)
{
    const sys_home_t *h;

    g_home_start_req = 0;

    h = sys_home_first();
    if (h == NULL)
    {
        home_show_empty();
        return;
    }

    if (h->kind == SYS_HOME_C)
    {
        home_content_begin();
        if (h->build != NULL)
        {
            h->build(g_home_layer);
        }
        if (h->show != NULL)
        {
            h->show();
        }
        g_home_live = h;
        home_view_set(HOME_VIEW_C);
        return;
    }

    home_start_js(h);
}

/*----------------------------------------------------------------------------
 * 手势路由
 *--------------------------------------------------------------------------*/
/* 手势是否从面板某条边缘的带内开始？带是该边缘处面板的十分之一
 * （EDGE_PULL_X / EDGE_PULL_Y）。停在屏幕外的页面只能从它自己的边缘拉
 * 入 —— 左侧从左边、顶部从上方、底部从下方 —— 所以从主界面中间开始的滑动
 * 什么也不做，而不是召唤一个页面。已经在屏幕上的页面忽略这条：把它推回
 * 去在任何位置都有效。 */
/* 边缘页面属于主界面：只有停在第 0 页时手势才拉起控制中心 / 通知 / 应用
 * 列表。一级页面（分页器第 1..N 页）上横向是翻页、纵向是那一页应用自己的
 * 控件，边缘手势一概不响应。 */
static int edge_pages_available(void)
{
    return g_page_idx == 0 && g_ink_page == 0;
}

static int press_from_edge(int id)
{
    switch (id)
    {
        case SYS_PAGE_EDGE_TOP:     return sys_input_y0() <= EDGE_PULL_Y;
        case SYS_PAGE_EDGE_BOTTOM:  return sys_input_y0() >= SCREEN_H - EDGE_PULL_Y;
        case SYS_PAGE_EDGE_LEFT:    return sys_input_x0() <= EDGE_PULL_X;
        default:                    return 0;
    }
}

/* 主界面由分页器自己移动（LVGL 滚动），所以这里只有仍是真正屏幕的那些屏
 * 幕需要滑动处理。 */
static void swipe_horizontal(int32_t dx)
{
    switch (g_view)
    {
        case VIEW_HOME:
            /* 主界面是唯一的页面：右滑是表冠键的触摸替代，但只有当拉动从左
             * 边缘开始时才算，因为页面实际住在那里。一级页面在前时这是普通
             * 的翻页手势，不是拉页面。 */
            if (dx > 0 && edge_pages_available() &&
                press_from_edge(SYS_PAGE_EDGE_LEFT))
            {
                edge_open(SYS_PAGE_EDGE_LEFT);
            }
            break;

        case VIEW_EDGE:
            /* 左页从左边缘进来，所以按原路回去。（正常情况这根手指归拖动
             * 所有 —— 见 edge_left_owner()；这是轮询从未捕获的手势的兜
             * 底。） */
            if (g_edge_view == SYS_PAGE_EDGE_LEFT && dx < 0)
            {
                edge_close();
            }
            break;

        case VIEW_HOME_SELECT:
            if (dx > 0)
            {
                goto_page(0, LV_SCREEN_LOAD_ANIM_MOVE_RIGHT);
            }
            break;

        case VIEW_APP:
            /* 小程序拥自己屏幕的中部：视频播放器用左右滑动快进/快退，所以
             * 右滑只有在起始于首页来的方向 —— 左边缘 —— 时才表示"返回"，
             * 与主界面完全一样。否则这次滑动属于脚本（它通过 LVGL 收到），
             * 退出对话框会在快进途中弹出来。 */
            if (dx > 0 && press_from_edge(SYS_PAGE_EDGE_LEFT))
            {
                app_back();
            }
            break;

        default:
            break;
    }
}

/* 垂直手势属于哪个页面：SYS_PAGE_NONE，或顶 / 底槽位之一。
 *
 * 仍（部分）在屏幕上的页面拥有它，无论 g_view 说什么。这很重要：关闭页面
 * 的滑动会立刻把 g_view 停回主界面，而页面本身要 NAV_MS 才离开 —— 在这个
 * 窗口内开始的手势不能被读成"在主界面上，拉另一个页面进来"，而正是这一点
 * 让在一个页面上的上滑拉出了另一个页面。 */
static int edge_vertical_owner(int32_t dy)
{
    int on_screen = SYS_PAGE_NONE;

    /* 页面属于主界面页面，而不属于应用。应用或主界面选择器在时，那里的垂直拖
     * 动是应用自己的事。 */
    if (g_view != VIEW_HOME && g_view != VIEW_EDGE)
    {
        return SYS_PAGE_NONE;
    }

    if (edge_on_screen(SYS_PAGE_EDGE_TOP))
    {
        on_screen = SYS_PAGE_EDGE_TOP;
    }
    else if (edge_on_screen(SYS_PAGE_EDGE_BOTTOM))
    {
        on_screen = SYS_PAGE_EDGE_BOTTOM;
    }
    if (on_screen != SYS_PAGE_NONE)
    {
        return on_screen;
    }
    /* 两个都停靠：只有主界面能拉起一个 —— 而且必须是第 0 页：一级页面
     * 上纵向滑动属于那一页自己的控件。 */
    if (g_view != VIEW_HOME || !edge_pages_available())
    {
        return SYS_PAGE_NONE;
    }
    /* 页面刚移动过 —— 打开、关闭，或在一次没有结果的拉动后弹回。紧接着的
     * 滑动属于那次手势，所以它不能再拉起另一个页面：把一个页面滑走后，再
     * 滑一次并不是请求另一条边缘上的页面。把同一个页面拉回来仍然允许，那
     * 本来就是这根手指在做的事。 */
    {
        int want = (dy > 0) ? SYS_PAGE_EDGE_TOP : SYS_PAGE_EDGE_BOTTOM;

        if ((uint32_t)(SYS_HAL->now_ms() - g_edge_ms) < SHEET_SETTLE_MS &&
            want != g_edge_last)
        {
            return SYS_PAGE_NONE;
        }
        /* 只有边缘拉动才会拉起页面，手机就是这样。从顶部向下拉把顶页拉
         * 入，从底部向上拉把底页拉入；主界面中间的滑动属于主界面。 */
        return press_from_edge(want) ? want : SYS_PAGE_NONE;
    }
}

static void swipe_vertical(int32_t dy)
{
    int id = edge_vertical_owner(dy);

    if (id != SYS_PAGE_NONE)
    {
        /* 把页面往它自己的边缘推会关闭它。 */
        int closing = (id == SYS_PAGE_EDGE_TOP) ? (dy < 0) : (dy > 0);

        if (closing)
        {
            if (g_view != VIEW_EDGE)
            {
                g_view      = VIEW_EDGE;
                g_edge_view = id;
            }
            edge_close();
        }
        else if (edge_target(id) != 0)
        {
            edge_open(id);      /* 从半关闭状态拉回打开 */
        }
        return;
    }

    /* 屏幕上没有页面，但视图仍声称有一个。 */
    if (g_view == VIEW_EDGE && g_edge_view != SYS_PAGE_NONE)
    {
        int closing = (g_edge_view == SYS_PAGE_EDGE_TOP) ? (dy < 0) : (dy > 0);

        if (closing)
        {
            edge_close();
        }
    }
}

/* 拉动页面后松开。手指把它带过面板的十分之一，或以快于 SHEET_FLING_PX_S
 * 的速度甩出时，页面就完成它正朝向的滑动 —— 等到一半位置意味着普通滑动
 * 总是弹回打开状态。 */
static void edge_release(int id)
{
    int32_t  travel;
    int32_t  toward;        /* > 0：向关闭方向拉，< 0：拉回打开 */
    uint32_t held;
    int32_t  speed;         /* 整个手势的 px/s */
    int32_t  done;
    int      was_open;
    int      open;

    if (!edge_exists(id))
    {
        return;
    }

    travel   = edge_target(id) - edge_base(id);
    toward   = (id == SYS_PAGE_EDGE_BOTTOM) ? travel : -travel;
    was_open = (edge_base(id) == 0);
    done     = (id == SYS_PAGE_EDGE_LEFT) ? SHEET_DONE_X : SHEET_DONE_Y;
    held     = sys_input_held_ms();
    speed    = (held > 0) ? (int32_t)((abs(travel) * 1000) / (int32_t)held) : 0;

    if (toward > done || (toward > SWIPE_MIN && speed >= SHEET_FLING_PX_S))
    {
        open = 0;           /* 够远，或被甩出：完成关闭 */
    }
    else if (-toward > done ||
             (-toward > SWIPE_MIN && speed >= SHEET_FLING_PX_S))
    {
        open = 1;           /* 拉回打开：完成打开 */
    }
    else
    {
        open = was_open;    /* 移动很短：回到原来的状态 */
    }

    UI_DBG("[ui] edge release %d pos=%d travel=%d speed=%d open=%d\r\n",
           id, (int)edge_target(id), (int)travel, (int)speed, open);

    if (open)
    {
        edge_open(id);
    }
    else
    {
        /* 无论从哪个方向来都关闭它。 */
        g_view      = VIEW_EDGE;
        g_edge_view = id;
        edge_close();
    }
}

/*----------------------------------------------------------------------------
 * 触摸冒泡：控件 -> 外层控件 -> 页面 -> 框架
 *--------------------------------------------------------------------------*/
/* 控件级的 C 回调（sys_ui_on_touch）。脚本控件走 js_bindings_lvgl_touch，
 * 两边的返回值语义相同；框架按"里层先、外层后"的顺序把它们和其它层一起
 * 问过去。 */
typedef struct
{
    lv_obj_t        *obj;
    sys_ui_touch_fn  fn;        /* NULL = 空槽（控件被删时清在这里） */
} touch_cb_t;

/* 按需增长：产品注册多少个控件就多大，没有固定上限；空槽复用。 */
static touch_cb_t *g_touch_cb;
static int         g_touch_cb_cap;

/* 控件被删掉时把登记一起撤掉，免得回调表里留下悬空指针。 */
static void cb_touch_deleted(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_current_target(e);
    int       i;

    for (i = 0; i < g_touch_cb_cap; i++)
    {
        if (g_touch_cb[i].fn != NULL && g_touch_cb[i].obj == obj)
        {
            g_touch_cb[i].fn  = NULL;
            g_touch_cb[i].obj = NULL;
        }
    }
}

/* 找一个空槽，没有就扩容。@return 槽位；内存不够时 -1。 */
static int touch_slot_alloc(void)
{
    touch_cb_t *grown;
    int         i;

    for (i = 0; i < g_touch_cb_cap; i++)
    {
        if (g_touch_cb[i].fn == NULL)
        {
            return i;
        }
    }

    /* 扩容走 wsnOS 的堆：框架跟硬件无关，不该碰 libc 的堆。
     * wsn_mem 没有 realloc，就"新分配 -> 拷 -> 释放旧的"。 */
    grown = (touch_cb_t *)wsn_mem_alloc(
        (WSN_U32)((g_touch_cb_cap + 8) * sizeof(touch_cb_t)));
    if (grown == NULL)
    {
        return -1;
    }
    if (g_touch_cb != NULL)
    {
        memcpy(grown, g_touch_cb,
               (size_t)g_touch_cb_cap * sizeof(touch_cb_t));
        wsn_mem_free((WSN_U8 **)&g_touch_cb);
    }
    g_touch_cb = grown;
    for (i = g_touch_cb_cap; i < g_touch_cb_cap + 8; i++)
    {
        g_touch_cb[i].obj = NULL;
        g_touch_cb[i].fn  = NULL;
    }
    i = g_touch_cb_cap;
    g_touch_cb_cap += 8;
    return i;
}

void sys_ui_on_touch(lv_obj_t *obj, sys_ui_touch_fn fn)
{
    int slot;
    int i;

    if (obj == NULL)
    {
        return;
    }
    for (i = 0; i < g_touch_cb_cap; i++)
    {
        if (g_touch_cb[i].fn != NULL && g_touch_cb[i].obj == obj)
        {
            g_touch_cb[i].fn = fn;      /* 重新登记 / 注销（fn == NULL） */
            return;
        }
    }
    if (fn == NULL)
    {
        return;                         /* 注销一个没登记过的：无事可做 */
    }
    slot = touch_slot_alloc();
    if (slot < 0)
    {
        SYS_HAL->log("[ui] touch callback: out of memory\r\n");
        return;
    }
    lv_obj_add_event_cb(obj, cb_touch_deleted, LV_EVENT_DELETE, NULL);
    g_touch_cb[slot].obj = obj;
    g_touch_cb[slot].fn  = fn;
}

/* 表冠步进（sys_interface.h）：有界 + 缓停的滚动。参数和脚本的
 * lv.scroll_step() 完全对应（默认步长也一样）—— 一层是 C 页面用，一层
 * 是脚本用，绑定层不能依赖框架，所以实现各写一份、语义保持一致。 */
int sys_ui_encoder_scroll(lv_obj_t *scroll, int32_t detents,
                          int32_t step_px, int reverse)
{
    int32_t dy;

    if (scroll == NULL)
    {
        return 0;
    }
    if (detents == 0)
    {
        return 1;
    }
    if (step_px <= 0)
    {
        step_px = SYS_ENCODER_SCROLL_STEP;
    }

    /* LVGL 的 scroll_by：dy 为负 = 往下滚。默认（reverse = 0）正转 = 往下。 */
    dy = detents * step_px;
    if (reverse != 0)
    {
        dy = -dy;
    }
    lv_obj_scroll_by_bounded(scroll, 0, -dy, LV_ANIM_ON);
    return 1;
}

/* 问一个控件的 C 回调。
 *
 * C 回调的约定和脚本一样（见 sys_ui_on_touch）：返回非零 = 交给外层，
 * 返回 0 = 归我。这里统一翻译成 JS_TOUCH_* 那一套编码，walk 里只认一套：
 *
 *   C 回调返回 0   → JS_TOUCH_CONSUMED（0 = false） 到此为止
 *   C 回调返回非 0 → JS_TOUCH_PASS    （1 = true ） 交给外层
 *   没登记         → JS_TOUCH_NONE   （-1）         跳过
 *
 * 和 C 的真值语义一致：walk 里读到 0 就是"假 / 消费"，非 0 就是"真 / 放行"。 */
static int control_touch(lv_obj_t *obj, int ev, int32_t x, int32_t y)
{
    int i;

    for (i = 0; i < g_touch_cb_cap; i++)
    {
        if (g_touch_cb[i].fn != NULL && g_touch_cb[i].obj == obj)
        {
            return g_touch_cb[i].fn(obj, ev, x, y) ? JS_TOUCH_PASS
                                                   : JS_TOUCH_CONSUMED;
        }
    }
    return JS_TOUCH_NONE;
}

#if (CONFIG_JS > 0)
/* 框架的触摸事件 -> LVGL 事件码（脚本控件的回调按 LVGL 的码登记）。 */
static int touch_code(int ev)
{
    return (ev == SYS_TOUCH_PRESS) ? LV_EVENT_PRESSED
           : (ev == SYS_TOUCH_MOVE) ? LV_EVENT_PRESSING
                                    : LV_EVENT_RELEASED;
}
#endif

/* 一层一层往外送：每一层可以表态，返回 false（0）就当场截住，外层 ——
 * 包括框架 —— 什么都不用再做；返回 true（非零）或不表态就把这次触摸交给
 * 下一层。全部放行时框架照常处理（翻页、拉页面、长按）。
 *
 * 层内的顺序是"里层先、外层后"，这也是 LVGL 自己发事件的顺序：手指按在哪
 * 个控件上，哪个控件最先收到。区别在于 LVGL 只发给被按下的那个对象，而
 * 这里会顺着父链把注册过回调的每一层都问到。
 *
 * 每一层控件都可以注册触摸回调：C 用 sys_ui_on_touch()，脚本用
 * lv.on(h, "press"/"move"/"release", fn)。没有"整页"这一层 —— 页面需要
 * 整页否决时，在页面根部放一块铺满的可点面板并注册回调即可。
 *
 * 返回值在这里统一成 JS_TOUCH_*（定义在 js_bindings_lvgl.h）：
 *
 *   脚本 return false  /  C 回调 return 0  →  JS_TOUCH_CONSUMED (0) 停
 *   脚本 return true   /  C 回调 return 非0 →  JS_TOUCH_PASS     (1) 继续
 *   没注册                                   →  JS_TOUCH_NONE    (-1) 跳过
 *
 * @return 1 = 有层参与且都放行（框架按常规处理）；
 *         -1 = 没有任何一层参与（同上，静态声明仍然有效）。
 *         被截住时在上报 verdict 之后直接 return 1，见下面各分支。
 */
static int touch_report(int ev, int32_t x, int32_t y)
{
    lv_obj_t *obj = sys_input_pressed_obj();
    lv_obj_t *scr = (obj != NULL) ? lv_obj_get_screen(obj) : NULL;
    int       participated = 0;
    int       r;

    for (; obj != NULL; obj = lv_obj_get_parent(obj))
    {
        r = control_touch(obj, ev, x, y);
        if (r == JS_TOUCH_CONSUMED)               /* C 回调返回 0（"归我"） */
        {
            sys_input_verdict(0);                 /* 0 = false = 消费       */
            return 1;
        }
        if (r == JS_TOUCH_PASS)                   /* C 回调返回非 0（"交出去"） */
        {
            participated = 1;                     /* 1 = true = 放行        */
        }

#if (CONFIG_JS > 0)
        r = js_bindings_lvgl_touch(obj, touch_code(ev), x, y);
        if (r == JS_TOUCH_CONSUMED)               /* 脚本写了 return false  */
        {
            sys_input_verdict(0);
            return 1;
        }
        if (r == JS_TOUCH_PASS)                   /* 脚本写了 return true   */
        {
            participated = 1;
        }
#else
        (void)r;
#endif

        if (obj == scr)
        {
            break;
        }
    }

    if (participated)
    {
        sys_input_verdict(1);   /* 参与过的层都回了 true：框架照常处理 */
    }
    return participated ? 1 : -1;
}

/* 手指按在一个可滚动容器里时，这次拖动算谁的（装进 sys_input，见
 * sys_input_set_scroll_cb）。
 *
 * 全框架只有这一个地方回答这个问题 —— 之前它散在三处：拖动轮询里的
 * yield_drag 检查、松开路径里对 lv_indev_get_scroll_obj() 的一串启发式、
 * 以及每个页面各自的例外。判据只看几何：容器朝这个方向还有内容可滚，
 * 拖动就归它；滚到头（比如通知列表已经在顶部再往下拉）就归框架，于是
 * 那一下变成了收页面的手势。容器本身是按下那一刻由 sys_input 记下的
 * （见 sys_input.c 的 scan_scrollable）。
 *
 * 分页器不在此列：翻页 / 拉边缘页面归框架，判据在 edge_left_owner() 和
 * swipe_horizontal() 里。 */
static int scroll_owns_drag(lv_obj_t *so, int32_t dx, int32_t dy)
{
    if (so == NULL || so == g_pager)
    {
        return 0;
    }

    if (abs(dx) > abs(dy))
    {
        if ((lv_obj_get_scroll_dir(so) & LV_DIR_HOR) == 0)
        {
            return 0;           /* 竖直列表不吃横向滑动 */
        }
        return (dx < 0) ? (lv_obj_get_scroll_right(so) > 0)
                        : (lv_obj_get_scroll_left(so) > 0);
    }
    if ((lv_obj_get_scroll_dir(so) & LV_DIR_VER) == 0)
    {
        return 0;
    }
    /* 朝这个方向还有内容可滚就归列表；滚到头就归框架（收页面）。 */
    return (dy < 0) ? (lv_obj_get_scroll_bottom(so) > 0)
                    : (lv_obj_get_scroll_top(so) > 0);
}

/* 手指正在垂直拉哪个页面（如果有）。 */
static int edge_drag_dir(int32_t dx, int32_t dy)
{
    if (abs(dy) <= abs(dx))
    {
        return SYS_PAGE_NONE;
    }
    return edge_vertical_owner(dy);
}

/* 水平拖动属于左页吗？
 *
 * （部分）在屏幕上的页面拥有所有水平拖动 —— 它就是这样被推回去的。停靠
 * 时，只有从面板左侧十分之一以内开始的向右拖动才会把它拉入。 */
static int edge_left_owner(int32_t dx)
{
    if (!edge_exists(SYS_PAGE_EDGE_LEFT))
    {
        return 0;
    }
    /* 页面已经在屏幕上（哪怕只露出一半）：所有横向拖动都归它，把它推回
     * 去在任何位置都算数 —— 这条排在 nav_busy() 前面，否则刚拉出来就推
     * 回去的那一下会被当成翻页。 */
    if (edge_cur(SYS_PAGE_EDGE_LEFT) != edge_parked(SYS_PAGE_EDGE_LEFT))
    {
        return 1;
    }
    if (nav_busy())
    {
        return 0;
    }
    /* 只有第 0 页能把它拉出来；一级页面上的横向拖动是翻页。 */
    if (!edge_pages_available())
    {
        return 0;
    }
    /* 只有主界面拥有这个页面 —— 以及页面出来后的它自己。另一个页面在前，或
     * 应用在时，那里的横向拖动是那个表面自己的事。 */
    if (g_view != VIEW_HOME &&
        !(g_view == VIEW_EDGE && g_edge_view == SYS_PAGE_EDGE_LEFT))
    {
        return 0;
    }
    /* 手势必须*开始*于主界面或打开的页面。 */
    if (sys_input_tag() != VIEW_HOME &&
        !(sys_input_tag() == VIEW_EDGE && g_edge_view == SYS_PAGE_EDGE_LEFT))
    {
        return 0;
    }
    if (edge_cur(SYS_PAGE_EDGE_LEFT) != edge_parked(SYS_PAGE_EDGE_LEFT))
    {
        return 1;
    }
    if (g_view != VIEW_HOME || dx <= 0)
    {
        return 0;
    }
    /* 停靠时：拉动必须从左边缘开始，因为页面住在那里。主界面中间的右滑不
     * 是对它的请求。 */
    if (!press_from_edge(SYS_PAGE_EDGE_LEFT))
    {
        return 0;
    }
    /* 横向滚动的列表已经由 scroll_owns_drag() 在 sys_input_takes() 里挡下
     * 了（分页器不在那条规则里 —— 它归框架）。 */
    return 1;
}

/* 手指按在屏幕上时把 LVGL 的刷新周期和指针读取周期都调快。
 *
 * 翻页时一帧只画一遍：一次指针读取把分页器挪到手指的新位置（并让它失效），
 * 下一次刷新把它画出来。两个周期都是 LV_DEF_REFR_PERIOD（16 ms），一次
 * 拖动就是「16 ms 读取 → 16 ms 刷新」串行叠加，再算上绘制本身，实测只有
 * ~30 帧/s。按住期间把两者都缩到 8 ms，同样的手势能稳定在 60 帧/s 附近。
 *
 * 只在按住期间这样跑：松手落定就恢复。空闲时刷新定时器不会画任何一帧
 * （没有失效区），所以恢复之后不耗 CPU；板上的触摸读取也不会一直按 125 Hz
 * 轮询。 */
#define PAGER_FAST_REFR_MS  8
#define PAGER_FAST_READ_MS  8
#define PAGER_IDLE_REFR_MS  LV_DEF_REFR_PERIOD
#define PAGER_IDLE_READ_MS  LV_DEF_REFR_PERIOD

static void pager_input_fast(int on)
{
    static int    applied = -1;
    lv_display_t *disp;
    lv_timer_t   *timer;

    if (applied == on)
    {
        return;
    }
    applied = on;

    disp = (g_indev != NULL) ? lv_indev_get_display(g_indev) : NULL;
    if (disp == NULL)
    {
        disp = lv_display_get_default();
    }
    if (disp != NULL)
    {
        timer = lv_display_get_refr_timer(disp);
        if (timer != NULL)
        {
            lv_timer_set_period(timer, (uint32_t)(on ? PAGER_FAST_REFR_MS
                                                    : PAGER_IDLE_REFR_MS));
        }
    }
    if (g_indev != NULL)
    {
        timer = lv_indev_get_read_timer(g_indev);
        if (timer != NULL)
        {
            lv_timer_set_period(timer, (uint32_t)(on ? PAGER_FAST_READ_MS
                                                    : PAGER_IDLE_READ_MS));
        }
    }
}

/* LVGL 只把 PRESSED/RELEASED（以及点击系列）转发给输入设备：
 * LV_EVENT_PRESSING 只发给被按下的控件，那可能是标签或脚本创建的控件。
 * 所以跟随手指的部分改为在这里轮询，比指针本身提前一个 tick。 */
static void drag_poll_cb(lv_timer_t *t)
{
    lv_point_t p;
    int32_t    dx;
    int32_t    dy;

    (void)t;

    if (!sys_input_pressed())
    {
        return;
    }

    lv_indev_get_point(g_indev, &p);

    /* 松开可能丢失：拖动中手指下的控件被删除时，LVGL 会重置 indev 并发送
     * PRESS_LOST 而不是 RELEASED，框架永远看不到。没有这一检查，页面会
     * 继续跟随一根已经不在的手指。 */
    if (lv_indev_get_state(g_indev) == LV_INDEV_STATE_RELEASED)
    {
        sys_input_end();
        pager_drag_cancel();
        if (g_edge_drag != SYS_PAGE_NONE)
        {
            int id = g_edge_drag;

            g_edge_drag = SYS_PAGE_NONE;
            if (id == SYS_PAGE_EDGE_LEFT)
            {
                edge_follow(id, p.x - sys_input_x0());
            }
            else
            {
                edge_follow(id, p.y - sys_input_y0());
            }
            g_gesture_ms = SYS_HAL->now_ms();
            edge_release(id);
        }
        return;
    }

    sys_input_move(p.x, p.y);
    /* 页面自己的触摸回调每个周期也会收到 MOVE（返回值同样有效）。 */
    (void)touch_report(SYS_TOUCH_MOVE, p.x, p.y);

    dx = sys_input_dx();
    dy = sys_input_dy();

    /* 这次触摸归应用（动态判定或控件声明）：框架不拉页面、不翻页。 */
    if (sys_input_takes(dx, dy))
    {
        return;
    }

    if (g_edge_drag != SYS_PAGE_NONE)
    {
        edge_follow(g_edge_drag,
                    (g_edge_drag == SYS_PAGE_EDGE_LEFT) ? dx : dy);
        return;
    }

    /* 从左边缘横向拖出就是左页。 */
    if (abs(dx) > abs(dy) && abs(dx) >= SHEET_DRAG_MIN && edge_left_owner(dx))
    {
        int id = SYS_PAGE_EDGE_LEFT;

        g_edge_drag = id;
        sys_input_mark_edge();
        edge_take(id);
        /* 这次不是翻页：把分页器的跟手撤掉，主界面停在原地。 */
        pager_drag_cancel();
        /* 从这里开始页面绘制在主界面之上，手指仍在拉它时视图就如此声称。 */
        g_view      = VIEW_EDGE;
        g_edge_view = id;
        edge_raise(id);
        UI_DBG("[ui] edge drag %d from %d (view %d)\r\n", id,
               (int)edge_base(id), (int)g_view);
        edge_follow(id, dx);
        return;
    }

    /* 主界面上的横向拖动：分页器自己跟手（不再交给 LVGL 的 scroll）。 */
    if (g_view == VIEW_HOME && abs(dx) > abs(dy) &&
        abs(dx) >= SHEET_DRAG_MIN)
    {
        pager_drag(dx);
        return;
    }

    if (abs(dy) < SHEET_DRAG_MIN || abs(dy) <= abs(dx))
    {
        return;
    }
    {
        int id = edge_drag_dir(dx, dy);

        if (id == SYS_PAGE_NONE)
        {
            return;
        }

        /* 滚动列表拿走了这次拖动的话，前面 sys_input_takes() 已经返回过
         * 了（唯一的判定点在 scroll_owns_drag()）。 */

        g_edge_drag     = id;
        sys_input_mark_edge();
        edge_take(id);
        /* 从这里开始页面绘制在主界面之上。 */
        edge_raise(id);
        g_view      = VIEW_EDGE;
        g_edge_view = id;
        UI_DBG("[ui] edge drag %d from y %d (age %u)\r\n", id,
               (int)edge_base(id),
               (unsigned)(SYS_HAL->now_ms() - g_edge_ms));
    }

    /* 跟随手指：页面边缘保持在它下面。 */
    edge_follow(g_edge_drag, dy);
}

static void indev_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t      p;

    if (code == LV_EVENT_PRESSED)
    {
        int32_t px = 0;
        int32_t py = 0;

        /* 从手指落下的位置测量拖动，而不是从平台在按下之后排队的最新
         * 采样。 */
        if (!lv_port_pointer_down_point(&px, &py))
        {
            lv_point_t now;

            lv_indev_get_point(g_indev, &now);
            px = now.x;
            py = now.y;
        }
        /* 归属判定（应用优先）全在 sys_input 里：这里只是把这一次按下
         * 交给它，并把当前视图当作上下文记下来。 */
        sys_input_begin(px, py, (int)g_view);
        /* 边缘页面正开着：这根手指从按下那一刻起就归它。它可以被推回去
         * （下面 drag_poll 照样驱动页面），但同一次拖动不会再变成翻页 ——
         * 以前这段时间落在 nav_busy() 窗口里时，分页器会跟着手指滑走，
         * 松手就落到第二页。 */
        if (g_view == VIEW_EDGE && g_edge_view != SYS_PAGE_NONE)
        {
            sys_input_mark_panel();
        }
        /* 当前显示着的页面也可以对这次按下表态（返回值同样有效）。 */
        (void)touch_report(SYS_TOUCH_PRESS, px, py);
        /* 手指在屏幕上：刷新与读取都按快档跑（见 pager_input_fast）。 */
        pager_input_fast(1);
        g_edge_drag     = SYS_PAGE_NONE;
        /* 环形分页器：停在一端时先转一格，让越过的方向也有一页（最后一页
         * 左滑回到主界面，主界面右滑到最后一页）。画面不动，见
         * deck_rotate()。落点动画还在跑时先不转，等它停稳。 */
        if (g_view == VIEW_HOME && !pager_busy() && !sys_input_takes(1, 0))
        {
            int32_t x = (int32_t)(slot_of_deck(g_page_idx)) * SCREEN_W;

            if (x % SCREEN_W == 0)
            {
                int slot = (int)(x / SCREEN_W);

                if (slot == 0)
                {
                    deck_rotate(-1);
                }
                else if (slot == g_page_cnt - 1)
                {
                    deck_rotate(1);
                }
            }
        }
        /* 分页器从当前位置开始跟手（横向拖动由它自己接管）。 */
        pager_drag_begin();
        /* 按页面实际所在的位置接管它们：其中一个可能还在从上次滑动中动画
         * 离开，而 edge_target() 保存的是那个动画的目标值而不是位置。 */
        edge_take_all();
        UI_DBG("[ui] press %d,%d view=%d page=%d\r\n",
               (int)sys_input_x0(), (int)sys_input_y0(), (int)g_view,
               g_page_idx);
        return;
    }

    if (code != LV_EVENT_RELEASED)
    {
        return;
    }

    lv_indev_get_point(g_indev, &p);
    sys_input_move(p.x, p.y);

    {
        int32_t dx = p.x - sys_input_x0();
        int32_t dy = p.y - sys_input_y0();
        /* "这根手指归应用吗"要在 sys_input_end() **之前**问：结束之后
         * sys_input_takes() 一律回答"不归"，于是归应用的横向拖动会被
         * 当成翻页去补送落点。 */
        int     app_takes = sys_input_takes(dx, dy);

        /* 页面先拿到松开（返回值可以把手势还给框架）。 */
        (void)touch_report(SYS_TOUCH_RELEASE, p.x, p.y);
        sys_input_end();

        UI_DBG("[ui] release %d,%d d=%d,%d held=%u view=%d page=%d\r\n",
               (int)p.x, (int)p.y, (int)dx, (int)dy,
               (unsigned)sys_input_held_ms(), (int)g_view, g_page_idx);

        /* 主界面上的横向拖动：由分页器自己定落点（位移 + 甩动速度）。
         * 其它情况（归应用、去了面板、边缘页面）把跟手状态收掉。 */
        if (g_view == VIEW_HOME && g_edge_drag == SYS_PAGE_NONE && !app_takes &&
            !sys_input_from_edge() && !sys_input_from_panel() &&
            abs(dx) > abs(dy))
        {
            pager_drag_end(dx, sys_input_held_ms());
        }
        else
        {
            pager_drag_cancel();
        }

        if (g_edge_drag != SYS_PAGE_NONE)
        {
            int id = g_edge_drag;

            /* 轮询定时器可能落后一两帧：在做决定前把页面放到手指松开的确
             * 切位置。 */
            edge_follow(id, (id == SYS_PAGE_EDGE_LEFT) ? dx : dy);
            g_edge_drag = SYS_PAGE_NONE;
            g_gesture_ms = SYS_HAL->now_ms();
            edge_release(id);
            return;
        }

        /* 这次手势属于边缘页面，而轮询定时器已经先一步看到了松开并按页面
         * 处理完（页面的开合已经决定）。这里不能再往下当成主界面上的滑动
         * 重放一遍：把页面推回去的那一下会顺带翻页、拉起另一块页面，页里
         * 的应用也会被唤醒 —— 用户看到的就是"收页面的时候应用自己跑起来
         * 了"。 */
        if (sys_input_from_edge())
        {
            g_gesture_ms = SYS_HAL->now_ms();
            return;
        }

        /* 起手于一个可见的边缘页面：这根手指只属于那个页面（要么上面已经
         * 按页面收放处理完，要么页面还开着），绝不重放成翻页。只有它确实
         * 拖动过才压住随后的点击 —— 页面里的磁贴、按钮本来就该能点。 */
        if (sys_input_from_panel())
        {
            if (abs(dx) > CLICK_SLOP_PX || abs(dy) > CLICK_SLOP_PX)
            {
                g_gesture_ms = SYS_HAL->now_ms();
            }
            return;
        }

        /* 这个方向归应用（回调说了算，或控件声明了方向）：不重放成翻页 /
         * 拉页面 / 长按 / 轻点。 */
        if (app_takes)
        {
            g_gesture_ms = SYS_HAL->now_ms();
            return;
        }

        if (abs(dx) < SWIPE_MIN && abs(dy) < SWIPE_MIN)
        {
            uint32_t held = sys_input_held_ms();

            /* 长按**主界面（第 0 页）**选择另一个主界面，和真表一样。一级
             * 页面（音乐、地图……）上的长按是那一页自己的事，不该弹选择器。
             * 手势时间在这里一起记下：长按之后控件收到的 CLICKED 必须被
             * 吃掉。 */
            if (g_view == VIEW_HOME && g_page_idx == 0 && g_ink_page == 0 &&
                !nav_busy() && held >= LONG_PRESS_MS)
            {
                g_gesture_ms = SYS_HAL->now_ms();
                show_home_picker();
            }
            return;                     /* 一次轻点，不是滑动 */
        }

        /* 滚动列表不是框架的滑动 —— 这个判断只在一处（scroll_owns_drag()，
         * 经 sys_input_takes() 问）；走到这里说明这次拖动归框架。 */
        g_gesture_ms = SYS_HAL->now_ms();

        if (nav_busy())
        {
            return;
        }

        if (abs(dx) > abs(dy))
        {
            swipe_horizontal(dx);
        }
        else
        {
            swipe_vertical(dy);
        }
    }
}

/*----------------------------------------------------------------------------
 * 周期性刷新
 *--------------------------------------------------------------------------*/
/* 页面和 C 主界面自己保持更新：数据会在无人触碰时变化（时钟、隐藏应用
 * 列表）的东西在自己的 tick() 里轮询。手指按着时绝不做 —— 重建内容的页面
 * 会删除按下所在的控件，LVGL 会把松开事件丢掉。
 *
 * C 主界面的 tick 只在它确实物化、是表头、而且确实在视野里时转发。 */
static void tick_cb(lv_timer_t *timer)
{
    const sys_home_t *home = sys_home_first();
    int               id;

    (void)timer;

    /* 分页器停在两页之间：LVGL 在手指再次按下时会掐掉还没跑完的吸附动画
     * （lv_indev.c 的 lv_obj_stop_scroll_anim），之后这次手势如果不滚分页器，
     * 它就永远停在半路上。这里把它吸回最近的一页。 */
    if (!sys_input_pressed() && !lv_obj_is_scrolling(g_pager))
    {
        int32_t x   = lv_obj_get_scroll_x(g_pager);
        int32_t idx = (x + SCREEN_W / 2) / SCREEN_W;

        if (idx < 0)
        {
            idx = 0;
        }
        if (idx >= g_page_cnt)
        {
            idx = g_page_cnt - 1;
        }
        if (x != idx * SCREEN_W)
        {
            pager_go(deck_of_slot(idx), LV_ANIM_ON);   /* idx 是槽位 */
        }
    }

    /* 手指抬起、吸附动画也停了：回到空闲的刷新/读取周期。滑动本身已经
     * 结束，边缘页面被拉入拉出的手势同样走这里收尾。 */
    if (!sys_input_pressed() && !lv_obj_is_scrolling(g_pager))
    {
        pager_input_fast(0);
    }

#if SYS_UI_DBG
    {
        static uint32_t last_mem;

        if ((uint32_t)(SYS_HAL->now_ms() - last_mem) > 30000u)
        {
            last_mem = SYS_HAL->now_ms();
            ui_mem("tick");
        }
    }
#endif

    if (sys_input_pressed() || nav_busy())
    {
        return;
    }
    for (id = 0; id < SYS_PAGE_COUNT; id++)
    {
        sys_page_tick((sys_page_id_t)id);
    }

    if (home != NULL && home == g_home_live && home->kind == SYS_HOME_C &&
        home->tick != NULL && home_in_sight())
    {
        home->tick();
    }

    /* C 应用页的 tick：只有它已经落定、物化过、而且确实在视野里时转发。 */
    if (g_view == VIEW_HOME && g_ink_page > 0 && g_ink_page < g_page_cnt)
    {
        const sys_deck_app_t *app = sys_deck_app_at(g_ink_page);

        if (app != NULL && app->tick != NULL && g_deck_built[g_ink_page])
        {
            app->tick();
        }
    }
}

/*----------------------------------------------------------------------------
 * 公共 API
 *--------------------------------------------------------------------------*/
int sys_ui_init(sys_ui_launch_cb_t on_launch)
{
    lv_display_t *disp;

    g_on_launch = on_launch;

    if (!lv_is_initialized())
    {
        lv_init();
    }
    disp = lv_port_display_init();
    if (disp == NULL)
    {
        return -1;
    }

    /* 面板是一个设备，所以问它，而不是假设 466x466。 */
    g_scr_w = (int32_t)lv_display_get_horizontal_resolution(disp);
    g_scr_h = (int32_t)lv_display_get_vertical_resolution(disp);

    /* 深色主题 + CJK 默认字体，这样每个控件（包括小程序控件）都能渲染中
     * 文而不必设置字体。 */
    (void)lv_theme_default_init(disp, lv_color_hex(C_ACCENT),
                                lv_color_hex(C_SPO2), true, &lv_font_sys_16);

    {
        /* 屏幕是圆形且被裁剪的。圆盘之外的一切不属于面板，所以涂成白色：
         * 这让圆屏从方形窗口的角落中凸显出来（黑色背景融进深色 UI，把边
         * 缘藏了起来）。 */
        lv_obj_t *bg = lv_obj_create(lv_layer_bottom());

        lv_obj_remove_style_all(bg);
        lv_obj_set_pos(bg, 0, 0);
        lv_obj_set_size(bg, SCREEN_W, SCREEN_H);
        lv_obj_set_style_bg_color(bg, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(bg, LV_OPA_COVER, 0);
        lv_obj_set_clickable(bg, false);
    }

    /* 主界面和边缘页面共用一个屏幕。主界面放在一个普通的 LVGL 滚动容器里
     * （只有一页时没有可滚动的东西；保留分页器是为了让框架维持原有的 z
     * 序和同样的水平手势记录）。 */
    g_scr_root = make_screen();
    lv_screen_load(g_scr_root);

    g_pager = lv_obj_create(g_scr_root);
    lv_obj_remove_style_all(g_pager);
    lv_obj_set_pos(g_pager, 0, 0);
    lv_obj_set_size(g_pager, SCREEN_W, SCREEN_H);
    lv_obj_set_style_bg_opa(g_pager, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(g_pager, 0, 0);
    lv_obj_set_style_border_width(g_pager, 0, 0);
    lv_obj_set_style_radius(g_pager, PANEL_RADIUS, 0);
    lv_obj_set_style_clip_corner(g_pager, sys_panel_round() != 0, 0);
    /* 分页器自己不滚：翻页由框架接管（sys_pager.c 的 pager_drag/SLIDE），
     * 页面由它直接摆放。这样 LVGL 的吸附、惯性、焦点滚动都不参与，页号
     * 不会再被一次看不见的滚动改掉。 */
    lv_obj_set_scrollbar_mode(g_pager, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(g_pager, LV_DIR_NONE);
    lv_obj_set_scroll_snap_x(g_pager, LV_SCROLL_SNAP_NONE);
    lv_obj_set_scrollable(g_pager, false);

    /* 主界面链表在这里第一次建立：产品的注册与索引目录早已就位（都在
     * sys_framework_run() 之前），扫描发生在框架任务里 —— 目录可能很慢。 */
    sys_home_reload();

    /* 一级界面链表：home_cfg 第 0 行是主界面（上面刚恢复），第 1..N 行是
     * 一级页面。改动之后由 deck_changed() 请求重建分页器。 */
    sys_deck_reload();
    sys_deck_set_change_cb(deck_changed);

    build_pages();
    build_home_picker();

    /* 三个边缘页面：只是容器。每个都是停在自身边缘外的黑色整面板对象，
     * 框架自己从不往里放任何东西 —— 里面装的是产品为该槽位注册的东西
     * （sys_page.h）。未注册任何东西的槽位保持黑色。 */
    {
        int id;

        for (id = 0; id < SYS_PAGE_COUNT; id++)
        {
            sys_page_bind_root((sys_page_id_t)id, make_edge(id));
        }
    }

    /* 应用屏幕被每个小程序和原生应用复用。 */
    g_scr_app = make_screen();

    /* 第 0 页是主界面：链表里有节点时主循环会物化表头，否则 g_home_empty
     * 上的"没有主界面"提示保持可见。 */
    if (home_available())
    {
        home_view_request_start();
    }

    /* 滑动检测在指针设备本身上，外加一个让边缘页面跟随手指的轮询定时器
     * （LVGL 把 PRESSING 发给被按下的控件，而不是输入设备）。 */
    g_indev = lv_port_pointer();
    if (g_indev != NULL)
    {
        lv_indev_add_event_cb(g_indev, indev_event_cb, LV_EVENT_ALL, NULL);
        (void)lv_timer_create(drag_poll_cb, 16, NULL);
    }

    /* 脚本控件的触摸回调可以返回布尔值作为判定（true = 交还系统、
     * false = 已消费），统一交进 sys_input。 */

    /* 谁都没表态时，下面的滚动容器拿走拖动（见 scroll_owns_drag）。 */
    sys_input_set_scroll_cb(scroll_owns_drag);

    (void)lv_timer_create(tick_cb, 100, NULL);
    tick_cb(NULL);

    /* 屏幕、主题和几何都已就位，现在可以绘制产品的页面了（表也封住了：
     * 不能再注册页面）。 */
    sys_page_seal();
    sys_page_build_all();

    ui_mem("init");
    return 0;
}

void sys_ui_show_home_screen(void)
{
    /* 第 0 页永远显示表头节点。先拆掉当前物化的内容（选择器里换了节点），
     * 再由 goto_page() → pager_go() 请主循环重新物化。 */
    home_teardown();
    goto_page(0, LV_SCREEN_LOAD_ANIM_FADE_IN);
}

/* 回到框架所在的屏幕：用户正在看的可能是应用、主界面选择器或某个页面。 */
static void back_to_root(void)
{
    if (lv_screen_active() != g_scr_root || g_view == VIEW_APP ||
        g_view == VIEW_HOME_SELECT)
    {
        goto_page(0, LV_SCREEN_LOAD_ANIM_NONE);
    }
}

void sys_ui_show_return_page(void)
{
    int page = sys_page_return();

    sys_overlay_toast_clear();
    back_to_root();

    if (page < 0 || page >= SYS_PAGE_COUNT || !edge_exists(page))
    {
        /* 没有指定落点：目的地是主界面，用户来自的页面（如果有）回它原来
         * 的地方。 */
        if (g_view == VIEW_EDGE)
        {
            edge_close();
        }
        return;
    }

    edge_open(page);
}

void sys_ui_show_page(sys_page_id_t id)
{
    if ((int)id < 0 || (int)id >= SYS_PAGE_COUNT || !edge_exists(id))
    {
        return;
    }
    sys_overlay_toast_clear();
    back_to_root();
    edge_open((int)id);
}

void sys_ui_close_page(void)
{
    edge_close();
}

int sys_ui_page_visible(sys_page_id_t id)
{
    if ((int)id < 0 || (int)id >= SYS_PAGE_COUNT || !edge_exists(id))
    {
        return 0;
    }
    return edge_on_screen((int)id);
}

/*----------------------------------------------------------------------------
 * 结束应用 / 隐藏后台 对话框
 *--------------------------------------------------------------------------*/
/* 对话框放在 lv_layer_top() 上，而不是应用屏幕上：它出现期间脚本仍在运行
 * （独占 UI 任务）并每帧重绘 g_scr_app，但它绘制的任何东西都到不了顶层。
 * 两个答案都不在这里拆除任何东西 —— 回调只在应用宿主里置一个标志，脚本
 * 在下一次让出时停止，宿主的拆除再删除对话框（sys_overlay_ask_close()）。这样 LVGL
 * 永远不会释放事件回调正在其中运行的控件树。 */
/*----------------------------------------------------------------------------
 * 浮层（Toast / 对话框）—— 实现在 sys_overlay.c，这里只保留公共入口
 *--------------------------------------------------------------------------*/
void sys_ui_toast(const char *text)
{
    sys_overlay_toast(text);
}

void sys_ui_app_ask_background(void (*on_exit)(void),
                               void (*on_background)(void))
{
    sys_overlay_ask(g_app_title, on_exit, on_background);
}

void sys_ui_app_ask_close(void)
{
    sys_overlay_ask_close();
}

/*----------------------------------------------------------------------------
 * 页面向主循环发出的请求
 *--------------------------------------------------------------------------*/
/* 页面自己绘制并处理自己的轻点；它不能做的是启动脚本或拿走面板 —— UI 任
 * 务在 lv_timer_handler() 内部，脚本会阻塞它。所以页面把请求交给这里，
 * 框架为它记下，由主循环（sys_framework.c）执行。 */
void sys_ui_set_bg_open_cb(void (*cb)(const char *path))
{
    g_bg_open_cb = cb;
}

void sys_ui_open_app_path(const char *path)
{
    if (path == NULL || g_bg_open_cb == NULL)
    {
        return;
    }

    /* 页面让开，应用带着它隐藏前发布的状态回来（sys.background() /
     * sys.resume()）。 */
    sys_overlay_toast_clear();
    edges_park();
    if (home_view_is_js())
    {
        /* 主界面脚本独占 UI 任务：请求它停止，主循环在它停止后启动应用。 */
        (void)home_defer_leave(HOME_PEND_LAUNCH);
    }
    g_bg_open_cb(path);
}

void sys_ui_bg_refresh(void)
{
    int id;

    for (id = 0; id < SYS_PAGE_COUNT; id++)
    {
        sys_page_refresh((sys_page_id_t)id);
    }
}

void sys_ui_launch_app(int index)
{
    if (index < 0 || g_on_launch == NULL)
    {
        return;
    }

    sys_overlay_toast_clear();
    edges_park();
    if (home_view_is_js())
    {
        (void)home_defer_leave(HOME_PEND_LAUNCH);
    }

    /* 只记录请求：sys_framework.c 从它的主循环启动程序，那里不会从事件中
     * 重入 LVGL。 */
    g_on_launch(index);
}

/* 标题栏 + 返回按钮，绘制在 @p scr 内。 */
void app_chrome(lv_obj_t *scr, const char *title)
{
    lv_obj_t *bar;
    lv_obj_t *back;
    lv_obj_t *lbl;

    if (title != NULL)
    {
        strncpy(g_app_title, title, sizeof(g_app_title) - 1);
        g_app_title[sizeof(g_app_title) - 1] = '\0';
    }
    else
    {
        g_app_title[0] = '\0';
    }

    bar = make_panel(scr, 0, 0, SCREEN_W, SYS_APP_BODY_Y - 8, C_BAR, 0);

    /* 圆屏顶部非常窄：y = 18 附近只有一小段弦宽可见，所以外框必须从它下
     * 面开始。 */
    back = lv_button_create(bar);
    lv_obj_remove_style_all(back);
    lv_obj_set_pos(back, 150, 18);
    lv_obj_set_size(back, 66, 30);
    lv_obj_set_style_radius(back, 10, 0);
    lv_obj_set_style_bg_color(back, lv_color_hex(C_BACK), 0);
    lv_obj_set_style_bg_opa(back, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(back, lv_color_hex(0x2a3a5eu), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(back, 0, 0);
    lbl = make_label(back, "返回", &lv_font_sys_16, C_TEXT);
    lv_obj_center(lbl);
    lv_obj_add_event_cb(back, cb_back, LV_EVENT_CLICKED, NULL);

    lbl = make_label(bar, title != NULL ? title : "", &lv_font_sys_22, C_TEXT);
    lv_obj_set_pos(lbl, 220, 20);
    lv_obj_set_width(lbl, 104);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
}

void sys_ui_app_begin(const char *title, void (*on_back)(void))
{
    g_on_back = on_back;

    /* 对话框只能属于请求它的应用。 */
    sys_ui_app_ask_close();

    sys_overlay_toast_clear();
    edges_park();
    /* 主界面离开视野：C 节点收起，内容层待清理（返回主界面时重建）。 */
    home_teardown();
    lv_obj_clean(g_scr_app);
    app_chrome(g_scr_app, title);

    ui_mem("app_begin");
    g_view = VIEW_APP;
    lv_screen_load(g_scr_app);
}

/*----------------------------------------------------------------------------
 * 每个常驻小程序一个屏幕
 *--------------------------------------------------------------------------*/
lv_obj_t *sys_ui_app_screen_begin(const char *title)
{
    lv_obj_t *scr;

    /* 返回按钮属于应用，而不是小程序对象：由宿主决定 返回 的含义
     * （sys.onBack、对话框……）。 */
    g_on_back = sys_apps_request_exit;

    sys_ui_app_ask_close();
    sys_overlay_toast_clear();
    edges_park();
    home_teardown();

    scr = make_screen();
    app_chrome(scr, title);

    ui_mem("app_screen");
    g_view = VIEW_APP;
    lv_screen_load(scr);
    return scr;
}

void sys_ui_app_screen_show(lv_obj_t *scr, const char *title)
{
    if (scr == NULL)
    {
        return;
    }
    if (title != NULL)
    {
        strncpy(g_app_title, title, sizeof(g_app_title) - 1);
        g_app_title[sizeof(g_app_title) - 1] = '\0';
    }
    g_on_back = sys_apps_request_exit;
    sys_ui_app_ask_close();
    sys_overlay_toast_clear();
    edges_park();
    home_teardown();

    g_view = VIEW_APP;
    if (lv_screen_active() != scr)
    {
        lv_screen_load(scr);
    }
    ui_mem("app_show");
}

/* 返回落点：把用户送回进入应用之前站的地方 —— 从边缘页面进来的回主界面
 * （边缘页面只是临时层，收起后不重新拉开），从一级页面进来的滑回那一页，
 * 没有来源（开机就启动的应用）才落到产品指定的落点。用完即弃：下一次启动
 * 重新记。
 *
 * @p app_alive：应用只是收起来（隐藏后台）还是结束 / 被删。收起来时要把它
 * 的控件树从全屏屏幕搬回它的一级页面，否则用户回到那一页看到的是空页。 */
void app_origin_restore(int app_alive)
{
    int page      = g_back_page;
    int from_edge = g_back_from_edge;


    g_back_page      = -1;
    g_back_from_edge = 0;

    if (from_edge)
    {
        home_teardown();
        goto_page(0, LV_SCREEN_LOAD_ANIM_NONE);
        return;
    }
    if (page > 0 && page < g_page_cnt)
    {
        /* 回来时不会再走「滑进这一页」的路径（落定页没变），所以页里的
         * 应用得在这儿接上。 */
        if (app_alive && g_deck_js[page].view == DECK_VIEW_APP)
        {
#if (CONFIG_JS > 0)
            deck_js_attach_page(page);
#endif
        }
        home_teardown();
        sys_ui_deck_goto(page);
        return;
    }
    sys_ui_show_return_page();
}

void sys_ui_app_screen_hide(lv_obj_t *scr)
{
    (void)scr;

    /* 不是关闭，只是收起来：应用继续运行，它屏幕上的每个控件都保留，但面
     * 板又归用户进来之前的那个地方所有。 */
    g_on_back = NULL;
    sys_ui_app_ask_close();
    sys_ui_bg_refresh();
    app_origin_restore(1);
    sys_ui_toast("已转入后台运行");
}

void sys_ui_app_screen_delete(lv_obj_t *scr)
{
    if (scr == NULL)
    {
        return;
    }

    if (lv_screen_active() == scr)
    {
        /* 应用结束时在屏幕上：回到进入它之前的地方（而且必须在这个屏幕
         * 被删除前先加载一个屏幕）。 */
        g_on_back = NULL;
        sys_ui_app_ask_close();
        app_origin_restore(0);
    }

    lv_obj_delete(scr);
    sys_ui_bg_refresh();
}

void sys_ui_container_clear(lv_obj_t *container)
{
    if (container != NULL)
    {
        lv_obj_clean(container);
    }
}


const char *sys_ui_deck_body_path(lv_obj_t *obj)
{
    int i;

    if (obj == NULL)
    {
        return NULL;
    }
    for (i = 1; i < g_page_cnt; i++)
    {
        if (g_deck_js[i].body == obj)
        {
            return sys_deck_path_at(i);
        }
    }
    return NULL;
}











static void app_screen_teardown(void)
{
    g_on_back = NULL;
    sys_ui_app_ask_close();

    lv_obj_clean(g_scr_app);
    sys_ui_bg_refresh();
}

void sys_ui_app_end(void)
{
    app_screen_teardown();
    app_origin_restore(0);
}

void sys_ui_app_hidden(void)
{
    app_screen_teardown();

    /* 不是关闭，只是收起来：用户回到进来之前的地方。应用留下在跑的东西继续
     * 运行（sys_sessions.h），上面的 sys_ui_bg_refresh() 已让每个页面显示
     * 它的会话。 */
    app_origin_restore(1);
    sys_ui_toast("已转入后台运行");
}

#else /* !(CONFIG_LVGL && CONFIG_JS) */

#include "sys_interface.h"

int  sys_ui_init(sys_ui_launch_cb_t cb) { (void)cb; return -1; }
void sys_ui_show_home_screen(void) { }
void sys_ui_show_return_page(void) { }
void sys_ui_show_page(sys_page_id_t id) { (void)id; }
void sys_ui_close_page(void) { }
int  sys_ui_page_visible(sys_page_id_t id) { (void)id; return 0; }
void sys_ui_app_begin(const char *t, void (*b)(void)) { (void)t; (void)b; }
void sys_ui_app_end(void) { }
void sys_ui_app_hidden(void) { }
struct _lv_obj_t *sys_ui_app_screen_begin(const char *t) { (void)t; return NULL; }
void sys_ui_app_screen_show(struct _lv_obj_t *s, const char *t) { (void)s; (void)t; }
void sys_ui_app_screen_hide(struct _lv_obj_t *s) { (void)s; }
void sys_ui_app_screen_delete(struct _lv_obj_t *s) { (void)s; }
void sys_ui_container_clear(struct _lv_obj_t *c) { (void)c; }
void sys_ui_app_ask_background(void (*e)(void), void (*b)(void))
{
    (void)e; (void)b;
}
void sys_ui_app_ask_close(void) { }
void sys_ui_bg_refresh(void) { }
void sys_ui_set_bg_open_cb(void (*cb)(const char *path)) { (void)cb; }
void sys_ui_open_app_path(const char *path) { (void)path; }
void sys_ui_launch_app(int index) { (void)index; }
void sys_ui_toast(const char *t) { (void)t; }
int  sys_ui_home_open(const char *name) { (void)name; return -2; }
int  sys_ui_home_needs_start(void) { return 0; }
void sys_ui_home_start(void) { }
struct _lv_obj_t *sys_ui_deck_js_begin(const char *p, const char *t, int a)
{
    (void)p; (void)t; (void)a;
    return NULL;
}
int  sys_ui_deck_js_view(const char *p) { (void)p; return SYS_UI_DECK_VIEW_NONE; }
const char *sys_ui_deck_body_path(struct _lv_obj_t *o) { (void)o; return NULL; }
void sys_ui_style_panel(struct _lv_obj_t *obj) { (void)obj; }
void sys_ui_style_glass(struct _lv_obj_t *obj) { (void)obj; }
int32_t sys_ui_panel_w(void) { return 0; }
int32_t sys_ui_panel_h(void) { return 0; }
int32_t sys_ui_panel_radius(void) { return 0; }
struct _lv_obj_t *sys_ui_panel(struct _lv_obj_t *p, int32_t x, int32_t y,
                               int32_t w, int32_t h, uint32_t c, int32_t r)
{
    (void)p; (void)x; (void)y; (void)w; (void)h; (void)c; (void)r;
    return NULL;
}
struct _lv_obj_t *sys_ui_label(struct _lv_obj_t *p, const char *t,
                               const struct _lv_font_t *f, uint32_t c)
{
    (void)p; (void)t; (void)f; (void)c;
    return NULL;
}
struct _lv_obj_t *sys_ui_text(struct _lv_obj_t *p, const char *t,
                              const struct _lv_font_t *f, uint32_t c,
                              int32_t x, int32_t y)
{
    (void)p; (void)t; (void)f; (void)c; (void)x; (void)y;
    return NULL;
}
struct _lv_obj_t *sys_ui_button(struct _lv_obj_t *p, const char *t,
                                int32_t x, int32_t y, int32_t w, int32_t h,
                                uint32_t bg, uint32_t fg,
                                void (*cb)(struct _lv_event_t *e), void *d)
{
    (void)p; (void)t; (void)x; (void)y; (void)w; (void)h;
    (void)bg; (void)fg; (void)cb; (void)d;
    return NULL;
}
struct _lv_obj_t *sys_ui_image(struct _lv_obj_t *p, const char *path,
                               int32_t x, int32_t y, int32_t w, int32_t h,
                               int32_t radius)
{
    (void)p; (void)path; (void)x; (void)y; (void)w; (void)h; (void)radius;
    return NULL;
}
struct _lv_obj_t *sys_ui_gif(struct _lv_obj_t *p, const char *path,
                             int32_t x, int32_t y, int32_t w, int32_t h,
                             int32_t radius)
{
    (void)p; (void)path; (void)x; (void)y; (void)w; (void)h; (void)radius;
    return NULL;
}
void sys_ui_set_text(struct _lv_obj_t *l, const char *t) { (void)l; (void)t; }
int  sys_ui_click_blocked(void) { return 0; }
void sys_ui_on_touch(struct _lv_obj_t *obj, sys_ui_touch_fn fn)
{
    (void)obj; (void)fn;
}
int sys_ui_encoder_scroll(struct _lv_obj_t *scroll, int32_t detents,
                          int32_t step_px, int reverse)
{
    (void)scroll; (void)detents; (void)step_px; (void)reverse;
    return 0;
}

#endif /* CONFIG_LVGL && CONFIG_JS */
