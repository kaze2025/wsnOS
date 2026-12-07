/**
 * @file sys_interface.h
 * 系统框架的公共接口 —— 产品唯一需要的头文件。
 *
 * sys_framework/ 是系统里固定的那部分，不是一个产品：它拥有主界面、三个
 * 边缘页面槽位、小程序运行的屏幕以及 `sys` 宿主对象。产品（app/watch/）
 * 提供一份配置，注册自己的主界面和页面槽位，并注册它的脚本应该看到的
 * 值。这样的产品可以调用或看到的一切都在这里声明；留在模块头文件
 * （sys_ui_internal.h、sys_page.h、sys_apps.h……）里的是框架自己的 .c 之间
 * 内部接线，不是 API。
 *
 * 下面的分组：
 *
 *   1. 启动            产品告诉框架什么，以及怎样启动
 *   2. 主界面          产品注册的主界面节点，以及 JS 主界面的索引目录
 *   3. 页面槽位        产品可以填充的三个页面
 *   4. 控件工具集      框架的调色板、几何布局和工厂函数
 *   5. 小程序          枚举和运行已安装的脚本
 *   6. 后台            隐藏应用留下的会话
 *   7. 时间            本地墙上时钟
 *   8. 脚本值          产品自己的 `sys.<name>()` getter
 *   9. 移植层          框架运行其上的 wsnOS 原语（SYS_HAL）
 *
 * LVGL 本身（lv_*）、LVGL 移植层（lv_port_*）和 JerryScript（jerry_*）
 * 都是第三方接口：它们保留自己的头文件，直接调用。设备文件系统
 * （fs_*）同样如此。
 *
 * 这里的一切都必须从运行 lv_timer_handler() 的任务（框架自己的任务）中
 * 调用 —— 在这个移植层里 LVGL 是单任务的 —— sys_framework_run()、在它
 * 之前完成的注册以及 SYS_HAL 除外。
 */

#ifndef SYS_INTERFACE_H_
#define SYS_INTERFACE_H_

#include "wsn_config.h"

#include <stddef.h>
#include <stdint.h>

#include "sys_os_hal.h"

#if (CONFIG_LVGL > 0)
#include "sys_fonts.h"          /* lvgl.h + lv_font_sys_16 / _22 */
#endif

/* lv_obj_t 就是 `struct _lv_obj_t`，lv_event_t 和 lv_font_t 也是带标签的
 * struct：对下面的参数已经足够，同时让只与框架打交道的文件不必包含
 * lvgl.h（当 CONFIG_LVGL 关闭时）。 */
struct _lv_obj_t;
struct _lv_event_t;
struct _lv_font_t;

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * 0. 表冠（旋转编码器）事件
 *
 * 设备在 BDD 总线上（/vbus/encoder，见 docs/BDD_LCD.md 4.4）。事件从
 * **当前页面**往里到外冒泡，和触摸一个规矩：回调返回 0 = 这一层消费，
 * 非零 = 交还外层。主界面、边缘页面、一级界面和小程序都能注册；
 * 谁都不接时框架用转动左右切换一级界面。
 *==========================================================================*/

/** 表冠**反向防抖**的默认窗口（毫秒）：
 *  sys_framework_config_t.encoder_debounce_ms 为 0 时用它。 */
#define SYS_ENCODER_DEBOUNCE_DEFAULT_MS  120

/* 事件种类。这是**框架自己的**编码，与 /vbus/encoder 设备的事件码
 * （BDD_ENCODER_*）互不依赖：框架在 sys_encoder.c 里翻译，两边改自己的
 * 定义不需要动对方。 */
#define SYS_ENCODER_ROTATE  0   /**< 转动：@c delta 格，正 = 顺时针 / 向前 */
#define SYS_ENCODER_DOWN    1   /**< 按键按下                             */
#define SYS_ENCODER_UP      2   /**< 按键松开                             */
#define SYS_ENCODER_CLICK   3   /**< 单击                                 */
#define SYS_ENCODER_DOUBLE  4   /**< 连击                                 */
#define SYS_ENCODER_LONG    5   /**< 长按：@c held_ms = 已经按住的毫秒数  */

/** 当前页面对表冠（旋转编码器）的反应。语义与触摸完全一样：
 *
 *  @return 0      = 这一层消费，外层（框架）不再处理；
 *          非零   = 交还外层，继续往上冒泡，直到框架。
 *
 *  脚本里用 sys.onEncoder(fn) 注册，返回值语义相同。 */
typedef int (*sys_encoder_fn)(int type, int32_t delta, uint32_t held_ms);

