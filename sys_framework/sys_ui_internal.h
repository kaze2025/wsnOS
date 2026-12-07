/**
 * @file sys_ui_internal.h
 * sys_ui.c 与 sys_pager.c 之间的内部接线（只有框架自己包含它）。
 *
 * 框架的 UI 拆成两个编译单元：
 *
 *   sys_ui.c     屏幕、视图状态、边缘页面、主界面物化、应用宿主、手势分发
 *   sys_pager.c  一级界面分页器：页面、环形槽位、落点修正、预加载、JS 页挂载
 *
 * 两者共享少数状态（"现在在第几页""视图是谁"），这里把它们显式列出来 ——
 * 以前它们都藏在同一个文件里，谁是唯一的写入方全凭记忆。新增跨模块符号
 * 请加到这里，不要互 include .c 的私有定义。
 */

#ifndef SYS_UI_INTERNAL_H_
#define SYS_UI_INTERNAL_H_

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"      /* 调色板、页面槽位                         */
#include "sys_deck.h"           /* SYS_DECK_MAX、SYS_UI_DECK_VIEW_*         */
#include "sys_framework.h"      /* sys_panel_round()                        */
#include "sys_fonts.h"          /* lvgl.h + lv_font_sys_16                  */
#include "sys_os_hal.h"         /* SYS_HAL                                  */

#include <stdint.h>

/*----------------------------------------------------------------------------
 * 调色板别名（页面用的是 SYS_UI_COL_*，框架内部用短名）
 *--------------------------------------------------------------------------*/
#define C_BG_TOP        SYS_UI_COL_BG_TOP
#define C_BG_BOT        SYS_UI_COL_BG_BOT
#define C_CARD          SYS_UI_COL_CARD
#define C_CARD_HI       SYS_UI_COL_CARD_HI
#define C_BAR           SYS_UI_COL_BAR
#define C_TEXT          SYS_UI_COL_TEXT
#define C_MUTED         SYS_UI_COL_MUTED
#define C_ACCENT        SYS_UI_COL_ACCENT
#define C_SPO2          SYS_UI_COL_GREEN
#define C_BACK          SYS_UI_COL_BACK

/* 框架的调试输出（按下 / 滑动 / 页面路由 / 内存）。
 *
 *   SYS_UI_DBG  = 1                无条件打开（编译期）
 *   WSN_UI_DBG  = 1（环境变量）    运行期打开 —— tools/tests 的回归脚本
 *                                  靠它读 [ui] 行做断言，不必重新编译
 */
#define SYS_UI_DBG    0
/** @return 运行期是否打开了框架调试输出（首次调用时读一次环境变量）。 */
int  sys_ui_dbg_enabled(void);

#if SYS_UI_DBG
#define UI_DBG(...)     SYS_HAL->log(__VA_ARGS__)

/* 整个 UI、JS 虚拟机和文件系统共用一个池（CONFIG_MEM_SIZE）。在每次屏幕
 * 切换时打印它可以看出哪个屏幕在泄漏；正常构建中关闭。 */
static inline void ui_mem(const char *what)
{
    lv_mem_monitor_t m;

    lv_mem_monitor(&m);
    SYS_HAL->log("[ui] mem %s: used %u free %u\r\n", what,
                 (unsigned)(m.total_size - m.free_size),
                 (unsigned)m.free_size);
}
#else
#define UI_DBG(...)                                                   \
    do                                                                \
    {                                                                 \
        if (sys_ui_dbg_enabled())                                     \
        {                                                             \
            SYS_HAL->log(__VA_ARGS__);                                \
        }                                                             \
    } while (0)
#define ui_mem(what)    ((void)0)
#endif

/*----------------------------------------------------------------------------
 * 几何与手势常量
 *--------------------------------------------------------------------------*/
/* 面板尺寸由显示设备报告（产品在 sys_framework_config_t 里选定）。 */
extern int32_t g_scr_w;
extern int32_t g_scr_h;
#define SCREEN_W        (g_scr_w)
#define SCREEN_H        (g_scr_h)
/* 全屏表面的圆角半径：圆屏上是圆盘，方屏上没有圆角。 */
#define PANEL_RADIUS    (sys_panel_round() ? LV_RADIUS_CIRCLE : 0)
#define DOTS_Y          (SCREEN_H - 32)

/* 分页器的页数由一级界面链表决定（sys_deck.h）：第 0 页是主界面（表头），
 * 后面每个一级页面一页。边缘页面是停在面板外侧的独立对象。 */
