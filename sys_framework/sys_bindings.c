/**
 * @file sys_bindings.c
 * 系统框架宿主对象（`sys`）的 JerryScript 绑定。
 *
 * 形状与 third_party/os_port/js/js_bindings.c 相同：普通 JS 对象上的外部
 * 函数。时钟来自 sys_time.h，toast 经由 LVGL 宿主 UI，离开应用是与 C 侧
 * 返回按钮共享的一个标志 —— 这里不抛异常，所以小程序总能跑完它的循环
 * 并做清理。
 *
 * 框架一无所知的值（心率、电量……）没有内置：产品在框架启动之前用
 * sys_bindings_add_number() 注册它们，之后创建的每个 realm 也都会得到。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0) && (CONFIG_JS > 0)

#include "sys_bindings.h"

#include "sys_apps.h"
#include "sys_time.h"
#include "sys_ui_internal.h"

#include "jerryscript.h"
#include "js_background_service.h"
#include "js_engine.h"

#include "sys_os_hal.h"

#include <stdio.h>
#include <string.h>

#define SYS_NOTIFY_MAX   120

/* 每个脚本一份（owner 0 = 系统/主界面，1..N = 应用，见
 * js_engine_owner()）：用 sys.onBack() 注册的 JS 函数。同一个引擎里活着
 * 的两个应用绝不能互相替对方应答返回键，结束一个也不能释放另一个的
 * 处理器。 */
#define SYS_OWNERS  JS_ENGINE_OWNER_MAX

typedef struct
{
    jerry_value_t back_fn;   /* 没有时为 undefined */
    int           bound;
    int           back_asked; /* 这次返回，脚本调了 sys.askBack() */
} sys_own_t;

static sys_own_t g_own[SYS_OWNERS];

static sys_own_t *own_of(int owner)
{
    if (owner < 0 || owner >= SYS_OWNERS)
    {
        owner = JS_ENGINE_OWNER_SYSTEM;
    }
    return &g_own[owner];
}

/*----------------------------------------------------------------------------
 * 产品提供的值：sys.<name>() -> number
 *
 * 框架是 UI/交互框架，所以它不知道产品能测量哪些值。产品在这里注册
 * 它的 getter（见 sys_bindings_add_number()）；每一个都变成 `sys` 对象上
 * 的普通外部函数，对脚本来说与内置函数无法区分。
 *
 * 表在框架创建 realm 之前填好，并在构建每个 realm 时读取，所以在启动时
 * 做的注册能到达每个引擎（主界面、小程序），而调用方无需知道有多少个。
 *--------------------------------------------------------------------------*/
#define SYS_EXT_MAX     8

typedef struct
{
    const char *name;           /* 借用：产品里的字符串字面量 */
    double    (*fn)(void);
} sys_ext_t;

static sys_ext_t g_ext[SYS_EXT_MAX];
static int       g_ext_count;

int sys_bindings_add_number(const char *name, double (*fn)(void))
{
    int i;

    if (name == NULL || fn == NULL || g_ext_count >= SYS_EXT_MAX)
    {
        return -1;
    }
    for (i = 0; i < g_ext_count; i++)
    {
        if (strcmp(g_ext[i].name, name) == 0)
        {
            return -1;              /* 每个名字一个 getter */
        }
    }

    g_ext[g_ext_count].name = name;
    g_ext[g_ext_count].fn   = fn;
    g_ext_count++;
    return 0;
}

/* 表里每个槽位一个 JerryScript 外部函数。使用生成的处理函数，而不是把
 * 下标存到函数对象上：槽位是编译期常量，所以调用不需要额外的 JS 对象
 * 查找。 */
#define SYS_EXT_HANDLER(n)                                                      static jerry_value_t sys_ext_handler_##n(const jerry_call_info_t *ci,                                                const jerry_value_t args[],                                                 const jerry_length_t count)        {                                                                               (void)ci; (void)args; (void)count;                                          return jerry_number(g_ext[n].fn());                                     }

SYS_EXT_HANDLER(0)
SYS_EXT_HANDLER(1)
SYS_EXT_HANDLER(2)
SYS_EXT_HANDLER(3)
SYS_EXT_HANDLER(4)
SYS_EXT_HANDLER(5)
SYS_EXT_HANDLER(6)
SYS_EXT_HANDLER(7)