/*============================================================================
 * 1. 启动
 *
 * 产品提供一份配置结构 —— 窗口标题、面板尺寸、小程序和记住的主界面
 * 选择文件放在哪里 —— 框架则按在那里找到的东西工作。
 *==========================================================================*/

/** 产品对自己的说明。所有字符串都是借用：结构必须在框架的整个生命
 *  周期内存活，产品自己 .c 里的 `static const` 即可满足。 */
typedef struct
{
    const char *title;          /**< 窗口标题                               */
    int         width;          /**< 面板宽度，交给 LVGL 移植层             */
    int         height;         /**< 面板高度                               */
    int         round;          /**< 1：圆屏，0：方屏                       */
    const char *task_name;      /**< wsnOS 任务名，例如 "watch"             */
    const char *fs_root;        /**< "fs_win32/watch"：仅用于 UI 提示       */
    const char *apps_dir;       /**< 小程序的设备路径                       */
    const char *home_cfg;       /**< 记住的主界面选择                       */
    uint32_t    task_stack;     /**< PORT_STACK 元素数（<= 64 K，0 = 框架
                                 *   的默认值）                            */
    uint32_t    task_prio;      /**< 0 -> 6                                 */

    /** 表冠**转动反向防抖**的系数：窗口长度，毫秒。0 = 用默认
     *  SYS_ENCODER_DEBOUNCE_DEFAULT_MS。
     *
     *  顺着一个方向转时，编码器（和模拟器的滚轮）偶尔会蹦出一格反方向
     *  的噪声。规则：与上一次接受的转动**同向**的一格立刻放行；**反向**
     *  的一格如果在窗口内，当成噪声丢掉；隔了窗口才反向的，算用户真的
     *  要反向，照常放行。
     *
     *  窗口越大越不容易被反跳（代价是真实反向要等这么久才认），越小越
     *  跟手；传 1 基本等于不防抖。按下 / 单击 / 连击 / 长按不受影响。 */
    uint32_t    encoder_debounce_ms;
} sys_framework_config_t;

/** 启动框架：记住 @p cfg 并创建 UI 任务。立即返回（创建任务是在调用方
 *  上下文里做的唯一一件事）。
 *
 *  先调用 sys_home_register()、sys_home_index_dir()、sys_page_register()
 *  和 sys_bindings_add_number()：任务启动时框架会封住页面表并构建 `sys`
 *  对象。 */
void sys_framework_run( const sys_framework_config_t *cfg );

/** 交给 sys_framework_run() 的配置，此前为 NULL。 */
const sys_framework_config_t *sys_framework_config( void );

/* 便捷访问器；永不返回 NULL（未设置时为 ""，这样配置错误的产品会像
 * 遇到空的存储目录一样失败，而不是崩溃）。 */
const char *sys_apps_dir( void );
const char *sys_home_cfg( void );
const char *sys_fs_root( void );

/*============================================================================
 * 2. 主界面
 *
 * 一级界面永远是主界面。它可以是产品用 C 画出来的内置 UI，也可以是
 * 索引目录里的一个 JS 程序 —— 两者都是节点，挂在同一张链表上：
 *
 *    - 内置节点按 sys_home_register() 的调用顺序排在前面；
 *    - 注册的索引目录里的 JS 主界面排在它们后面（扫描发生在 UI 任务里）；
 *    - 链表最后一个节点的 next 为 NULL。
 *
 * 框架只显示表头（sys_home_first()）。用户长按主界面进入选择器时，链表
 * 整体重新加载（内置节点 + 重扫索引目录），选中某个节点后该节点被摘下来
 * 插到表头，它的身份 key 写进配置里的 home_cfg，下次启动原样恢复。
 *
 * 一级界面没有「返回」：主界面自己不走开，用户靠边缘页面、小程序和长按
 * 选择器离开它。
 *==========================================================================*/

/** 主界面的实现方式。 */
typedef enum
{
    SYS_HOME_C  = 1,    /**< 内置 C UI：框架把整屏容器交给 build() 绘制   */
    SYS_HOME_JS = 2     /**< 索引目录里的脚本（阻塞式，独占 UI 任务）     */
} sys_home_kind_t;

/** 一个主界面。字符串都是借用（`static const`），框架不拷贝；结构必须在
 *  框架整个生命周期内存活。链表节点由框架自己分配，这里只有内容。 */