#define PAGES_MAX       (SYS_DECK_MAX + 1)

#define DECK_VIEW_NONE  SYS_UI_DECK_VIEW_NONE
#define DECK_VIEW_PAGE  SYS_UI_DECK_VIEW_PAGE
#define DECK_VIEW_APP   SYS_UI_DECK_VIEW_APP

#define SWIPE_MIN       50
#define SHEET_DRAG_MIN  8           /* 垂直拖动多少像素后接管页面 */
#define EDGE_PULL_X     (SCREEN_W / 15)
#define EDGE_PULL_Y     (SCREEN_H / 15)
#define SHEET_DONE_X    (SCREEN_W / 10)
#define SHEET_DONE_Y    (SCREEN_H / 10)
#define SHEET_FLING_PX_S 700
#define SHEET_SETTLE_MS 900
#define NAV_MS          220
#define LONG_PRESS_MS   700

/* ---- 时间窗（毫秒）：每个窗口只回答一个问题，别在别处写裸数字 --------- */
#define NAV_SETTLE_MS      60   /* 换页动画结束后再等一会儿才认输入（nav_busy） */
#define CLICK_BLOCK_MS    400   /* 滑动之后这段时间内的点击不算数（click_blocked） */
#define EDGE_SLIDE_MS     260   /* 边缘页面从停靠位滑入 / 收回的时长 */
#define EDGE_SLIDE_PART_MS 140  /* 已经从半路拖出来了，滑完剩下的距离 */
#define PAGER_PIN_EDGE_MS 300   /* 边缘手势收尾后按住页号，吸收 LVGL 的残余惯性 */
#define PAGER_PIN_APP_MS  800   /* 从应用回主界面后按住落点，挡住 scroll_on_focus */

/* JS 主界面脚本停止后应该做什么。 */
#define HOME_PEND_NONE   (-100)
#define HOME_PEND_LAUNCH (-1)
#define HOME_PEND_RETURN (-2)
#define HOME_PEND_PICKER (-5)
#define HOME_PEND_DECK   (-6)

/* 一级页面预加载：落定后多久动手、往两边备几页。 */
#define DECK_WARM_DELAY_MS 30
#define DECK_WARM_RADIUS   2

/*----------------------------------------------------------------------------
 * 共享类型
 *--------------------------------------------------------------------------*/
typedef enum
{
    VIEW_HOME = 0,
    VIEW_EDGE,              /* 三个边缘页面之一在前 */
    VIEW_APP,
    VIEW_HOME_SELECT        /* 长按主界面：选择另一个主界面 */
} sys_view_t;

/* 一个 JS 一级页面的两种呈现方式：body 固定承载应用的控件树，只在分页器
 * 第 i 页与带标题栏的全屏屏幕之间搬。 */
typedef struct
{
    lv_obj_t *body;
    lv_obj_t *app_scr;
    int       view;             /* DECK_VIEW_NONE / _PAGE / _APP */
} deck_js_t;

/*----------------------------------------------------------------------------
 * 共享状态（定义都在 sys_ui.c；分页器只读、或按下面的约定写）
 *--------------------------------------------------------------------------*/
extern lv_obj_t *g_scr_root;
extern lv_obj_t *g_pager;
extern lv_obj_t *g_home_empty;
extern lv_obj_t *g_home_layer;
extern lv_obj_t *g_page[PAGES_MAX];
extern int       g_page_cnt;
extern int       g_page_idx;        /* 拖动中实时更新的页号        */
extern int       g_ink_page;        /* 已经落定的页号              */
extern int       g_page_off;        /* 环形槽位（分页器私有）      */
extern int       g_pager_laying;
extern int       g_edge_drag;
extern uint32_t  g_deck_idle_ms;
extern int       g_deck_enter;
extern int       g_deck_rebuild_req;
extern int       g_deck_fresh[PAGES_MAX];
extern int       g_deck_built[PAGES_MAX];
extern int       g_deck_warm[PAGES_MAX];
extern deck_js_t g_deck_js[PAGES_MAX];
/* 主界面视图的状态（定义与转移在 sys_ui.c）。sys_pager.c 只读 is_js /
 * 请求重动物化，不直接写状态。 */