static jerry_external_handler_t ext_handler(int i)
{
    static const jerry_external_handler_t handlers[SYS_EXT_MAX] =
    {
        sys_ext_handler_0, sys_ext_handler_1,
        sys_ext_handler_2, sys_ext_handler_3,
        sys_ext_handler_4, sys_ext_handler_5,
        sys_ext_handler_6, sys_ext_handler_7,
    };

    return handlers[i];
}

/*----------------------------------------------------------------------------
 * 时间
 *--------------------------------------------------------------------------*/
static jerry_value_t sys_time(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    sys_time_t t;
    char         buf[8];

    (void)ci; (void)args; (void)count;

    sys_time_now(&t);
    snprintf(buf, sizeof(buf), "%02d:%02d", t.hour, t.minute);
    return jerry_string_sz(buf);
}

static jerry_value_t sys_sec(const jerry_call_info_t *ci,
                               const jerry_value_t args[],
                               const jerry_length_t count)
{
    sys_time_t t;

    (void)ci; (void)args; (void)count;

    sys_time_now(&t);
    return jerry_number((double)t.second);
}

static jerry_value_t sys_date(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    sys_time_t t;
    char         buf[48];

    (void)ci; (void)args; (void)count;

    sys_time_now(&t);
    snprintf(buf, sizeof(buf), "%d月%d日 %s", t.month, t.day,
             sys_time_weekday(t.weekday));
    return jerry_string_sz(buf);
}

/*----------------------------------------------------------------------------
 * 副作用
 *--------------------------------------------------------------------------*/
static jerry_value_t sys_notify(const jerry_call_info_t *ci,
                                  const jerry_value_t args[],
                                  const jerry_length_t count)
{
    jerry_value_t s;
    jerry_size_t   full_len;
    size_t         len;
    int            truncated = 0;
    char           buf[SYS_NOTIFY_MAX];

    (void)ci;

    if (count < 1)
    {
        return jerry_undefined();
    }

    s = jerry_value_to_string(args[0]);
    if (jerry_value_is_exception(s))
    {
        jerry_value_free(s);
        return jerry_undefined();
    }

    full_len = jerry_string_size(s, JERRY_ENCODING_UTF8);
    len = (size_t)full_len;
    if (len > sizeof(buf) - 1u)
    {
        len = sizeof(buf) - 1u;
        truncated = 1;
    }

    if (len > 0)
    {
        jerry_string_to_buffer(s, JERRY_ENCODING_UTF8, (jerry_char_t *)buf, len);
    }
    if (truncated)
    {
        /* 不要在 UTF-8 序列中间截断。 */
        while (len > 0 && ((unsigned char)buf[len] & 0xC0u) == 0x80u)
        {
            len--;
        }
    }
    buf[len] = '\0';
    if (len > 0)
    {
        sys_ui_toast(buf);
    }

    jerry_value_free(s);
    return jerry_undefined();
}

static jerry_value_t sys_exit(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;

    /* 无条件：与返回按钮不同，这里没有处理器可询问。
     * 脚本通过 sys.exited() 自己离开循环。 */
    sys_apps_force_exit();
    return jerry_undefined();
}

/* sys.open(name) —— 离开 JS 主界面，打开框架的某个屏幕。
 * 名字列在 docs/SYS_FRAMEWORK.md（主界面快捷入口）：
 *
 *   "apps"                     落点页面（sys_page_set_return()）
 *   "music" "map" "video" ……   产品应用目录下的小程序，
 *                              用文件夹名或它的 .js 文件名
 *
 * JS 主界面脚本独占 UI 任务，所以框架无法在点击回调内部切换屏幕：请求被
 * 记录，脚本被要求停止，框架在循环结束后执行该请求。这与一次滑动走的
 * 是同一条路径。 */
static jerry_value_t sys_open(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    jerry_value_t s;
    jerry_size_t   len;
    char           buf[24];

    (void)ci;

    if (count < 1)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "sys.open(): name expected");
    }

    s = jerry_value_to_string(args[0]);
    if (jerry_value_is_exception(s))
    {
        jerry_value_free(s);
        return jerry_undefined();
    }

    len = jerry_string_size(s, JERRY_ENCODING_UTF8);
    if (len > sizeof(buf) - 1u)
    {
        len = sizeof(buf) - 1u;
    }
    if (len > 0)
    {
        jerry_string_to_buffer(s, JERRY_ENCODING_UTF8, (jerry_char_t *)buf, len);
    }
    buf[(size_t)len] = '\0';
    jerry_value_free(s);

    if (sys_ui_home_open(buf) != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "sys.open(): unknown name");
    }
    return jerry_undefined();
}