typedef struct sys_home_s
{
    sys_home_kind_t kind;

    /** 持久化身份。C 主界面填一个稳定的短 id（"clock"），NULL 时退回
     *  @ref name —— 改显示文案不应该丢掉用户的选择。JS 主界面忽略它，
     *  用 @ref script 作身份。 */
    const char *id;

    const char *name;       /**< 选择器里的标题（UTF-8）                 */
    const char *icon;       /**< 选择器里的一个字形，可为 NULL            */
    uint32_t    color;      /**< 图标底色 0xRRGGBB                        */
    const char *script;     /**< 仅 SYS_HOME_JS：设备上的脚本路径         */

    /** 仅 SYS_HOME_C：填充整屏容器（已设定尺寸、已裁剪）。
     *  每次主界面进入视野时调用一次 —— 它可以再次被调用，所以控件句柄要
     *  在开头重新赋值。 */
    void (*build)(struct _lv_obj_t *root);

    void (*show)(void);     /**< C：进入视野（可选）                      */
    void (*hide)(void);     /**< C：离开视野（可选）                      */
    void (*tick)(void);     /**< C：框架空闲时约 100 ms 一次（可选）      */

    /** C：表冠。主界面在屏幕上时收到编码器事件（语义同 sys_page_t.encoder：
     *  返回 0 = 消费，非零 = 交还框架）。可为 NULL —— 转动就用来翻一级
     *  界面。 */
    sys_encoder_fn encoder;
} sys_home_t;

/** 注册一个内置主界面。在 sys_framework_run() 之前调用。
 *  @return 成功 0；@p home 为 NULL、没有身份（id 和 name 都是 NULL）、
 *          身份重复或表满（8 个）时返回 -1。 */
int sys_home_register(const sys_home_t *home);

/** 规定 JS 主界面的索引目录（路径由产品决定）。只记录路径：
 *  首次扫描在 UI 任务启动时完成，之后每次打开选择器重扫。在
 *  sys_framework_run() 之前调用；NULL 表示没有 JS 主界面。 */
void sys_home_index_dir(const char *dir);

/** 链表表头，也就是框架当前显示的主界面；空表返回 NULL（此时主界面
 *  显示「没有主界面」提示）。 */
const sys_home_t *sys_home_first(void);

/*============================================================================
 * 3. 页面槽位
 *
 * 框架负责手势和几何布局：停在左边缘之外的页面通过向右拖动拉入，
 * 停在上边缘之外的页面通过下拉拉入，停在下边缘之外的页面通过上拉拉入。
 * 这些页面显示什么由产品决定 —— 框架不认识它们内部的任何一个控件。
 *
 *   - SYS_PAGE_C    纯 C：build() 填充框架交给它的容器
 *                   （LVGL 控件、任意回调）。它在启动时构建一次。
 *   - SYS_PAGE_APP  一个已安装的小程序（与启动器会启动的入口相同）：
 *                   用户把页面拉出时，框架在页面容器里运行它，页面收回时
 *                   结束它。该程序必须是帧驱动的
 *                   （`// @resident 1`）—— 任何东西都不能阻塞框架。
 *
 * 没有注册任何东西的槽位保持为空白黑色页面。
 *==========================================================================*/

/** 槽位，按页面被拉出的边缘命名。 */
typedef enum
{
    SYS_PAGE_EDGE_LEFT = 0,     /**< 停在左边，向右拖出                   */
    SYS_PAGE_EDGE_BOTTOM = 1,   /**< 停在下方，向上拖出                   */
    SYS_PAGE_EDGE_TOP = 2,      /**< 停在上方，向下拖出                   */
    SYS_PAGE_COUNT
} sys_page_id_t;

/** 没有页面（见 sys_page_set_return()）。 */
#define SYS_PAGE_NONE  (-1)

typedef enum
{
    SYS_PAGE_C = 1,     /**< 由 build() 绘制 */
    SYS_PAGE_APP = 2    /**< 一个已安装的小程序在里面运行 */
} sys_page_kind_t;

/** 一个页面。可选回调让它参与框架，而框架并不知道它们具体做什么：
 *
 *    on_show/on_hide   页面进入视野 / 离开视野
 *    tick              框架空闲时每秒一次
 *    refresh           页面背后的数据可能变了
 *
 * 触摸不在这里：页面里的控件用 sys_ui_on_touch() 注册自己的回调（脚本用
 * lv.on），逐层往上冒泡；整页范围的判定不再单设一层。
 *
 * 编码器（表冠）在 encoder 里：它没有位置，冒泡的起点就是**当前页面**，
 * 返回非零交还框架，框架接住后左右切换一级界面。 */
/* 送进触摸回调（sys_ui_touch_fn）的事件种类。 */
#define SYS_TOUCH_PRESS     1
#define SYS_TOUCH_MOVE      2
#define SYS_TOUCH_RELEASE   3