typedef enum
{
    HOME_VIEW_IDLE = 0,
    HOME_VIEW_C,
    HOME_VIEW_JS
} home_view_t;
extern int       g_home_start_req;
void home_view_set(home_view_t view);
int  home_view_is_js(void);
void home_view_request_start(void);
extern const sys_home_t *g_home_live;
extern int       g_home_clean_pending;
extern sys_view_t g_view;
extern void (*g_on_back)(void);   /* 应用自己的返回处理（标题栏/手势都走它） */

/*----------------------------------------------------------------------------
 * 屏幕驱动（原 sys_ui.h，已并入这里）
 *--------------------------------------------------------------------------*/
/* 这些是框架自己的 .c 之间用的，**不是给产品的 API**：产品只用
 * sys_interface.h。名字容易混 —— sys_ui_panel()/sys_ui_label() 这类控件工具
 * 在 sys_interface.h 里（产品画页面要用），sys_ui_app_begin()/sys_ui_deck_*
 * 这类屏幕驱动在这里。

 * 一切都要从运行 lv_timer_handler() 的框架任务里调用 —— LVGL 是单任务的。 */

/*----------------------------------------------------------------------------
 * 框架
 *--------------------------------------------------------------------------*/

/** 用户在启动器页面点击某个已安装小程序时调用。
 *  @param index  在 sys_apps_scan() 填充的数组中的下标 */
typedef void (*sys_ui_launch_cb_t)(int index);

/** 启动显示、安装深色 CJK 主题、重载主界面链表、构建主界面和三个页面
 *  容器，然后构建所有已注册的 C 页面。
 *  @return 成功 0，无法创建显示时 -1。 */
int sys_ui_init(sys_ui_launch_cb_t on_launch);

/** 以淡入淡出切换到主界面（拆除当前物化的主界面并请求重新启动）。 */
void sys_ui_show_home_screen(void);

/** 应用结束后框架做什么：回到主界面，然后去 sys_page_set_return() 指定
 *  的页面（未指定页面时只回到主界面）。 */
void sys_ui_show_return_page(void);

/** 拉入一个边缘页面（与完成一次拖动结果相同）。 */
void sys_ui_show_page(sys_page_id_t id);

/** 把屏幕上那个边缘页面再收回去。没有页面时什么也不做。 */
void sys_ui_close_page(void);

/*----------------------------------------------------------------------------
 * 小程序
 *--------------------------------------------------------------------------*/

/** 为小程序准备应用屏幕：清空它，绘制带返回按钮的标题栏，并设为活动
 *  屏幕。
 *  @param title   应用的启动器名字
 *  @param on_back 返回按钮的回调（可为 NULL） */
void sys_ui_app_begin(const char *title, void (*on_back)(void));

/** 拆除应用屏幕并回到落点（sys_ui_show_return_page()）。 */
void sys_ui_app_end(void);

/** 同上，用于进入后台的应用（隐藏后台）：应用屏幕被拆除，主界面回来。 */
void sys_ui_app_hidden(void);

/* --- 每个常驻小程序一个屏幕 ----------------------------------------------
 *
 * 帧驱动的小程序（js_background_service.h）只要还在运行就保留自己的
 * 屏幕，无论前台后台："后台"只意味着屏幕不再加载，所以控件、布局以及
 * 脚本绘制的一切都还在。每个这样的屏幕的 返回 按钮都请宿主关闭应用
 * （sys_apps_request_exit()），与上面共享的那个完全一样。
 *
 * 调用方（后台服务，经由它的宿主钩子）拥有该指针：应用结束时用
 * sys_ui_app_screen_delete() 删除它。 */

/** 创建带应用外框的屏幕，加载并返回它。 */
struct _lv_obj_t *sys_ui_app_screen_begin(const char *title);

/** 再次加载屏幕（应用回到前台）。@p title 是启动器名字，供 结束应用
 *  对话框使用。 */
void sys_ui_app_screen_show(struct _lv_obj_t *screen, const char *title);

/** 应用进入后台：主界面回来，屏幕（及其上的一切）保留。 */
void sys_ui_app_screen_hide(struct _lv_obj_t *screen);

/** 删除屏幕。当它正是屏幕上的那个时，框架回到落点
 *  （sys_ui_show_return_page()：应用已结束）。 */
void sys_ui_app_screen_delete(struct _lv_obj_t *screen);

/** 删除 @p container 里的一切，容器本身保留（它自己的尺寸、样式和位置
 *  不动）。用于绘制进页面容器后结束的应用：页面还在，只是内容没了。 */
