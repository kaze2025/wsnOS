/**
 * @file sys_framework.c
 * wsnOS 系统框架任务：LVGL 主循环 + 小程序宿主。
 *
 * 框架与产品无关。app/watch/watch.c（`watch` 示例）交给它一个
 * sys_framework_config_t —— 标题、面板尺寸、存储路径 —— 并注册自己的
 * 主界面；其余一切都在运行时发现：产品登记的索引目录里的 JS 主界面、
 * <apps_dir> 下的小程序、BDD 设备背后的硬件（/vbus/lcd、/vbus/touch、
 * /vbus/speaker、/vbus/video、/vbus/sensors）。
 *
 * 一个 wsnOS 任务同时拥有 LVGL *和* JS 引擎（与 app/js_ui_demo.c 相同的
 * 单任务约定）；传感器任务属于 /vbus/sensors 设备。该任务只通过通用的
 * wsnOS 接口创建显示 —— 这里没有 Win32 调用 —— 所以同一个文件可以跑在
 * 提供相同设备的板子上。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#if (CONFIG_JS > 0)
#include "js_background_service.h"
#include "js_bindings.h"
#include "js_bindings_audio.h"
#endif
#include "js_bindings_lvgl.h"   /* JS_TOUCH_* 常量：和 JS 运行时无关 */
#include "lv_port.h"

#include "sys_apps.h"
#include "sys_encoder.h"
#include "sys_framework.h"
#include "sys_os_hal.h"
#include "sys_sessions.h"
#include "sys_ui_internal.h"

#include <string.h>

/* 产品未指定时 UI 任务的优先级。 */
#define SYS_DEFAULT_PRIO        6

static const sys_framework_config_t *g_cfg;

/* 由应用列表回调（在 lv_timer_handler 内运行）设置、由主循环消费，
 * 所以 LVGL 绝不会因事件而重入。 */
static int g_pending_launch = -1;
/* 用户在页面里请求的后台应用的入口脚本。
 * 由页面回调（在 lv_timer_handler 内）记录，由主循环启动，
 * 与在应用列表里点一下完全相同。 */
static char g_pending_resume[128];

static const char *str_or_empty(const char *s)
{
    return (s != NULL) ? s : "";
}

#if (CONFIG_JS > 0)
/* 框架事件码（SYS_ENCODER_*）对应的脚本 `type`（sys.onEncoder()）。
 * 脚本看到的是字符串，和两份 C 端的事件码都没有数值关系。 */
static const char *encoder_name(int type)
{
    switch (type)
    {
        case SYS_ENCODER_ROTATE: return "rotate";
        case SYS_ENCODER_DOWN:   return "down";
        case SYS_ENCODER_UP:     return "up";
        case SYS_ENCODER_CLICK:  return "click";
        case SYS_ENCODER_DOUBLE: return "double";
        case SYS_ENCODER_LONG:   return "long";
        default:                 return "?";
    }
}
#endif

/* /vbus/encoder 的一个事件（已经由 sys_encoder.c 翻译成 SYS_ENCODER_*），
 * 按触摸同样的规矩往里到外冒泡：
 *
 *   屏幕上那个小程序  sys.onEncoder()      true = 交还
 *   当前页面（C 页）  sys_page_t.encoder   true = 交还
 *   框架              转动 = 左右切换一级界面
 *
 * 谁消费（返回 false / 没表态）就到此为止。没有 JS 时直接进页面 / 框架
 * —— C 主界面和一级界面照样能用表冠。 */
static void encoder_event(int type, int32_t delta, uint32_t held_ms)
{
#if (CONFIG_JS > 0)
    if (js_bg_encoder_event(encoder_name(type), delta, held_ms))
    {
        return;                 /* 小程序消费了 */
    }
#endif
    sys_ui_encoder_event(type, delta, held_ms);
}

const sys_framework_config_t *sys_framework_config(void)
{
    return g_cfg;
}

const char *sys_apps_dir(void)
{
    return str_or_empty((g_cfg != NULL) ? g_cfg->apps_dir : NULL);
}

const char *sys_home_cfg(void)
{
    return str_or_empty((g_cfg != NULL) ? g_cfg->home_cfg : NULL);
}

const char *sys_fs_root(void)
{
    return str_or_empty((g_cfg != NULL) ? g_cfg->fs_root : NULL);
}