typedef struct sys_page_s
{
    sys_page_kind_t kind;
    const char *name;       /**< 用于日志，可为 NULL                    */
    const char *app;        /**< SYS_PAGE_APP：小程序的入口名或路径，
                             *   例如 "music"                          */

    /** SYS_PAGE_C：填充容器（已设定尺寸、已裁剪、黑色）。
     *  启动时调用一次。可以调用 sys_ui_style_panel() 使用框架通常的
     *  背景，而不是黑色背景。 */
    void (*build)(struct _lv_obj_t *root);

    void (*on_show)(void);
    void (*on_hide)(void);
    void (*tick)(void);
    void (*refresh)(void);

    void *ctx;              /**< 会回传给回调吗？仅存储 */

    /** 表冠：页面正在屏幕上时收到编码器事件（见 SYS_ENCODER_* 与
     *  sys_encoder_fn）。可为 NULL —— 什么都不接，交给框架。 */
    sys_encoder_fn encoder;
} sys_page_t;

/** 为 @p id 注册 @p page。在 sys_framework_run() 之前调用；框架在构建
 *  自己的屏幕时封住该表，之后的注册会被拒绝。
 *  @return 成功 0；@p id 越界、@p page 为 NULL 或表已封住时返回 -1。 */
int sys_page_register(sys_page_id_t id, const sys_page_t *page);

/** 小程序 / 原生屏幕结束后框架去哪里。默认是主界面；需要别的落点时由
 *  产品指定。
 *  @param id  某个页面，或 SYS_PAGE_NONE 表示主界面。 */
void sys_page_set_return(sys_page_id_t id);

/** @return sys_page_set_return() 设置的落点（目的地是主界面时为
 *          SYS_PAGE_NONE）。 */
int sys_page_return(void);

/*============================================================================
 * 4. 控件工具集
 *
 * 框架自己的屏幕也是用这些辅助函数绘制的：调色板、面板几何布局和少量
 * 工厂函数，这样页面看起来就像框架的其余部分，而无需重复实现其中任何
 * 一部分。
 *==========================================================================*/

/* 深色主界面调色板。 */
#define SYS_UI_COL_BG_TOP   0x0a1220u
#define SYS_UI_COL_BG_BOT   0x03060cu
#define SYS_UI_COL_CARD     0x121b2cu
#define SYS_UI_COL_CARD_HI  0x17223au
#define SYS_UI_COL_BAR      0x0c1526u
#define SYS_UI_COL_TEXT     0xf2f6ffu
#define SYS_UI_COL_MUTED    0x8b98adu
#define SYS_UI_COL_ACCENT   0x3d8bfdu
#define SYS_UI_COL_GREEN    0x34d399u
#define SYS_UI_COL_ORANGE   0xff9f43u
#define SYS_UI_COL_BACK     0x1a2540u
#define SYS_UI_COL_TRACK    0x1a2438u
#define SYS_UI_COL_DOT      0x24304au

/** 面板尺寸，即启动时显示报告的大小。 */
int32_t sys_ui_panel_w(void);
int32_t sys_ui_panel_h(void);

/** 全屏表面的圆角半径：圆屏上是圆盘（LV_RADIUS_CIRCLE），方屏上是 0。
 *  把它用于任何覆盖整个面板的东西的 radius。 */
int32_t sys_ui_panel_radius(void);

/** 给 @p obj 框架通常的深色渐变背景。页面容器初始为黑色，所以想要标准
 *  外观的页面应在 build() 里第一件事就调用它。 */
void sys_ui_style_panel(struct _lv_obj_t *obj);

/** 玻璃面板（边缘页面用）：半透明深色底 + 1 px 高光边。
 *  没有背景模糊 —— 透过它看到的是底下界面本身，被约 75% 的深色压暗。 */
void sys_ui_style_glass(struct _lv_obj_t *obj);

/** 扁平彩色圆角面板。 */
struct _lv_obj_t *sys_ui_panel(struct _lv_obj_t *parent,
                               int32_t x, int32_t y, int32_t w, int32_t h,
                               uint32_t color, int32_t radius);

/** 一个标签（未定位）。 */
struct _lv_obj_t *sys_ui_label(struct _lv_obj_t *parent, const char *text,
                               const struct _lv_font_t *font, uint32_t color);

/** 位于 (x, y) 的标签。 */
struct _lv_obj_t *sys_ui_text(struct _lv_obj_t *parent, const char *text,
                              const struct _lv_font_t *font, uint32_t color,
                              int32_t x, int32_t y);

/** 位于 (x, y) 的图片，@p path 是设备文件系统里的路径（"watch/apps/..."）。
 *  @p w / @p h 给 0 时用图片自身的像素尺寸，否则拉伸到该尺寸；
 *  @p radius > 0 时裁成圆角。文件不存在时控件照样建出来，只是什么都不画 —
 *  调用方可以把它当透明占位继续摆别的东西。 */