void sys_ui_container_clear(struct _lv_obj_t *container);

/** 在运行中的应用之上放置 结束应用 / 隐藏后台 对话框。
 *
 *  脚本还在运行（它独占 UI 任务），所以对话框放在 LVGL 的顶层，应用
 *  无法盖住它；两个答案都是普通回调 —— 它们只在应用宿主里设置一个标志，
 *  由宿主中止脚本并自己完成拆除。点击面板旁空白处取消。
 *  对话框已弹出时再次调用会替换它。
 *
 *  @param on_exit        用户点了 结束应用（可为 NULL）
 *  @param on_background  用户点了 隐藏后台（可为 NULL） */
void sys_ui_app_ask_background(void (*on_exit)(void),
                                 void (*on_background)(void));

/** 移除已弹出的对话框（自行结束的应用不能把它留在屏幕上）。
 *  sys_ui_app_end()/app_hidden() 也会调用它。 */
void sys_ui_app_ask_close(void);

/** 告诉每个已注册页面，它背后的数据可能变了（新增或移除后台会话、
 *  应用离开）。转发到 sys_page_t::refresh()；页面从 sys_sessions.h
 *  重建它们显示的内容。 */
void sys_ui_bg_refresh(void);

/** 页面希望框架带回某个后台应用时调用，参数是应用的入口路径。在 LVGL
 *  回调内运行，所以框架只记录请求；主循环再启动脚本
 *  （sys_apps_run_resumed()）。 */
void sys_ui_set_bg_open_cb(void (*cb)(const char *path));

/** 代表运行中的 JS 主界面打开一个框架屏幕 —— 快捷主界面的快应用图标
 *  通过 `sys.open(name)` 调用它。
 *  JS 主界面脚本独占 UI 任务，所以请求被推迟：脚本被要求停止，结束后再
 *  切换屏幕。
 *  @param name  "apps"（落点页面，即返回页），或已安装小程序的文件夹 /
 *               文件名（例如 "music"、"map"）。
 *  @return 成功 0；名字未知 -1；没有 JS 主界面在运行 -2。 */
int sys_ui_home_open(const char *name);

/** @return 主界面需要主循环启动（或重启）时非零。 */
int sys_ui_home_needs_start(void);

/** 启动表头主界面。C 节点画进内容层后立即返回；JS 节点（索引目录里的
 *  JerryScript 程序）运行到框架要求它停止，阻塞调用任务。当
 *  sys_ui_home_needs_start() 这么说时，在主循环里、lv_timer_handler()
 *  之前调用它。 */
void sys_ui_home_start(void);

/** 表冠（旋转编码器）事件。当前页面（边缘页面 / C 一级页面）先表态，
 *  返回非零就交还框架；框架把转动用来左右切换一级界面。
 *
 *  由 sys_framework.c 在小程序的 sys.onEncoder() 放行（或没有小程序）
 *  之后调用。@p type 是 SYS_ENCODER_*（sys_interface.h）。 */
void sys_ui_encoder_event(int type, int32_t delta, uint32_t held_ms);

/*----------------------------------------------------------------------------
 * 一级页面（sys_deck.h）的活页宿主
 *
 * 一个 JS 一级页面就是同一个正在运行的应用的两种呈现方式：
 *
 *   SYS_UI_DECK_VIEW_PAGE  控件树画在分页器第 i 页里（无标题栏）
 *   SYS_UI_DECK_VIEW_APP   同一个控件树搬进带标题栏的全屏屏幕
 *
 * 应用只启动一次，控件树永远长在同一个 body 容器里，这里只把 body 在两个
 * 父节点之间搬。sys_apps.c 的宿主回调按"这个 screen 是不是某个 body"分发。
 *--------------------------------------------------------------------------*/

#define SYS_UI_DECK_VIEW_NONE   0
#define SYS_UI_DECK_VIEW_PAGE   1
#define SYS_UI_DECK_VIEW_APP    2

/** 为 @p path（必须是一级页面）创建 body 并返回它；@p as_page 决定它先落在
 *  分页器页里还是全屏屏幕里。不是一级页面时返回 NULL（调用方走普通应用
 *  屏幕）。 */
struct _lv_obj_t *sys_ui_deck_js_begin(const char *path, const char *title,
                                       int as_page);

/** 已经存活的 JS 一级页面切到全屏视图（从应用网格打开）。 */
void sys_ui_deck_js_view_app(const char *path, const char *title);