int sys_panel_round(void)
{
    return (g_cfg != NULL && g_cfg->round != 0) ? 1 : 0;
}

static void sys_on_launch(int index)
{
    g_pending_launch = index;
}

/* 在拥有该任务的脚本（JS 主界面、旧式小程序）每次 os.sleep() 时运行。
 * 两件事：后台音频提升，以及常驻应用的帧 —— 隐藏一个帧驱动的应用，
 * 不能仅仅因为主界面正忙于跑自己的循环就把它冻住。 */
static void framework_tick(void)
{
    sys_sessions_tick();
#if (CONFIG_JS > 0)
    js_bg_pump(SYS_HAL->now_ms());
#endif
}

static void sys_on_bg_open(const char *path)
{
    if (path == NULL)
    {
        g_pending_resume[0] = '\0';
        return;
    }
    strncpy(g_pending_resume, path, sizeof(g_pending_resume) - 1);
    g_pending_resume[sizeof(g_pending_resume) - 1] = '\0';
}

static void sys_task(void)
{
    const sys_framework_config_t *cfg = g_cfg;
    uint32_t wait_ms;

#if (CONFIG_JS > 0)
    SYS_HAL->log("[sys] system framework starting: %s (LVGL 9.6 + JerryScript)\r\n",
                 str_or_empty(cfg->title));
#else
    SYS_HAL->log("[sys] system framework starting: %s (LVGL 9.6, C apps only)\r\n",
                 str_or_empty(cfg->title));
#endif

    /* 面板是移植层独占打开的 BDD 设备（/vbus/lcd），所以尺寸和窗口标题
     * 通过移植层设置，而不是在这里打开显示。把尺寸留为 0 的产品沿用
     * 移植层自己的默认值，而不是从这里继承尺寸。 */
    if (cfg->width > 0 && cfg->height > 0)
    {
        lv_port_set_resolution(cfg->width, cfg->height);
    }
    lv_port_set_title(str_or_empty(cfg->title));

#if (CONFIG_JS > 0)
    /* 带脚本时由绑定层开面板（它还要挂 A: 盘、注册 lv.* 对象）。 */
    if (js_bindings_lvgl_setup() != 0)
    {
        SYS_HAL->log("[sys] display init failed\r\n");
        while (1)
        {
            SYS_HAL->sleep_ms(1000);
        }
    }
#endif

    /* 没有 JS 时 sys_ui_init() 自己调用 lv_port_display_init()。 */
    if (sys_ui_init(sys_on_launch) != 0)
    {
        SYS_HAL->log("[sys] UI init failed\r\n");
        while (1)
        {
            SYS_HAL->sleep_ms(1000);
        }
    }

    /* 页面请求的后台应用从这里交回。 */
    sys_ui_set_bg_open_cb(sys_on_bg_open);

    /* 旋转编码器（表冠）：/vbus/encoder。没有这个设备的机器上只记一行
     * 日志，之后 poll() 什么都不做。事件跟着屏幕走 —— 屏幕上那个小程序
     * 的 sys.onEncoder() 收（见下面主循环）。
     *
     * 转动的反向防抖窗口由产品在配置里给（0 = 默认）：顺着转时蹦出的
     * 反方向一格在窗口内丢掉。先设好再初始化，启动日志里就能看到生效值。 */
    sys_encoder_set_debounce(cfg->encoder_debounce_ms);
    sys_encoder_init();
    sys_encoder_set_handler(encoder_event);

    /* 脚本运行期间，本任务阻塞在 sys_apps_run() 里，所以循环底部的
     * sys_sessions_tick() 不会执行。脚本的 os.sleep() 是它唯一交回 CPU
     * 的地方，于是 tick 在那里顺带执行 —— 运行中的应用也是在那里从后台
     * 手里接管音频通道（前台优先，然后按最近使用顺序轮到隐藏的应用；
     * 见 sys_sessions.h）。 */
#if (CONFIG_JS > 0)
    js_bindings_set_tick_cb(framework_tick);

    /* 应用在向扬声器请求通道的那一刻就占据它，这就是静音应用（地图、
     * 计时器）能在后台音乐之上运行而不停掉它的原因。 */
    js_bindings_audio_set_claim_cb(sys_sessions_foreground_claim);

    SYS_HAL->log("[sys] %d mini-program(s) installed in %s\r\n",
                 sys_apps_scan(NULL, 0), sys_apps_dir());
#else
    (void)framework_tick;
#endif

#if (CONFIG_JS > 0)
    while (js_bindings_lvgl_ready())
#else
    while (!lv_port_display_closed())
#endif
    {
        /* 编码器属于"屏幕上的那个应用"：context 一换（进应用 / 回主界面 /
         * 换一级页面），上一屏没消费的按下、松开、手势就作废。 */
#if (CONFIG_JS > 0)
        sys_encoder_poll(js_bg_owner_foreground());
#else
        sys_encoder_poll(0);
#endif

        if (g_pending_launch >= 0)
        {
            sys_app_t apps[SYS_APP_MAX];
            int        index = g_pending_launch;
            int        count;

            g_pending_launch = -1;

            count = sys_apps_scan(apps, SYS_APP_MAX);
            if (index < count)
            {
                (void)sys_apps_run(&apps[index]);
            }
            else
            {
                sys_ui_toast("小程序已不存在");
            }
        }

        if (g_pending_resume[0] != '\0')
        {
            sys_app_t apps[SYS_APP_MAX];
            char      path[sizeof(g_pending_resume)];
            int       count;
            int       i;

            memcpy(path, g_pending_resume, sizeof(path));
            g_pending_resume[0] = '\0';

            count = sys_apps_scan(apps, SYS_APP_MAX);
            for (i = 0; i < count; i++)
            {
                if (strcmp(apps[i].path, path) == 0)
                {
                    break;
                }
            }
            if (i < count)
            {
                /* sys_apps_run() 找到会话，把它的负载交给
                 * sys.resume()，并删除它的记录。 */
                (void)sys_apps_run(&apps[i]);
            }
            else
            {
                /* 它在后台时被卸载了。 */
                sys_sessions_remove(path);
                sys_ui_bg_refresh();
                sys_ui_toast("小程序已不存在");
            }
        }

        /* 一级页面挂起的活（重建分页器、启动某一页里的 JS 应用）也在这里
         * 做：它们会重排 LVGL 并启动脚本，不能从事件回调里重入。 */
        sys_ui_deck_tick_pending();

        /* 主界面需要启动时在这里启动。JS 主界面随即独占该任务（它自己
         * 驱动 LVGL），框架停止它后才返回；C 主界面画完就返回。 */
        if (sys_ui_home_needs_start())
        {
            sys_ui_home_start();
        }

        wait_ms = (uint32_t)lv_timer_handler();

        /* 维持隐藏应用循环播放的曲目；过去要轮询扬声器的脚本已经没了。
         * 没有会话占用媒体时无事可做。 */
        sys_sessions_tick();

        /* 每个常驻小程序都在这里获得自己的帧 —— 屏幕上的那个以及它后面
         * 的那些。正是这一点让 隐藏后台 成为"屏幕没了"，而不是"应用停止
         * 了"。 */
#if (CONFIG_JS > 0)
        js_bg_pump(SYS_HAL->now_ms());
#endif

        if (lv_port_display_closed())
        {
            SYS_HAL->log("[sys] window closed, exiting.\r\n");
            SYS_HAL->console_flush();
            SYS_HAL->system_exit(0);
        }

        if (wait_ms < 2)
        {
            wait_ms = 2;
        }
        else if (wait_ms > 10)
        {
            wait_ms = 10;
        }
        SYS_HAL->sleep_ms(wait_ms);
    }

    while (1)
    {
        SYS_HAL->sleep_ms(1000);
    }
}

void sys_framework_run(const sys_framework_config_t *cfg)
{
    uint32_t prio;

    if (cfg == NULL)
    {
        SYS_HAL->log("[sys] no configuration, not starting\r\n");
        return;
    }

    g_cfg = cfg;

    prio = (cfg->task_prio != 0) ? cfg->task_prio : SYS_DEFAULT_PRIO;

    /* 栈的默认值和它的上限属于移植层；这里的 0 表示使用框架通常需要的
     * 量。 */
    (void)SYS_HAL->task_start(cfg->task_name, sys_task, prio, cfg->task_stack);
}

#else

#include "sys_framework.h"

void sys_framework_run(const sys_framework_config_t *cfg) { (void)cfg; }
const sys_framework_config_t *sys_framework_config(void) { return NULL; }
const char *sys_apps_dir(void) { return ""; }
const char *sys_home_cfg(void) { return ""; }
const char *sys_fs_root(void) { return ""; }

#endif /* CONFIG_LVGL */