struct _lv_obj_t *sys_ui_image(struct _lv_obj_t *parent, const char *path,
                               int32_t x, int32_t y, int32_t w, int32_t h,
                               int32_t radius);

/** 位于 (x, y) 的 GIF 动画，路径规则和 w/h/radius 的含义与
 *  sys_ui_image() 一样（w/h 给 0 时用 GIF 自己的画布尺寸）。动画由 GIF
 *  每帧自带的延时可驱动，不需要页面自己 tick。
 *
 *  由 CONFIG_GIF 控制（Makefile 的 GIF=0/1）：关掉时这个函数照样存在，
 *  只是返回 NULL —— 产品页面不用写 `#if`。
 *
 *  内存：每个控件一块帧缓冲，默认 ARGB8888（176x176 = 124 KB）；不需要
 *  透明背景的，自己调 lv_gif_set_color_format(obj, LV_COLOR_FORMAT_RGB565)
 *  再 lv_gif_set_src() 一次可以减半。 */
struct _lv_obj_t *sys_ui_gif(struct _lv_obj_t *parent, const char *path,
                             int32_t x, int32_t y, int32_t w, int32_t h,
                             int32_t radius);

/** 圆角按钮，标题居中。@p cb（可为 NULL）在 LV_EVENT_CLICKED 时被调用，
 *  以 @p data 作为用户数据。 */
struct _lv_obj_t *sys_ui_button(struct _lv_obj_t *parent, const char *text,
                                int32_t x, int32_t y, int32_t w, int32_t h,
                                uint32_t bg, uint32_t fg,
                                void (*cb)(struct _lv_event_t *e), void *data);

/** 设置标签文本，仅在确实变化时设置（否则运行中的时钟每个 tick 都会
 *  搅动堆）。 */
void sys_ui_set_text(struct _lv_obj_t *lbl, const char *text);

/** 正在处理的点击是滑动或拖动的尾部、必须忽略时非零。每个页面的点击
 *  回调都应以它开头。 */
int sys_ui_click_blocked(void);


/** 控件自己的触摸回调（C 版；脚本用 `lv.on(h, "press"|"move"|
 *  "release", fn)`，语义相同）。
 *
 *  触摸从手指按下的控件开始，沿父链**一层一层往外**送：里层先收到，返回
 *  非零（或没登记）就轮到外层，返回 0 就当场截住 —— 外层控件、页面、框架
 *  都不再处理这次触摸。全都放行时，框架照常翻页 / 拉边缘页面 / 长按。
 *
 *  @param ev   SYS_TOUCH_PRESS / SYS_TOUCH_MOVE / SYS_TOUCH_RELEASE
 *  @return 非零 = 交还外层，0 = 这一层消费
 *
 *  `sys_ui_on_touch(obj, NULL)` 注销。控件被删除时登记自动撤销。 */
typedef int (*sys_ui_touch_fn)(struct _lv_obj_t *obj, int ev,
                               int32_t x, int32_t y);
void sys_ui_on_touch(struct _lv_obj_t *obj, sys_ui_touch_fn fn);

/** step_px <= 0 时 sys_ui_encoder_scroll() 使用的默认步长（像素）。 */
#define SYS_ENCODER_SCROLL_STEP  64

/** 表冠步进：把一个滚动容器按"一格 = @p step_px 像素"滚 @p detents 格。
 *
 *  列表和长页接表冠的统一入口：有界（滚到顶 / 底停住，不会滚出内容留下
 *  空白）+ 缓停动画（LVGL 的 ease-out）。**速度和方向由页面自己定** ——
 *  每个列表 / 长页各选各的：
 *
 *      sys_ui_encoder_scroll(list, delta, 58, 0);    // 一格一行，正向
 *      sys_ui_encoder_scroll(page, delta, 120, 1);   // 一格 120 px，反向
 *
 *  @param scroll   滚动容器（LVGL 的可滚控件）
 *  @param detents  这次转动的格数（正 = 顺时针 / 向前；0 = 不动）
 *  @param step_px  一格滚多少像素；<= 0 用 SYS_ENCODER_SCROLL_STEP
 *  @param reverse  0 = 正转向下滚；非 0 = 反向（正转向上滚）
 *  @return 1 = 已处理（页面应返回 0 消费掉这次转动）；0 = 没有可滚的容器
 *          （父 / 框架可以接着处理）。
 *
 *  脚本里对应的是 `lv.scroll_step(h, detents[, stepPx[, reverse]])`。 */
int sys_ui_encoder_scroll(struct _lv_obj_t *scroll, int32_t detents,
                          int32_t step_px, int reverse);