/* sys.background(state) —— 发布应用被隐藏后继续运行所需要的东西。宿主
 * 把字符串存进应用的会话（见 sys_sessions.h），脚本再次运行时通过
 * sys.resume() 交还；从不调用它的脚本以 "" 恢复。 */
static jerry_value_t sys_background(const jerry_call_info_t *ci,
                                      const jerry_value_t args[],
                                      const jerry_length_t count)
{
    jerry_value_t s;
    jerry_size_t   len;
    char           buf[SYS_BG_STATE_MAX];

    (void)ci;

    if (count < 1)
    {
        sys_apps_set_state(NULL);         /* 没有要记住的 */
        return jerry_undefined();
    }

    s = jerry_value_to_string(args[0]);
    if (jerry_value_is_exception(s))
    {
        jerry_value_free(s);
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "sys.background(): string expected");
    }
    len = jerry_string_size(s, JERRY_ENCODING_UTF8);
    if (len > sizeof(buf) - 1u)
    {
        len = sizeof(buf) - 1u;             /* 负载是机器状态 */
    }
    if (len > 0)
    {
        jerry_string_to_buffer(s, JERRY_ENCODING_UTF8, (jerry_char_t *)buf, len);
    }
    buf[(size_t)len] = '\0';
    jerry_value_free(s);

    sys_apps_set_state(buf);
    return jerry_undefined();
}

/* sys.resume() -> String。全新启动时为 ""。 */
static jerry_value_t sys_resume(const jerry_call_info_t *ci,
                                  const jerry_value_t args[],
                                  const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;
    return jerry_string_sz(sys_apps_resume_state());
}

static jerry_value_t sys_on_back(const jerry_call_info_t *ci,
                                   const jerry_value_t args[],
                                   const jerry_length_t count)
{
    (void)ci;

    if (count < 1 || !jerry_value_is_function(args[0]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "sys.onBack(): function expected");
    }

    jerry_value_free(own_of(js_engine_owner())->back_fn);
    own_of(js_engine_owner())->back_fn = jerry_value_copy(args[0]);
    return jerry_undefined();
}

/* sys.askBack()：让框架弹出标准的「结束应用 / 隐藏后台」询问框。
 *
 * 应用在 sys.onBack() 里调它，然后返回 true（这次返回到此为止，等用户
 * 选择）。**不调它就直接返回**的话，框架按"没有意见"处理 —— 结束应用。
 * 这就是标准：框架只提供接口，弹什么、什么时候弹由应用决定。 */
static jerry_value_t sys_ask_back(const jerry_call_info_t *ci,
                                    const jerry_value_t args[],
                                    const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;

    own_of(js_engine_owner())->back_asked = 1;
    sys_apps_ask_exit();
    return jerry_undefined();
}

static jerry_value_t sys_exited(const jerry_call_info_t *ci,
                                  const jerry_value_t args[],
                                  const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;
    return jerry_boolean(sys_apps_exit_requested() != 0);
}

/*----------------------------------------------------------------------------
 * 帧模型（常驻小程序）
 *--------------------------------------------------------------------------*/
/* sys.frame(fn[, periodMs]) —— 应用的帧：后台服务按宿主时钟每隔
 * periodMs 毫秒在前台和后台一样调用 fn，参数是经过的毫秒数。注册它就是
 * 让应用成为常驻应用；不注册的脚本是一次性的，顶层返回时结束。 */
static jerry_value_t sys_frame(const jerry_call_info_t *ci,
                                 const jerry_value_t args[],
                                 const jerry_length_t count)
{
    double period = 0.0;

    (void)ci;

    if (count < 1 || !jerry_value_is_function(args[0]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "sys.frame(): function expected");
    }
    if (count > 1 && jerry_value_is_number(args[1]))
    {
        period = jerry_value_as_number(args[1]);
    }
    if (period < 0.0)
    {
        period = 0.0;
    }
    if (period > 60000.0)
    {
        period = 60000.0;
    }
    if (js_bg_register_frame(args[0], (uint32_t)period) != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "sys.frame(): only a resident mini-program "
                              "(// @resident 1) has frames");
    }
    return jerry_undefined();
}

/* sys.onShow(fn) / sys.onHide(fn) —— 应用回到屏幕 / 进入后台。帧是应用
 * 干活的地方；这两个用于只在屏幕上才有意义的事（重绘后台帧不被允许
 * 绘制的部分、停止动画……）。 */