/** 已经存活的 JS 一级页面回到前台：按它此刻的视图显示。 */
void sys_ui_deck_js_show(const char *path, const char *title);

/** 应用进入后台（隐藏后台）：只收全屏视图，页里的那种什么也不做。 */
void sys_ui_deck_js_hidden(const char *path);

/** 应用结束了：删掉 body（连同控件树）和残留的全屏屏幕。 */
void sys_ui_deck_js_delete(const char *path);

/** 该路径此刻的视图（SYS_UI_DECK_VIEW_*）。 */
int sys_ui_deck_js_view(const char *path);

/** @p obj 是某个 JS 一级页面的 body 时返回它的入口路径；否则 NULL。 */
const char *sys_ui_deck_body_path(struct _lv_obj_t *obj);

/** 主循环：执行一级页面的挂起工作（重建分页器、启动页里的 JS 应用）。
 *  在 lv_timer_handler() 之前调用。 */
void sys_ui_deck_tick_pending(void);

/** 滑到第 @p idx 页（0 = 主界面），并在那里落定。 */
void sys_ui_deck_goto(int idx);

/*----------------------------------------------------------------------------
 * sys_ui.c → sys_pager.c（分页器要实现）
 *--------------------------------------------------------------------------*/
lv_obj_t *make_page(int idx);
void  build_pages(void);
void  deck_pager_rebuild(void);
void  deck_changed(void);
void  deck_rotate(int dir);
/** 把分页器放到第 idx 页（页号）：唯一的"放回某页"入口。 */
void  pager_go(int idx, lv_anim_enable_t anim);

/* 分页器自己接管拖动与落点（实现在 sys_pager.c，语义见那里）。 */
/* 落点：位移过半格就翻页；甩得比这个速度还快时，不足半格也翻。 */
#define PAGER_FLING_PX_S  1000
#define PAGER_SNAP_MS     240           /* 松手后滑到落点的时长           */

void  pager_drag_begin(void);           /* 按下：从当前位置开始跟手       */
void  pager_drag(int32_t dx);           /* 跟手：手指水平走了 dx          */
void  pager_drag_end(int32_t dx, uint32_t held_ms);  /* 松手：定落点      */
void  pager_drag_cancel(void);          /* 这根手指没在翻页               */
int   pager_busy(void);                 /* 落点动画在跑吗                 */
/** 槽位 <-> 页号的换算（环形分页器）。 */
int   deck_of_slot(int slot);
int   slot_of_deck(int idx);
void  deck_settle(int idx);
void  deck_after_settle(int idx);
void  deck_warm_evict_far(void);
int   deck_warm_owned(int idx);

int   deck_js_index(const char *path);
void  deck_js_attach_page(int i);

/* 公共 API（sys_interface.h 声明，实现在 sys_pager.c） */
void  sys_ui_deck_js_view_app(const char *path, const char *title);
void  sys_ui_deck_js_show(const char *path, const char *title);
void  sys_ui_deck_js_hidden(const char *path);
void  sys_ui_deck_js_delete(const char *path);
int   sys_ui_deck_js_view(const char *path);
void  sys_ui_deck_tick_pending(void);
void  sys_ui_deck_goto(int idx);
struct _lv_obj_t *sys_ui_deck_js_begin(const char *path, const char *title,
                                       int as_page);

/*----------------------------------------------------------------------------
 * sys_pager.c → sys_ui.c（框架的其余部分）
 *--------------------------------------------------------------------------*/
void  style_round(lv_obj_t *obj);
lv_obj_t *make_screen(void);
lv_obj_t *make_layer(lv_obj_t *parent);
void  build_home(void);
void  goto_page(int idx, lv_screen_load_anim_t anim);
int   home_available(void);
int   home_in_sight(void);
int   home_defer_leave(int pending);
void  home_teardown(void);
void  edges_park(void);
void  app_origin_restore(int app_alive);
void  app_chrome(lv_obj_t *scr, const char *title);
void  sys_ui_show_home_screen(void);
void  sys_ui_app_screen_show(struct _lv_obj_t *screen, const char *title);
void  sys_ui_app_screen_hide(struct _lv_obj_t *screen);
void  sys_ui_bg_refresh(void);
void  sys_ui_app_ask_close(void);
void  sys_ui_style_panel(lv_obj_t *obj);

#endif /* CONFIG_LVGL && CONFIG_JS */

#endif /* SYS_UI_INTERNAL_H_ */