/** @return @p id 已构建且在屏幕上（完全打开，或正在拉入 / 推出）时
 *  非零。页面在 tick() 里用它来只在用户能看到时干活。 */
int sys_ui_page_visible(sys_page_id_t id);

/** 用户点了某个已安装小程序在页面里的磁贴：请主循环启动
 *  sys_apps_scan() 中该下标的那个应用。 */
void sys_ui_launch_app(int index);

/** 由希望带回某个后台应用的页面调用：把页面收回，并请主循环把
 *  @p path 带回来。 */
void sys_ui_open_app_path(const char *path);

/** 在当前屏幕上方显示一条短消息，约 2.5 秒。 */
void sys_ui_toast(const char *text);

/*============================================================================
 * 5. 小程序
 *
 * 产品指定的挂载文件系统目录（sys_apps_dir()，手表示例里是
 * "watch/apps"）里的一切都是可安装应用：一个带小头部注释的
 * JerryScript 程序
 *
 *     // @name  微信
 *     // @color 0x07c160
 *     // @icon  微
 *     // @resident 1        帧驱动，在后台继续运行
 *
 * 每个应用目录还必须在 res/ 下放一个 logo.png（52×52，圆角方块），它是这个
 * 应用的**图标**：启动器网格、主界面上的应用入口都用它。@icon 字形只是没
 * 有 logo.png 时的退路，@color 是退路图标的底色。
 *
 * 常驻应用构建 UI 后注册 sys.frame(fn, ms)：框架在前台*和*后台都调用该
 * 帧，所以隐藏它只是拿走它的屏幕。旧式应用（无该指令）运行时独占 UI
 * 任务，并以 `while (!sys.exited())` 循环。
 *==========================================================================*/

#define SYS_APP_MAX       16          /* 启动器列出的小程序数量 */
#define SYS_BG_STATE_MAX  64          /* sys.background() 负载大小 */
#define SYS_APP_LOGO_MAX  160         /* logo 路径缓冲（含 NUL） */

typedef struct
{
    char     name[40];                  /**< 启动器标题（UTF-8）           */
    char     path[128];                 /**< 例如 "watch/apps/weixin/main.js" */
    char     icon[8];                   /**< 一个 UTF-8 字形               */
    uint32_t color;                     /**< 0xRRGGBB 强调色               */
    int      resident;                  /**< 1 = `// @resident 1`：帧驱动，
                                         *   能挺过 隐藏后台               */
} sys_app_t;

/** 必要时挂载卷并枚举应用目录。
 *
 *  @param apps  输出数组（可为 NULL，此时只计数）。
 *  @param max   @p apps 的容量。
 *  @return 找到的应用数量（目录不存在时为 0）。 */
int sys_apps_scan(sys_app_t *apps, int max);

/** 应用图标的设备路径：`<应用目录>/res/logo.png`。
 *
 *  每个 JS 小应用都要在 res/ 下放一个 logo.png；显示应用入口的地方（启动器
 *  网格、主界面上的图标）用它当图标，缺失时才回退到 @icon 字形 + @color 底色。
 *  扁平的单文件应用（"watch/apps/foo.js"）没有自己的目录，永远返回 0。
 *
 *  @param entry  应用入口路径（sys_app_t.path，形如 ".../main.js"）。
 *  @param buf    输出缓冲，成功时写入 "…/res/logo.png"（含 NUL）。
 *  @param len    缓冲长度。
 *  @return 1 = 有 logo（buf 已写入）；0 = 没有 / 路径不合法 / 缓冲太小。 */
int sys_apps_logo(const char *entry, char *buf, unsigned len);

/** 打开一个应用。
 *
 *  旧式应用运行到退出为止，阻塞调用方（UI 任务）；返回值是它的结果。
 *  常驻应用（`@resident 1`）被交给后台服务，顶层一跑完就返回：从那时起
 *  应用由帧驱动，前台和后台都一样。
 *
 *  如果应用在后台（它有一个会话），保存的状态会通过 sys.resume() 交还，
 *  会话随后被丢弃 —— 打开应用总是从隐藏副本停下的地方继续。
 *
 *  @return 应用正常结束（或已启动）时 0，被返回键停止时 1，
 *          加载/引擎错误时 -1。 */
int sys_apps_run(const sys_app_t *app);

/** 在页面容器里（sys_page.h 的 SYS_PAGE_APP 类型）而不是共享的应用
 *  屏幕上运行一个已安装小程序：脚本绘制进框架拥有的 @p root，服务钩子
 *  从不为它加载屏幕，也不记录后台会话。
 *
 *  @param root   用于绘制的容器（已设定尺寸、已裁剪）。
 *  @param entry  启动器名字或脚本路径（"music"、
 *                "watch/apps/music/main.js"）。
 *  @return 启动成功 0；@p entry 未知、页面已托管应用，或程序不是帧驱动的
 *          （`// @resident 1` —— 阻塞式的会冻住页面后面的框架）时 -1。 */