static jerry_value_t sys_on_show(const jerry_call_info_t *ci,
                                   const jerry_value_t args[],
                                   const jerry_length_t count)
{
    (void)ci;

    if (count < 1 || !jerry_value_is_function(args[0]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "sys.onShow(): function expected");
    }
    (void)js_bg_register_show(args[0]);
    return jerry_undefined();
}

static jerry_value_t sys_on_hide(const jerry_call_info_t *ci,
                                   const jerry_value_t args[],
                                   const jerry_length_t count)
{
    (void)ci;

    if (count < 1 || !jerry_value_is_function(args[0]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "sys.onHide(): function expected");
    }
    (void)js_bg_register_hide(args[0]);
    return jerry_undefined();
}

/* sys.onEncoder(fn[, ...]) —— 旋转编码器（表冠）：
 *
 *     sys.onEncoder(function (type, delta, heldMs) { ... });
 *
 *   type   "rotate" | "down" | "up" | "click" | "double" | "long"
 *   delta  转动：转过的格数，正 = 顺时针 / 向前（其它事件为 0）
 *   heldMs 长按：已经按住的毫秒数（其它事件为 0）
 *
 * 只有**屏幕上的那个应用**收得到（用户摸的界面在哪儿，编码器就属于哪儿）。
 * 和 sys.onBack() 一样按应用各存一份；事件由框架的编码器轮询送进来，脚本
 * 不需要自己读设备。 */
static jerry_value_t sys_on_encoder(const jerry_call_info_t *ci,
                                      const jerry_value_t args[],
                                      const jerry_length_t count)
{
    (void)ci;

    if (count < 1 || !jerry_value_is_function(args[0]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "sys.onEncoder(): function expected");
    }
    if (js_bg_register_encoder(args[0]) != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "sys.onEncoder(): only a resident mini-program "
                              "(// @resident 1) has an encoder");
    }
    return jerry_undefined();
}

/* sys.audioFocus() -> Boolean：这个应用现在可以把声音送到设备上吗？
 * 只有一个扬声器，屏幕上的应用一发声就拥有它；后台应用只在屏幕上没有
 * 东西播放时保留自己的曲目。持续播放的应用（音乐）在重启曲目前询问，
 * 这样两个应用永远不会争抢设备 —— 它返回 false 期间，
 * os.audio.play() 和后台片段的 PCM 都会被拒绝。 */
static jerry_value_t sys_audio_focus(const jerry_call_info_t *ci,
                                       const jerry_value_t args[],
                                       const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;
    return jerry_boolean(js_bg_focus() != 0);
}

/*----------------------------------------------------------------------------
 * 注册
 *--------------------------------------------------------------------------*/
static int set_prop(jerry_value_t obj, const char *name, jerry_value_t value)
{
    jerry_value_t result = jerry_object_set_sz(obj, name, value);
    int ok = jerry_value_is_exception(result) ? 0 : 1;

    jerry_value_free(result);
    return ok;
}

static int set_fn(jerry_value_t obj, const char *name,
                  jerry_external_handler_t handler)
{
    jerry_value_t fn = jerry_function_external(handler);
    int ok = set_prop(obj, name, fn);

    jerry_value_free(fn);
    return ok;
}

int sys_bindings_init(void)
{
    jerry_value_t global;
    jerry_value_t sys_obj;
    int ok = 1;
    int i;

    global = jerry_current_realm();
    sys_obj = jerry_object();

    ok = set_fn(sys_obj, "time",       sys_time)       && ok;
    ok = set_fn(sys_obj, "sec",        sys_sec)        && ok;
    ok = set_fn(sys_obj, "date",       sys_date)       && ok;
    ok = set_fn(sys_obj, "notify",     sys_notify)     && ok;
    ok = set_fn(sys_obj, "exit",       sys_exit)       && ok;
    ok = set_fn(sys_obj, "exited",     sys_exited)     && ok;
    ok = set_fn(sys_obj, "onBack",     sys_on_back)    && ok;
    ok = set_fn(sys_obj, "askBack",    sys_ask_back)   && ok;
    ok = set_fn(sys_obj, "open",       sys_open)       && ok;
    ok = set_fn(sys_obj, "background", sys_background) && ok;
    ok = set_fn(sys_obj, "resume",     sys_resume)     && ok;
    ok = set_fn(sys_obj, "frame",      sys_frame)      && ok;
    ok = set_fn(sys_obj, "onShow",     sys_on_show)    && ok;
    ok = set_fn(sys_obj, "onHide",     sys_on_hide)    && ok;
    ok = set_fn(sys_obj, "onEncoder",  sys_on_encoder) && ok;
    ok = set_fn(sys_obj, "audioFocus", sys_audio_focus) && ok;

    /* 产品注册的任何东西（心率、电量……）。 */
    for (i = 0; i < g_ext_count; i++)
    {
        ok = set_fn(sys_obj, g_ext[i].name, ext_handler(i)) && ok;
    }

    ok = set_prop(global, "sys", sys_obj) && ok;

    jerry_value_free(sys_obj);
    jerry_value_free(global);

    for (i = 0; i < SYS_OWNERS; i++)
    {
        g_own[i].back_fn = jerry_undefined();
        g_own[i].bound   = 1;
    }

    return ok ? 0 : -1;
}

void sys_bindings_deinit(void)
{
    int i;

    for (i = 0; i < SYS_OWNERS; i++)
    {
        sys_own_t *o = &g_own[i];

        if (o->bound && jerry_value_is_function(o->back_fn))
        {
            jerry_value_free(o->back_fn);
        }
        o->back_fn = jerry_undefined();
        o->bound   = 0;
    }
}

void sys_bindings_ctx_reset(int owner)
{
    sys_own_t *o = own_of(owner);

    if (o->bound && jerry_value_is_function(o->back_fn))
    {
        jerry_value_free(o->back_fn);
    }
    o->back_fn = jerry_undefined();
    o->bound   = 1;
}

void sys_bindings_deinit_app(int owner)
{
    sys_own_t *o = own_of(owner);

    if (o->bound && jerry_value_is_function(o->back_fn))
    {
        jerry_value_free(o->back_fn);
    }
    o->back_fn = jerry_undefined();
    o->bound   = 0;
}

int sys_bindings_handle_back(int owner)
{
    sys_own_t   *o = own_of(owner);
    jerry_value_t result;
    int            consumed = 0;

    if (!o->bound || !jerry_value_is_function(o->back_fn))
    {
        return 0;
    }
    o->back_asked = 0;          /* 这次返回重新计 */

    /* 处理器属于 @p owner：以该身份运行它，让它的 lv.* 调用到达自己的
     * 控件（后台应用回答的是自己那条记录的返回键，绝不是屏幕上那个）。 */
    js_engine_enter(owner);
    result = jerry_call(o->back_fn, jerry_undefined(), NULL, 0);
    js_engine_leave();
    if (jerry_value_is_exception(result))
    {
        jerry_value_t plain = jerry_exception_value(result, false);

        SYS_HAL->log("[sys] exception in sys.onBack(): ");
        {
            /* 最小报告器：只输出异常文本。 */
            jerry_value_t str = jerry_value_to_string(plain);
            char          buf[128];
            jerry_size_t  len = jerry_string_size(str, JERRY_ENCODING_UTF8);

            if (len >= sizeof(buf))
            {
                len = sizeof(buf) - 1;
            }
            if (len > 0)
            {
                jerry_string_to_buffer(str, JERRY_ENCODING_UTF8,
                                       (jerry_char_t *)buf, len);
            }
            buf[(size_t)len] = '\0';
            SYS_HAL->log("%s\r\n", buf);
            jerry_value_free(str);
        }
        jerry_value_free(plain);
    }
    else if (jerry_value_is_true(result))
    {
        consumed = 1;
    }

    jerry_value_free(result);
    return consumed;
}

/* 这次返回里，脚本有没有请框架弹询问框。框架在"脚本没消费、也没问"
 * 时走默认动作（结束应用）。 */
int sys_bindings_back_asked(int owner)
{
    return own_of(owner)->back_asked;
}

#else

#include "sys_bindings.h"

int  sys_bindings_init(void) { return -1; }
int  sys_bindings_add_number(const char *name, double (*fn)(void))
{
    (void)name; (void)fn;
    return -1;
}
void sys_bindings_deinit(void) { }
void sys_bindings_ctx_reset(int owner) { (void)owner; }
void sys_bindings_deinit_app(int owner) { (void)owner; }
int  sys_bindings_handle_back(int owner) { (void)owner; return 0; }
int  sys_bindings_back_asked(int owner)  { (void)owner; return 0; }

#endif /* CONFIG_LVGL && CONFIG_JS */