int sys_apps_run_page(struct _lv_obj_t *root, const char *entry);

/** 结束页面托管的应用（如果有）：它被停止，控件从容器里清除，什么都不
 *  留下 —— 框架从不会为它看到会话。页面没有托管任何应用时什么也不做。 */
void sys_apps_page_end(void);

/*============================================================================
 * 6. 后台会话
 *
 * 用户在小程序里按 返回 时，框架询问是结束应用还是隐藏它。
 * "隐藏后台" 记录一个会话：框架回到主界面，应用的屏幕没了，但应用在原生
 * 一侧正在跑的东西继续运行 —— 最明显的是扬声器上循环播放的曲目。
 *
 * 会话按最近打开顺序保存（下标 0 = 最后打开的应用），这也正是列出它们
 * 的页面想要的顺序。
 *==========================================================================*/

/** 该行记住多少个隐藏应用（最旧的被丢弃）。 */
#define SYS_BG_MAX        8

/** 为后台应用保留的最长曲目路径（恢复的会话）。 */
#define SYS_BG_TRACK_MAX  128

/** 一个隐藏应用。 */
typedef struct sys_bg_session_s
{
    char     path[128];                 /**< 入口脚本，标识应用            */
    char     name[40];                  /**< 启动器标题（UTF-8）           */
    char     icon[8];                   /**< 一个 UTF-8 字形               */
    char     state[SYS_BG_STATE_MAX];   /**< sys.background() 负载         */
    char     track[SYS_BG_TRACK_MAX];   /**< 通道恢复时重新启动的 WAV
                                         *   （"" = 无）                    */
    uint32_t color;                     /**< 0xRRGGBB 强调色               */
    uint8_t  media;                     /**< 1 = 该应用占用音频通道
                                         *   （它有曲目或片段要播放）       */
    uint8_t  playing;                   /**< 1 = 它此刻正持有通道
                                         *   （绿点）                       */
    uint8_t  loop;                      /**< 1 = 曲目是循环 WAV            */
    uint8_t  video;                     /**< 1 = 片段仍在解码，
                                         *   声音送往扬声器                 */
    uint8_t  resident;                  /**< 1 = 应用本身仍在运行（帧驱动）：
                                         *   它自己喂自己的设备，这条记录
                                         *   只说明它还活着                 */
} sys_bg_session_t;

/** @return 此刻有多少应用在后台。 */
int  sys_sessions_count(void);

/** @p mru 处的会话（0 = 最近打开），越界时为 NULL。 */
const sys_bg_session_t *sys_sessions_at(int mru);

/*============================================================================
 * 7. 一级界面
 *
 * 一级界面是一张链表：表头永远是主界面（框架固化，不可删不可移），后面按
 * 用户排的顺序挂着内置 C 应用页和已安装的常驻小程序。分页器一页对应一个
 * 节点，左右滑动就是沿链表走。
 *
 * 内置 C 应用页由产品注册（sys_deck_register）；小程序不需要注册 —— 装了
 * 并且标了 `// @resident 1` 就自动成为候选。用户的增删调序记在 home_cfg
 * 里（第 0 行仍是主界面），重启后保持。
 *
 * 内置 C 应用页的四个回调都由框架在 UI 任务里调用：
 *
 *     build(page)   首次进入这一页时画一次（可重复调用，句柄要重赋）
 *     show()        这一页进入视野
 *     hide()        这一页离开视野
 *     tick()        ~100 ms 一次，仅这一页正在显示时
 *==========================================================================*/

typedef enum
{
    SYS_DECK_HOME = 0,      /**< 表头：主界面，固化，不可删不可移        */
    SYS_DECK_C    = 1,      /**< 内置 C 应用页                           */
    SYS_DECK_JS   = 2       /**< 已安装的常驻小程序（@resident 1）       */
} sys_deck_kind_t;

/** 一个可以当一级页面的内置 C 应用。字符串借用，框架不拷贝。 */
typedef struct sys_deck_app_s
{
    const char *id;         /**< 身份，持久化为 "c:<id>"（NULL → name）  */
    const char *name;       /**< 列表标题（UTF-8）                       */
    const char *icon;       /**< 一个字形，可为 NULL                      */
    uint32_t    color;      /**< 图标底色 0xRRGGBB                       */

    void (*build)(struct _lv_obj_t *page);  /**< 画进这一页（可选）      */
    void (*show)(void);     /**< 进入视野（可选）                        */
    void (*hide)(void);     /**< 离开视野（可选）                        */
    void (*tick)(void);     /**< 可见时 ~100 ms 一次（可选）             */

    /** 表冠：这一页在屏幕上时收到编码器事件（语义同 sys_page_t.encoder）。
     *  可为 NULL —— 交给框架，转动就是翻到相邻的一级界面。 */
    sys_encoder_fn encoder;
} sys_deck_app_t;

/** 注册一个内置 C 应用页（它是否显示在一级页面里仍由用户决定）。
 *  在 sys_framework_run() 之前调用。
 *  @return 成功 0；@p app 为 NULL、没有身份、身份重复或表满（8 个）-1。 */
int sys_deck_register(const sys_deck_app_t *app);

/** 链表长度（含表头），至少 1。 */
int sys_deck_count(void);

/** 第 @p idx 项的显示名；越界 NULL。第 0 项是当前主界面。 */
const char *sys_deck_name(int idx);

/** 第 @p idx 项的身份 key，写进 @p buf 并返回它；越界 NULL。
 *  形式："home" / "c:<id>" / "js:<入口路径>"。 */
const char *sys_deck_key(int idx, char *buf, unsigned len);

/** 身份 key 对应的下标；不在一级页面里返回 -1。 */
int sys_deck_index(const char *key);

/** 把一个应用追加到表尾（主界面永远是第一个）。
 *  @return 新下标；key 不认识、已经在里面、不是常驻小程序或放不下 -1。 */
int sys_deck_add(const char *key);

/** 删除一个一级页面。主界面（"home"）不可删。
 *  @return 成功 0；不在里面或是主界面 -1。 */
int sys_deck_del(const char *key);

/** 把第 @p from 项移到第 @p to 项（两者都必须 >= 1 且 < count）。 */
int sys_deck_move(int from, int to);

/** 设置界面的候选行。 */
typedef struct
{
    char     key[128];      /**< 喂给 add/del/move 的身份 key           */
    char     name[40];
    char     icon[8];
    uint32_t color;
    int      resident;      /**< 1 = 能当活页（C 应用页恒为 1）         */
    int      in_deck;       /**< 1 = 已经在一级页面里                   */
    int      deck_index;    /**< in_deck 时的下标，否则 -1              */
} sys_deck_cand_t;

/** 列出所有候选（已注册的 C 应用页 + 已安装的小程序）。
 *  @return 写入 @p out 的行数；@p out 为 NULL 时只返回总数（便于探测）。 */
int sys_deck_candidates(sys_deck_cand_t *out, int max);

/*============================================================================
 * 8. 时间
 *==========================================================================*/

/** 分解后的本地时间。 */
typedef struct
{
    int year;
    int month;      /**< 1..12  */
    int day;        /**< 1..31  */
    int weekday;    /**< 0 = 星期日 */
    int hour;
    int minute;
    int second;
} sys_time_t;

/** 用当前本地时间填充 @p out。@p out 可为 NULL。 */
void sys_time_now(sys_time_t *out);

/*============================================================================
 * 9. 脚本值
 *
 * 框架是 UI 和交互框架，所以它不知道产品能测量哪些值。产品在框架启动
 * 之前注册自己的 getter，它们会出现在主界面和小程序使用的 `sys` 对象上
 * —— sys.hr()、sys.battery()，产品有什么就是什么。
 *==========================================================================*/

/** 给 `sys` 再加一个数值型 getter：此后脚本可以调用 `sys.<name>()`，
 *  以 double 得到 @p fn()。
 *
 *  在 sys_framework_run() 之前调用；框架把这张表复制进它之后创建的每个
 *  realm（主界面和小程序都一样），所以产品永远看不到引擎。
 *
 *  @param name  方法名，生存期超过程序的字符串字面量
 *  @param fn    getter；返回当前值，单位任意
 *  @return 成功 0；名字重复、参数为 NULL 或表已满（8 项）时 -1。 */
int sys_bindings_add_number(const char *name, double (*fn)(void));

/*============================================================================
 * 10. 移植层
 *
 * sys_os_hal.h（已在上面包含）就是框架从操作系统索取的全部：时钟、
 * 睡眠、控制台、RTC、拥有 UI 的任务。每个成员都转发到与平台无关的
 * wsnOS 调用，所以框架本身不需要下层的任何东西。SYS_HAL 是简写：
 *
 *     SYS_HAL->log("[sys] ready\r\n");
 *     SYS_HAL->sleep_ms(16);
 *==========================================================================*/

#ifdef __cplusplus
}
#endif

#endif /* SYS_INTERFACE_H_ */
