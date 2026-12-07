/**
 * @file js_bindings_lvgl.c
 * JavaScript bindings for LVGL.
 *
 * Scripts get a small, task-safe surface:
 *
 *   lv.init()                    bring up LVGL + the display (idempotent)
 *   lv.update()                  one lv_timer_handler() pass, returns wait ms
 *   lv.label(text, x, y)         create a label -> handle
 *   lv.button(text, x, y)        create a button -> handle
 *   lv.panel(x, y, w, h, rgb[, radius])
 *                                bare coloured rectangle/circle -> handle
 *   lv.image(path, x, y[, w, h[, radius]])
 *                                bitmap from the device filesystem
 *   lv.gif(path, x, y[, w, h[, radius]])
 *                                animated GIF from the device filesystem
 *                                (CONFIG_GIF; absent when the build has no
 *                                decoder)
 *   lv.canvas(x, y, w, h)        RGB565 drawing surface -> handle (os.video
 *                                blits decoded frames into it)
 *   lv.scroll(x, y, w, h[, rgb[, radius]])
 *                                clipped container that scrolls with the
 *                                finger; widgets created after lv.parent(h)
 *                                go inside it
 *   lv.arc(x, y, size, width, rgb, rgb_bg)
 *                                progress ring, value 0..1000
 *   lv.parent(h)                 where the next widgets go (0 = screen)
 *   lv.screen()                  the active screen -> handle
 *   lv.set_text(h, text)         set a label/button caption
 *   lv.set_image(h, path)        swap the bitmap of an lv.image()
 *   lv.set_gif(h, path)          swap the animation of an lv.gif()
 *   lv.set_pos(h, x, y)
 *   lv.set_size(h, w, h)
 *   lv.set_width(h, w)           width only; a label wraps and grows in height
 *   lv.set_color(h, rgb)         background colour, 0xRRGGBB
 *   lv.set_text_color(h, rgb)    caption colour, 0xRRGGBB
 *   lv.set_gradient(h, rgb[, "ver"|"hor"])
 *                                two-tone background, first colour is the
 *                                one passed to lv.set_color()/lv.panel()
 *   lv.set_border(h, width, rgb) outline
 *   lv.set_radius(h, r)          rounded corners
 *   lv.set_opa(h, 0..255)        whole-widget opacity
 *   lv.set_scale(h, percent)     transform scale around the centre
 *   lv.set_hidden(h, on)         hide without deleting
 *   lv.set_value(h, v)           arc value 0..1000 (arcs are display-only
 *                                unless lv.set_clickable(h, true))
 *   lv.scroll_to(h, x, y)        jump a container's scroll position
 *   lv.scroll_by(h, dx, dy[, anim])
 *                                move a container's scroll position; clamped
 *                                to the content, animated (slow stop) unless
 *                                the 4th argument is false
 *   lv.scroll_step(h, detents[, stepPx[, reverse]])
 *                                encoder-style step scroll: one detent moves
 *                                stepPx pixels (default 64), reverse flips
 *                                the direction; clamped, slow stop
 *   lv.set_font(h, size)         digit font: 14, 20, 28 or 48 px, or a
 *                                font name the host registered
 *   lv.align(h, where[, dx, dy]) "center", "top_mid", "left_mid", ...
 *   lv.set_angle(h, deg[, px, py])
 *                                rotate clockwise around a pivot in the
 *                                widget's own box (default: its centre)
 *   lv.set_clickable(h, on)      make a panel respond to lv.on(h, "click")
 *   lv.on(h, "click", fn)        event callback ("click", "press",
 *                                "release", "move", "long", "change",
 *                                "gesture"); "move" fires while the finger
 *                                is down and moving
 *   lv.pointer_x()               where the finger is now (screen x),
 *   lv.pointer_y()               and y - for sliders and scrub bars
 *   lv.gesture()                 inside a "gesture" handler: "up", "down",
 *                                "left" or "right"
 *   lv.del(h)                    delete a widget
 *   lv.clear()                   delete everything created by the script
 *
 * Widgets are exposed to JavaScript as small integers (handles).  Event
 * callbacks are re-entered from inside lv.update(), i.e. from the same
 * wsnOS task that runs the script, so no task safety problem is introduced.
 *
 * Every binding that yields (lv.update, os.sleep) re-arms the script
 * watchdog, so a UI loop may run indefinitely; only a script that stops
 * yielding is aborted after JS_TIMEOUT_MS.
 */

#include "js_bindings_lvgl.h"

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "js_bindings.h"
#include "js_engine.h"
#include "js_hal.h"

#include "lvgl.h"
#include "lv_port.h"
#include "wsn_api.h"            /* wsn_mem_alloc / wsn_mem_free（内核堆） */
#include "wsn_services.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define LVJS_MAX_OBJS     384   /* live widget handles (all scripts together) */

#define LVJS_OWNERS  JS_ENGINE_OWNER_MAX

/* Handle = index + 1; 0 means "invalid".  One table for every script alive in
 * the engine: a handle stays a plain integer, and the owner byte makes sure an
 * application cannot reach a widget that is not its own (and that lv.clear()
 * or a stop only takes away its own). */
static lv_obj_t   *g_objs[LVJS_MAX_OBJS];
static uint8_t     g_objs_owner[LVJS_MAX_OBJS];

/* lv.canvas() widgets do not own their draw buffer (lv_canvas_set_draw_buf is
 * explicit about it), so the binding keeps the buffer next to the handle and
 * frees it when the widget goes away.  Indexed like g_objs. */
static lv_draw_buf_t *g_canvas_buf[LVJS_MAX_OBJS];

typedef struct
{
    jerry_value_t   fn;
    uint16_t        handle;
    lv_event_code_t code;
    uint8_t         owner;
    bool            used;
    bool            warned;     /* 已经提醒过"触摸回调必须返回 true/false" */
} lvjs_cb_t;

/* 按需增长的回调表：每个槽位单独分配，LVGL 拿它的地址当事件 user_data，
 * 所以槽位本身不能搬家（数组里放的是指针）。空槽由 lv.on 复用，所以容量
 * 只需要覆盖"同时存在的回调数"。 */
static lvjs_cb_t **g_cbs;
static int         g_cbs_cap;

/* 框架派发触摸时给的点。回调里 `lv.pointer_x()/y()` 优先用它 —— 框架可能
 * 送来的是"按下那一刻"的点（比如 PRESS），而 LVGL 的指针已经走到最新的
 * 样本上；两者必须一致，否则按下回调看到的坐标和 C 回调的参数对不上。 */
static int32_t g_touch_x;
static int32_t g_touch_y;
static int     g_touch_have;


/* 取一个空槽（没有就新增一个）。@return 槽位；内存不够时 NULL。 */
static lvjs_cb_t *cb_slot_alloc(void)
{
    lvjs_cb_t **grown;
    lvjs_cb_t  *node;
    int         i;

    for (i = 0; i < g_cbs_cap; i++)
    {
        if (!g_cbs[i]->used)
        {
            return g_cbs[i];
        }
    }

    /* 回调表走 wsnOS 的堆：绑定层跟硬件无关，不该碰 libc 的堆。
     * wsn_mem 没有 realloc，就"新分配 -> 拷 -> 释放旧的"。 */
    node = (lvjs_cb_t *)wsn_mem_alloc((WSN_U32)sizeof(*node));
    if (node == NULL)
    {
        return NULL;
    }
    memset(node, 0, sizeof(*node));

    grown = (lvjs_cb_t **)wsn_mem_alloc(
        (WSN_U32)(sizeof(*g_cbs) * (size_t)(g_cbs_cap + 8)));
    if (grown == NULL)
    {
        wsn_mem_free((WSN_U8 **)&node);
        return NULL;
    }
    if (g_cbs != NULL)
    {
        memcpy(grown, g_cbs, sizeof(*g_cbs) * (size_t)g_cbs_cap);
        wsn_mem_free((WSN_U8 **)&g_cbs);
    }
    g_cbs = grown;
    g_cbs[g_cbs_cap] = node;
    g_cbs_cap++;
    return node;
}

/* press / move / release are dispatched by the host, one control at a time,
 * from the inside out (see js_bindings_lvgl_touch below): the script's
 * boolean return says whether the next layer out also gets the touch.  So
 * those three are not registered as LVGL event callbacks at all — LVGL would
 * only ever deliver them to the pressed widget, never to its ancestors. */
static int is_touch_code(lv_event_code_t code)
{
    return code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING ||
           code == LV_EVENT_RELEASED;
}

static int        g_inited;   /* LVGL + display initialized */
static int        g_bound;    /* `lv` object registered on the realm */

/* The part of the script-visible surface that belongs to one script.  The
 * background service switches between these records by entering a script
 * context (js_engine_enter); the event trampoline does the same, so a callback
 * of a background application paints into that application's widgets even
 * when the foreground one is on screen.
 *
 * no_ui: non-zero while the application is in the background.  Mutators are
 * dropped then - the widgets and their state stay, only the pixels (and the
 * layout work behind them) are skipped; showing the app again resumes them. */
typedef struct
{
    lv_obj_t *parent;      /* where new widgets go; NULL = own screen */
    lv_obj_t *new_parent;  /* lv.parent(h) override */
    lv_obj_t *screen;      /* what lv.screen() answers; NULL = active screen */
    uint8_t   no_ui;
} lvjs_own_t;

static lvjs_own_t g_own[LVJS_OWNERS];

/*----------------------------------------------------------------------------
 * Small helpers
 *--------------------------------------------------------------------------*/
static const js_hal_t *hal(void)
{
    return js_hal_get();
}

/* Record of the script the bindings are acting for right now. */
static lvjs_own_t *own(void)
{
    int o = js_engine_owner();

    if (o < 0 || o >= LVJS_OWNERS)
    {
        o = JS_ENGINE_OWNER_SYSTEM;
    }
    return &g_own[o];
}

/* Non-zero while the application of this script is in the background: UI
 * writes are dropped instead of being drawn on a screen nobody sees. */
static int ui_off(void)
{
    return own()->no_ui != 0;
}

static lv_obj_t *own_screen(void)
{
    return (own()->screen != NULL) ? own()->screen : lv_screen_active();
}

static lv_obj_t *script_parent(void)
{
    return (own()->parent != NULL) ? own()->parent : own_screen();
}

/* Parent for widgets the script creates right now. */
static lv_obj_t *create_parent(void)
{
    return (own()->new_parent != NULL) ? own()->new_parent : script_parent();
}

/* Fonts a host registered for lv.set_font(h, "name"). */
#define LVJS_MAX_FONTS  8

static struct
{
    const char       *name;
    const lv_font_t  *font;
} g_fonts[LVJS_MAX_FONTS];

int js_bindings_lvgl_register_font(const char *name,
                                   const struct _lv_font_t *font)
{
    int i;
    int free_slot = -1;

    if (name == NULL || font == NULL)
    {
        return -1;
    }
    for (i = 0; i < LVJS_MAX_FONTS; i++)
    {
        if (g_fonts[i].name != NULL && strcmp(g_fonts[i].name, name) == 0)
        {
            g_fonts[i].font = font;
            return 0;
        }
        if (g_fonts[i].name == NULL && free_slot < 0)
        {
            free_slot = i;
        }
    }
    if (free_slot < 0)
    {
        return -1;
    }
    g_fonts[free_slot].name = name;
    g_fonts[free_slot].font = font;
    return 0;
}

void js_bindings_lvgl_set_parent(lv_obj_t *parent)
{
    own()->parent = parent;
}

/* Convert a JS value to a NUL-terminated UTF-8 string.  Short strings use the
 * caller's local buffer, longer ones come from the HAL allocator. */
typedef struct
{
    char  *p;
    char   local[128];
} lvjs_str_t;

static int str_from_value(jerry_value_t value, lvjs_str_t *out)
{
    jerry_value_t s = jerry_value_to_string(value);
    jerry_size_t   len;

    out->p = out->local;
    out->local[0] = '\0';

    if (jerry_value_is_exception(s))
    {
        jerry_value_free(s);
        return -1;
    }

    len = jerry_string_size(s, JERRY_ENCODING_UTF8);
    if ((size_t)len + 1 > sizeof(out->local))
    {
        out->p = (char *)hal()->mem_alloc((size_t)len + 1);
        if (out->p == NULL)
        {
            jerry_value_free(s);
            return -1;
        }
    }
    if (len > 0)
    {
        jerry_string_to_buffer(s, JERRY_ENCODING_UTF8,
                               (jerry_char_t *)out->p, len);
    }
    out->p[len] = '\0';
    jerry_value_free(s);
    return 0;
}

static void str_free(lvjs_str_t *s)
{
    if (s->p != s->local)
    {
        hal()->mem_free(s->p);
    }
}

static int arg_int(const jerry_value_t args_p[], jerry_length_t count,
                   jerry_length_t index, int fallback)
{
    if (index >= count || !jerry_value_is_number(args_p[index]))
    {
        return fallback;
    }
    return (int)jerry_value_as_number(args_p[index]);
}

static double arg_num(const jerry_value_t args_p[], jerry_length_t count,
                      jerry_length_t index, double fallback)
{
    if (index >= count || !jerry_value_is_number(args_p[index]))
    {
        return fallback;
    }
    return jerry_value_as_number(args_p[index]);
}

static lv_obj_t *obj_get(const jerry_value_t value)
{
    int h;

    if (!jerry_value_is_number(value))
    {
        return NULL;
    }
    h = (int)jerry_value_as_number(value);
    if (h < 1 || h > LVJS_MAX_OBJS)
    {
        return NULL;
    }
    /* A handle is only usable by the script that got it: two applications
     * share one table, not one namespace. */
    if ((int)g_objs_owner[h - 1] != js_engine_owner())
    {
        return NULL;
    }
    return g_objs[h - 1];
}

static jerry_value_t handle_value(lv_obj_t *obj)
{
    int i;

    for (i = 0; i < LVJS_MAX_OBJS; i++)
    {
        if (g_objs[i] == obj)
        {
            return jerry_number((double)(i + 1));
        }
    }
    for (i = 0; i < LVJS_MAX_OBJS; i++)
    {
        if (g_objs[i] == NULL)
        {
            g_objs[i]       = obj;
            g_objs_owner[i] = (uint8_t)js_engine_owner();
            return jerry_number((double)(i + 1));
        }
    }
    hal()->write("[js] lv: widget handle table full\r\n", 35);
    return jerry_number(0.0);   /* table full */
}

static void cb_drop_for_handle(int h)
{
    int i;

    for (i = 0; i < g_cbs_cap; i++)
    {
        lvjs_cb_t *c = g_cbs[i];

        if (c->used && c->handle == (uint16_t)h)
        {
            jerry_value_free(c->fn);
            c->used = false;
            c->fn = jerry_undefined();
        }
    }
}

static void canvas_release(int h)
{
    lv_draw_buf_t *buf = g_canvas_buf[h - 1];

    if (buf == NULL)
    {
        return;
    }

    /* forget_all(): the widget is still alive and the caller deletes it
     * afterwards.  Delete it here instead, while its draw buffer is still
     * valid: a canvas left pointing at a freed buffer makes the widget's
     * destructor drop a cache entry for garbage memory (and any redraw in
     * between would read it). */
    if (g_objs[h - 1] != NULL)
    {
        lv_obj_t *obj = g_objs[h - 1];

        g_objs[h - 1] = NULL;
        lv_obj_del(obj);
    }

    lv_draw_buf_destroy(buf);
    g_canvas_buf[h - 1] = NULL;
}

/* The caller deletes the widget first (lvjs_del), so clear the handle before
 * releasing the buffer - canvas_release() must not see a dead object. */
static void obj_forget(int h)
{
    cb_drop_for_handle(h);
    g_objs[h - 1] = NULL;
    canvas_release(h);
}

/* The text-bearing widget of a handle: a label itself, or the first child
 * label of a button. */
static lv_obj_t *text_target(lv_obj_t *obj)
{
    if (lv_obj_check_type(obj, &lv_label_class))
    {
        return obj;
    }
    if (lv_obj_get_child_count(obj) > 0)
    {
        lv_obj_t *child = lv_obj_get_child(obj, 0);

        if (lv_obj_check_type(child, &lv_label_class))
        {
            return child;
        }
    }
    return obj;
}

/*----------------------------------------------------------------------------
 * Event trampoline (runs inside lv_timer_handler, i.e. inside lv.update())
 *--------------------------------------------------------------------------*/
/* A handler never gets more VM time than this without yielding; the outer
 * script's own watchdog keeps running on the record below ours. */
#define LVJS_EVENT_TIMEOUT_MS  250u

/* How far the finger may slide and still count as a tap.  LVGL itself sends
 * CLICKED on release no matter how far the pointer moved, so without this a
 * swipe that starts on a button - the dial's app icons, above all - opens
 * that button's app. */
#define LVJS_CLICK_SLOP_PX     10

static void lvjs_event_cb(lv_event_t *e)
{
    lvjs_cb_t   *slot = (lvjs_cb_t *)lv_event_get_user_data(e);
    int          rc;

    if (slot == NULL || !slot->used || !jerry_value_is_function(slot->fn))
    {
        return;
    }
    /* The table entry may have been recycled for another widget since LVGL
     * was given the pointer; only the object it belongs to may use it. */
    if (slot->handle < 1 || slot->handle > LVJS_MAX_OBJS ||
        g_objs[slot->handle - 1] != lv_event_get_current_target(e))
    {
        return;
    }
    /* A drag is not a click: the finger moved a real distance between press
     * and release, so the widget it happened to end on never got pressed. */
    if (lv_event_get_code(e) == LV_EVENT_CLICKED &&
        lv_port_pointer_dragged(LVJS_CLICK_SLOP_PX))
    {
        return;
    }

    /* Run as the script that registered the callback: a background
     * application's animation or timer must not write into the widgets of
     * the application on screen.  js_engine_call_function() pushes the owner
     * (and a watchdog record) for the duration of the call. */
    rc = js_engine_call_function(slot->fn, LVJS_EVENT_TIMEOUT_MS, slot->owner);

    if (rc < 0)
    {
        static const char msg[] = "[js] error in lv event handler\r\n";

        hal()->write(msg, sizeof(msg) - 1);
    }
}

/* One control's touch callbacks, for the host's inside-out walk.  A widget
 * may have registered several handlers for the same event; all of them run,
 * and the first one that returns false takes the touch. */
int js_bindings_lvgl_touch(lv_obj_t *obj, int code, int32_t x, int32_t y)
{
    int      found = 0;     /* 至少有一个回调跑了 */
    int      passed = 0;    /* 其中有人明确返回 true（放行） */
    int      rc = JS_TOUCH_NONE;
    int      slot;
    int      saved = g_touch_have;

    if (obj == NULL)
    {
        return JS_TOUCH_NONE;
    }

    /* 这次派发的坐标：回调里 lv.pointer_x()/y() 读它，和 C 回调拿到的
     * (x, y) 参数是同一个点。 */
    g_touch_x    = x;
    g_touch_y    = y;
    g_touch_have = 1;

    for (slot = 0; slot < g_cbs_cap && rc == JS_TOUCH_NONE; slot++)
    {
        lvjs_cb_t   *s = g_cbs[slot];
        jerry_value_t args[2];
        int          verdict;

        if (!s->used || (int)s->code != code ||
            !jerry_value_is_function(s->fn))
        {
            continue;
        }
        if (s->handle < 1 || s->handle > LVJS_MAX_OBJS ||
            g_objs[s->handle - 1] != obj)
        {
            continue;
        }

        /* 回调签名：function (x, y) —— 方便脚本直接用坐标，不必再问
         * lv.pointer_x()（两者在这里是同一个值）。 */
        args[0] = jerry_number((double)x);
        args[1] = jerry_number((double)y);
        {
            int call_rc = js_engine_call_function_args(s->fn, args, 2,
                                                       LVJS_EVENT_TIMEOUT_MS,
                                                       s->owner);

            jerry_value_free(args[0]);
            jerry_value_free(args[1]);
            if (call_rc < 0)
            {
                continue;
            }
        }
        found = 1;

        /* 规范：注册了触摸回调就必须返回 true / false（见 sys_interface.h
         * 的 sys_ui_on_touch 与 docs/SYS_FRAMEWORK.md）。只有一个例外都没
         * 有：不返回的回调当"归我"（false）处理，并提醒一次 —— 放行等于
         * 让框架和应用同时处理这一下，那才是真正难查的错误。 */
        if (!js_engine_last_bool(&verdict))
        {
            if (!s->warned)
            {
                static const char msg[] =
                    "[js] lv.on(..., 'press'|'move'|'release'): the handler "
                    "must return true (pass outward) or false (consume)\r\n";

                hal()->write(msg, sizeof(msg) - 1);
                s->warned = true;
            }
            rc = JS_TOUCH_CONSUMED;     /* 没按规范返回 → 当 false */
            break;
        }
        if (!verdict)                   /* 脚本写了 false：归它      */
        {
            rc = JS_TOUCH_CONSUMED;
            break;
        }
        passed = 1;                     /* 脚本写了 true：记下放行   */
    }

    g_touch_have = saved;
    if (rc == JS_TOUCH_NONE)
    {
        rc = found ? (passed ? JS_TOUCH_PASS : JS_TOUCH_NONE) : JS_TOUCH_NONE;
    }
    return rc;
}

static lv_event_code_t event_from_string(const char *name)
{
    if (strcmp(name, "click") == 0)   { return LV_EVENT_CLICKED; }
    if (strcmp(name, "press") == 0)   { return LV_EVENT_PRESSED; }
    if (strcmp(name, "release") == 0) { return LV_EVENT_RELEASED; }
    if (strcmp(name, "long") == 0)    { return LV_EVENT_LONG_PRESSED; }
    if (strcmp(name, "change") == 0)  { return LV_EVENT_VALUE_CHANGED; }
    if (strcmp(name, "gesture") == 0) { return LV_EVENT_GESTURE; }
    if (strcmp(name, "move") == 0)    { return LV_EVENT_PRESSING; }
    return LV_EVENT_ALL;
}

/*----------------------------------------------------------------------------
 * Bindings
 *--------------------------------------------------------------------------*/
static jerry_value_t lvjs_init(const jerry_call_info_t *call_info_p,
                               const jerry_value_t args_p[],
                               const jerry_length_t args_count)
{
    (void)call_info_p;
    (void)args_p;
    (void)args_count;

    if (js_bindings_lvgl_setup() != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.init(): display initialization failed");
    }
    return jerry_boolean(true);
}

static jerry_value_t lvjs_update(const jerry_call_info_t *call_info_p,
                                 const jerry_value_t args_p[],
                                 const jerry_length_t args_count)
{
    uint32_t wait_ms;

    (void)call_info_p;
    (void)args_p;
    (void)args_count;

    if (!g_inited)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.update(): call lv.init() first");
    }

    wait_ms = lv_timer_handler();

    /* The backend flags the window as closed on WM_DESTROY. LVGL is
     * unusable afterwards, so end the process the same way `lvgl` does. */
    if (lv_port_display_closed())
    {
        static const char msg[] = "\r\n[js] LVGL window closed, exiting\r\n";

        hal()->write(msg, sizeof(msg) - 1);
        wsn_console_flush();
        wsn_system_exit(0);
    }

    js_engine_kick();   /* this counts as yielding: UI loops may run forever */
    return jerry_number((double)wait_ms);
}

static jerry_value_t lvjs_label(const jerry_call_info_t *call_info_p,
                                const jerry_value_t args_p[],
                                const jerry_length_t args_count)
{
    lv_obj_t *label;

    (void)call_info_p;

    if (!g_inited)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.label(): call lv.init() first");
    }

    label = lv_label_create(create_parent());

    if (args_count >= 1)
    {
        lvjs_str_t s;

        if (str_from_value(args_p[0], &s) == 0)
        {
            lv_label_set_text(label, s.p);
            str_free(&s);
        }
    }
    if (args_count >= 3)
    {
        lv_obj_set_pos(label, arg_int(args_p, args_count, 1, 0),
                              arg_int(args_p, args_count, 2, 0));
    }
    return handle_value(label);
}

static jerry_value_t lvjs_button(const jerry_call_info_t *call_info_p,
                                 const jerry_value_t args_p[],
                                 const jerry_length_t args_count)
{
    lv_obj_t *btn;
    lv_obj_t *label;

    (void)call_info_p;

    if (!g_inited)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.button(): call lv.init() first");
    }

    btn   = lv_button_create(create_parent());
    label = lv_label_create(btn);
    lv_obj_center(label);

    if (args_count >= 1)
    {
        lvjs_str_t s;

        if (str_from_value(args_p[0], &s) == 0)
        {
            lv_label_set_text(label, s.p);
            str_free(&s);
        }
    }
    if (args_count >= 3)
    {
        lv_obj_set_pos(btn, arg_int(args_p, args_count, 1, 0),
                            arg_int(args_p, args_count, 2, 0));
    }
    return handle_value(btn);
}

/* lv.panel(x, y, w, h, rgb[, radius]) -> handle
 *
 * A bare object with no theme decorations: no border, no padding, not
 * scrollable and not clickable.  Watch-face artwork is built from these
 * (discs, bars, hands), because a face has to draw its own layout and
 * cannot rely on the widget theme. */
static jerry_value_t lvjs_panel(const jerry_call_info_t *call_info_p,
                                const jerry_value_t args_p[],
                                const jerry_length_t args_count)
{
    lv_obj_t *obj;
    int       rgb;

    (void)call_info_p;

    if (!g_inited)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.panel(): call lv.init() first");
    }
    if (args_count < 4)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.panel(): x, y, w, h expected");
    }

    obj = lv_obj_create(create_parent());
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, arg_int(args_p, args_count, 0, 0),
                        arg_int(args_p, args_count, 1, 0));
    lv_obj_set_size(obj, arg_int(args_p, args_count, 2, 0),
                         arg_int(args_p, args_count, 3, 0));
    lv_obj_set_style_radius(obj, arg_int(args_p, args_count, 5, 0), 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_clickable(obj, false);

    rgb = arg_int(args_p, args_count, 4, -1);
    if (rgb >= 0)
    {
        lv_obj_set_style_bg_color(obj, lv_color_hex((uint32_t)rgb), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    }
    else
    {
        lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    }
    return handle_value(obj);
}

/* lv.canvas(x, y, w, h) - an RGB565 surface a script can hand to os.video:
 * the video device blits decoded frames straight into the canvas buffer, so a
 * mini-program plays a clip without copying the picture itself.  The buffer is
 * allocated here (lv_draw_buf_create) and freed when the widget is deleted. */
static jerry_value_t lvjs_canvas(const jerry_call_info_t *call_info_p,
                                 const jerry_value_t args_p[],
                                 const jerry_length_t args_count)
{
    lv_obj_t      *obj;
    lv_draw_buf_t *buf;
    int            w, hgt;
    jerry_value_t  handle;

    (void)call_info_p;

    if (!g_inited)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.canvas(): call lv.init() first");
    }
    if (args_count < 4)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.canvas(): x, y, w, h expected");
    }

    w   = arg_int(args_p, args_count, 2, 0);
    hgt = arg_int(args_p, args_count, 3, 0);
    if (w < 1 || hgt < 1 || w > 1024 || hgt > 1024)
    {
        return jerry_throw_sz(JERRY_ERROR_RANGE,
                              "lv.canvas(): 1..1024 pixels per side");
    }

    buf = lv_draw_buf_create((uint32_t)w, (uint32_t)hgt,
                             LV_COLOR_FORMAT_RGB565, 0);
    if (buf == NULL)
    {
        return jerry_throw_sz(JERRY_ERROR_RANGE, "lv.canvas(): out of memory");
    }

    obj = lv_canvas_create(create_parent());
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, arg_int(args_p, args_count, 0, 0),
                        arg_int(args_p, args_count, 1, 0));
    lv_obj_set_size(obj, w, hgt);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_clickable(obj, false);
    lv_canvas_set_draw_buf(obj, buf);
    lv_draw_buf_clear(buf, NULL);          /* black, not uninitialised */

    handle = handle_value(obj);
    if ((int)jerry_value_as_number(handle) == 0)
    {
        lv_obj_del(obj);
        lv_draw_buf_destroy(buf);
        return jerry_throw_sz(JERRY_ERROR_RANGE, "lv.canvas(): too many widgets");
    }
    g_canvas_buf[(int)jerry_value_as_number(handle) - 1] = buf;
    return handle;
}

void *js_bindings_lvgl_canvas_data(int handle, int *w, int *h, int *stride)
{
    lv_draw_buf_t *buf;

    if (handle < 1 || handle > LVJS_MAX_OBJS)
    {
        return NULL;
    }
    buf = g_canvas_buf[handle - 1];
    if (buf == NULL)
    {
        return NULL;
    }
    if (w != NULL)
    {
        *w = (int)buf->header.w;
    }
    if (h != NULL)
    {
        *h = (int)buf->header.h;
    }
    if (stride != NULL)
    {
        *stride = (int)buf->header.stride;
    }
    return buf->data;
}

void js_bindings_lvgl_canvas_refresh(int handle)
{
    if (handle >= 1 && handle <= LVJS_MAX_OBJS && g_objs[handle - 1] != NULL &&
        g_canvas_buf[handle - 1] != NULL)
    {
        lv_obj_invalidate(g_objs[handle - 1]);
    }
}

/* lv.set_font(h, size) - the size picker is limited to the digit fonts the
 * port enables in lv_conf.h; Chinese text keeps the inherited CJK font.
 * A host can also register named fonts (js_bindings_lvgl_register_font) and
 * a script selects them with a string: lv.set_font(h, "cjk22"). */
static const lv_font_t *lvjs_font_for_size(int size)
{
    switch (size)
    {
        case 14: return &lv_font_montserrat_14;
        case 20: return &lv_font_montserrat_20;
        case 28: return &lv_font_montserrat_28;
        case 48: return &lv_font_montserrat_48;
        default: return NULL;
    }
}

static const lv_font_t *lvjs_font_by_name(const char *name)
{
    int i;

    for (i = 0; i < LVJS_MAX_FONTS; i++)
    {
        if (g_fonts[i].name != NULL && strcmp(g_fonts[i].name, name) == 0)
        {
            return g_fonts[i].font;
        }
    }
    return NULL;
}

static jerry_value_t lvjs_set_font(const jerry_call_info_t *call_info_p,
                                   const jerry_value_t args_p[],
                                   const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t        *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    const lv_font_t *font = NULL;

    (void)call_info_p;

    if (args_count >= 2)
    {
        if (jerry_value_is_number(args_p[1]))
        {
            font = lvjs_font_for_size((int)jerry_value_as_number(args_p[1]));
        }
        else if (jerry_value_is_string(args_p[1]))
        {
            lvjs_str_t s;

            if (str_from_value(args_p[1], &s) == 0)
            {
                font = lvjs_font_by_name(s.p);
                str_free(&s);
            }
        }
    }

    if (obj == NULL || font == NULL)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_font(): widget, 14|20|28|48 or a "
                              "registered font name expected");
    }
    lv_obj_set_style_text_font(text_target(obj), font, 0);
    return jerry_undefined();
}

static int align_from_name(const char *name, lv_align_t *out)
{
    struct
    {
        const char *name;
        lv_align_t  align;
    } static const table[] = {
        { "center",       LV_ALIGN_CENTER       },
        { "top_left",     LV_ALIGN_TOP_LEFT     },
        { "top_mid",      LV_ALIGN_TOP_MID      },
        { "top_right",    LV_ALIGN_TOP_RIGHT    },
        { "bottom_left",  LV_ALIGN_BOTTOM_LEFT  },
        { "bottom_mid",   LV_ALIGN_BOTTOM_MID   },
        { "bottom_right", LV_ALIGN_BOTTOM_RIGHT },
        { "left_mid",     LV_ALIGN_LEFT_MID     },
        { "right_mid",    LV_ALIGN_RIGHT_MID    },
    };
    size_t i;

    for (i = 0; i < sizeof(table) / sizeof(table[0]); i++)
    {
        if (strcmp(name, table[i].name) == 0)
        {
            *out = table[i].align;
            return 0;
        }
    }
    return -1;
}

/* lv.align(h, "top_mid"[, dx, dy]) */
static jerry_value_t lvjs_align(const jerry_call_info_t *call_info_p,
                                const jerry_value_t args_p[],
                                const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t  *obj = (args_count >= 2) ? obj_get(args_p[0]) : NULL;
    lvjs_str_t s;
    lv_align_t align;

    (void)call_info_p;

    if (obj == NULL || args_count < 2)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.align(): widget, place expected");
    }
    if (str_from_value(args_p[1], &s) != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.align(): bad place name");
    }
    if (align_from_name(s.p, &align) != 0)
    {
        str_free(&s);
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.align(): unknown place name");
    }
    str_free(&s);

    lv_obj_align(obj, align, arg_int(args_p, args_count, 2, 0),
                            arg_int(args_p, args_count, 3, 0));
    return jerry_undefined();
}

/* lv.set_angle(h, deg[, pivot_x, pivot_y])
 *
 * Rotate a widget clockwise, in whole degrees (0 = upright).  The pivot is
 * a point in the widget's own coordinates and defaults to its centre; pass
 * (w / 2, h) to swing a panel around its lower end - that is how the faces
 * draw clock hands.  The rotation is a real LVGL transform, so it costs a
 * transformed layer whenever the angle changes; update it once a second,
 * not once a frame. */
static jerry_value_t lvjs_set_angle(const jerry_call_info_t *call_info_p,
                                    const jerry_value_t args_p[],
                                    const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    double    deg;

    (void)call_info_p;

    if (obj == NULL || args_count < 2)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_angle(): widget, degrees expected");
    }

    /* Fractional degrees are allowed: a sweeping second hand needs 0.1°
     * resolution, otherwise it would still step six times a second. */
    deg = arg_num(args_p, args_count, 1, 0.0);
    deg -= (double)(int)(deg / 360.0) * 360.0;
    if (deg < 0.0)
    {
        deg += 360.0;
    }

    if (args_count >= 4)
    {
        lv_obj_set_style_transform_pivot_x(obj,
                                           arg_int(args_p, args_count, 2, 0), 0);
        lv_obj_set_style_transform_pivot_y(obj,
                                           arg_int(args_p, args_count, 3, 0), 0);
    }
    else
    {
        lv_obj_set_style_transform_pivot_x(obj, lv_obj_get_width(obj) / 2, 0);
        lv_obj_set_style_transform_pivot_y(obj, lv_obj_get_height(obj) / 2, 0);
    }
    /* LVGL takes tenths of a degree: 3600 is a full turn. */
    lv_obj_set_style_transform_rotation(obj,
                                        (int32_t)(deg * 10.0 + 0.5), 0);
    return jerry_undefined();
}

/* lv.set_clickable(h, on) - lv.panel() makes artwork that never eats a
 * touch; a face turns its quick-app icons back on so that
 * lv.on(h, "click", ...) fires. */
static jerry_value_t lvjs_set_clickable(const jerry_call_info_t *call_info_p,
                                        const jerry_value_t args_p[],
                                        const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;

    (void)call_info_p;

    if (obj == NULL || args_count < 2)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_clickable(): widget, on expected");
    }
    lv_obj_set_clickable(obj, jerry_value_to_boolean(args_p[1]));
    return jerry_undefined();
}

static jerry_value_t lvjs_set_text(const jerry_call_info_t *call_info_p,
                                   const jerry_value_t args_p[],
                                   const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t   *obj;
    lvjs_str_t  s;

    (void)call_info_p;

    obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    if (obj == NULL || args_count < 2)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.set_text(): invalid widget or text");
    }
    if (str_from_value(args_p[1], &s) != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.set_text(): text too large");
    }
    {
        /* lv_label_set_text() reallocates the text buffer even when the text
         * is identical, and a long-running script (a watch face updates the
         * clock every second) would churn the shared wsnOS heap until the
         * display cannot get a contiguous draw buffer. */
        lv_obj_t   *tgt = text_target(obj);
        const char *cur = lv_label_get_text(tgt);

        if (cur != NULL && strcmp(cur, s.p) == 0)
        {
            str_free(&s);
            return jerry_undefined();
        }
        lv_label_set_text(tgt, s.p);
    }
    str_free(&s);
    return jerry_undefined();
}

static jerry_value_t lvjs_set_pos(const jerry_call_info_t *call_info_p,
                                  const jerry_value_t args_p[],
                                  const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;

    (void)call_info_p;

    if (obj == NULL || args_count < 3)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_pos(): widget, x, y expected");
    }
    lv_obj_set_pos(obj, arg_int(args_p, args_count, 1, 0),
                        arg_int(args_p, args_count, 2, 0));
    return jerry_undefined();
}

static jerry_value_t lvjs_set_size(const jerry_call_info_t *call_info_p,
                                   const jerry_value_t args_p[],
                                   const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;

    (void)call_info_p;

    if (obj == NULL || args_count < 3)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_size(): widget, width, height expected");
    }
    lv_obj_set_size(obj, arg_int(args_p, args_count, 1, 0),
                         arg_int(args_p, args_count, 2, 0));
    return jerry_undefined();
}

static jerry_value_t lvjs_set_color(const jerry_call_info_t *call_info_p,
                                    const jerry_value_t args_p[],
                                    const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    int       rgb = arg_int(args_p, args_count, 1, -1);

    (void)call_info_p;

    if (obj == NULL || rgb < 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_color(): widget, 0xRRGGBB expected");
    }
    lv_obj_set_style_bg_color(obj, lv_color_hex((uint32_t)rgb), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    return jerry_undefined();
}

static jerry_value_t lvjs_set_text_color(const jerry_call_info_t *call_info_p,
                                         const jerry_value_t args_p[],
                                         const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    int       rgb = arg_int(args_p, args_count, 1, -1);

    (void)call_info_p;

    if (obj == NULL || rgb < 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_text_color(): widget, 0xRRGGBB expected");
    }
    lv_obj_set_style_text_color(text_target(obj), lv_color_hex((uint32_t)rgb), 0);
    return jerry_undefined();
}

/*----------------------------------------------------------------------------
 * Images, containers, effects
 *--------------------------------------------------------------------------*/

/* Scripts name images the way they name files anywhere else in the system
 * ("watch/apps/music/img/cover.png"); LVGL needs its drive prefix. */
#define LVJS_DRIVE  'A'

static int image_path(const char *in, char *out, size_t out_len)
{
    size_t len = strlen(in);

    if (len >= 2 && in[1] == ':')
    {
        if (len + 1 > out_len)
        {
            return -1;
        }
        memcpy(out, in, len + 1);
        return 0;
    }
    if (len + 3 > out_len)
    {
        return -1;
    }
    out[0] = LVJS_DRIVE;
    out[1] = ':';
    memcpy(out + 2, in, len + 1);
    return 0;
}

/* lv.image(path, x, y[, w, h[, radius]]) -> handle
 *
 * The file is read and decoded by LVGL's image decoder through lv_port_fs
 * (drive 'A'), so the picture lives on the same mounted volume as the app
 * itself.  Giving a width and height stretches the bitmap to that box; a
 * radius rounds its corners, which is how the covers are turned into discs
 * without a second mask object. */
static jerry_value_t lvjs_image(const jerry_call_info_t *call_info_p,
                                const jerry_value_t args_p[],
                                const jerry_length_t args_count)
{
    lv_obj_t   *obj;
    lvjs_str_t  s;
    char        path[LV_FS_MAX_PATH_LENGTH];

    (void)call_info_p;

    if (!g_inited)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.image(): call lv.init() first");
    }
    if (args_count < 1 || str_from_value(args_p[0], &s) != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.image(): path expected");
    }
    if (image_path(s.p, path, sizeof(path)) != 0)
    {
        str_free(&s);
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.image(): path too long");
    }
    str_free(&s);

    obj = lv_image_create(create_parent());
    lv_image_set_src(obj, path);

    if (args_count >= 3)
    {
        lv_obj_set_pos(obj, arg_int(args_p, args_count, 1, 0),
                            arg_int(args_p, args_count, 2, 0));
    }
    if (args_count >= 5)
    {
        lv_obj_set_size(obj, arg_int(args_p, args_count, 3, 0),
                             arg_int(args_p, args_count, 4, 0));
        lv_image_set_inner_align(obj, LV_IMAGE_ALIGN_STRETCH);
    }
    if (args_count >= 6)
    {
        lv_obj_set_style_radius(obj, arg_int(args_p, args_count, 5, 0), 0);
    }
    return handle_value(obj);
}

/* lv.gif(path, x, y[, w, h[, radius]]) -> handle
 *
 * 从设备文件系统播放 GIF 动画，参数和 lv.image() 完全一样（w/h 拉伸、
 * radius 圆角）。帧率由 GIF 自带的每帧延时可驱动，脚本不用自己 tick。
 *
 * CONFIG_GIF = 0 时这个函数根本不注册 —— 脚本调用会得到
 * "lv.gif is not a function"，和没装的功能表现一致（不会有半死不活的
 * 空控件）。 */
#if (CONFIG_GIF > 0)
static jerry_value_t lvjs_gif(const jerry_call_info_t *call_info_p,
                              const jerry_value_t args_p[],
                              const jerry_length_t args_count)
{
    lv_obj_t   *obj;
    lvjs_str_t  s;
    char        path[LV_FS_MAX_PATH_LENGTH];

    (void)call_info_p;

    if (!g_inited)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.gif(): call lv.init() first");
    }
    if (args_count < 1 || str_from_value(args_p[0], &s) != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.gif(): path expected");
    }
    if (image_path(s.p, path, sizeof(path)) != 0)
    {
        str_free(&s);
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.gif(): path too long");
    }
    str_free(&s);

    obj = lv_gif_create(create_parent());
    lv_gif_set_src(obj, path);

    if (args_count >= 3)
    {
        lv_obj_set_pos(obj, arg_int(args_p, args_count, 1, 0),
                            arg_int(args_p, args_count, 2, 0));
    }
    if (args_count >= 5)
    {
        lv_obj_set_size(obj, arg_int(args_p, args_count, 3, 0),
                             arg_int(args_p, args_count, 4, 0));
        lv_image_set_inner_align(obj, LV_IMAGE_ALIGN_STRETCH);
    }
    if (args_count >= 6)
    {
        lv_obj_set_style_radius(obj, arg_int(args_p, args_count, 5, 0), 0);
    }
    return handle_value(obj);
}
#endif /* CONFIG_GIF */

/* lv.set_image(h, path) - swap the bitmap, e.g. the next track's cover. */
static jerry_value_t lvjs_set_image(const jerry_call_info_t *call_info_p,
                                    const jerry_value_t args_p[],
                                    const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t   *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    lvjs_str_t  s;
    char        path[LV_FS_MAX_PATH_LENGTH];

    (void)call_info_p;

    if (obj == NULL || args_count < 2 || str_from_value(args_p[1], &s) != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_image(): widget, path expected");
    }
    if (image_path(s.p, path, sizeof(path)) != 0)
    {
        str_free(&s);
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.set_image(): path too long");
    }
    str_free(&s);

    lv_image_set_src(obj, path);
    return jerry_undefined();
}

/* lv.set_gif(h, path) - 换掉 lv.gif() 的动画（同一块位置播另一个）。
 *
 * 不能用 lv.set_image() 顶替：那个只换位图源，gif 控件的解码器 / 帧定时
 * 器还在按旧动画走。 */
#if (CONFIG_GIF > 0)
static jerry_value_t lvjs_set_gif(const jerry_call_info_t *call_info_p,
                                  const jerry_value_t args_p[],
                                  const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t   *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    lvjs_str_t  s;
    char        path[LV_FS_MAX_PATH_LENGTH];

    (void)call_info_p;

    if (obj == NULL || args_count < 2 || str_from_value(args_p[1], &s) != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_gif(): widget, path expected");
    }
    if (image_path(s.p, path, sizeof(path)) != 0)
    {
        str_free(&s);
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.set_gif(): path too long");
    }
    str_free(&s);

    lv_gif_set_src(obj, path);
    return jerry_undefined();
}
#endif /* CONFIG_GIF */

/* lv.scroll(x, y, w, h[, rgb[, radius]]) -> handle
 *
 * A clipped, vertically scrolling container.  Unlike lv.panel() it keeps
 * LV_OBJ_FLAG_SCROLLABLE, so LVGL itself drags the content under the finger
 * and flings it afterwards - a script only has to fill it. */
static jerry_value_t lvjs_scroll(const jerry_call_info_t *call_info_p,
                                 const jerry_value_t args_p[],
                                 const jerry_length_t args_count)
{
    lv_obj_t *obj;
    int       rgb;

    (void)call_info_p;

    if (!g_inited)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.scroll(): call lv.init() first");
    }
    if (args_count < 4)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.scroll(): x, y, w, h expected");
    }

    obj = lv_obj_create(create_parent());
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, arg_int(args_p, args_count, 0, 0),
                        arg_int(args_p, args_count, 1, 0));
    lv_obj_set_size(obj, arg_int(args_p, args_count, 2, 0),
                         arg_int(args_p, args_count, 3, 0));
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, arg_int(args_p, args_count, 5, 0), 0);
    lv_obj_set_style_clip_corner(obj, true, 0);
    lv_obj_set_scroll_dir(obj, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(obj, true);

    rgb = arg_int(args_p, args_count, 4, -1);
    if (rgb >= 0)
    {
        lv_obj_set_style_bg_color(obj, lv_color_hex((uint32_t)rgb), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    }
    else
    {
        lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    }
    return handle_value(obj);
}

/* lv.arc(x, y, size, width, rgb, rgb_bg) -> handle
 *
 * A full-circle progress ring starting at 12 o'clock; the value is set with
 * lv.set_value(h, 0..1000).  Width 0 draws only the track, which makes a
 * plain ring that never fills.  Drawing a real arc instead of stacking dots
 * keeps the redraw area small, which is what makes a smoothly moving
 * progress ring affordable on this panel. */
static jerry_value_t lvjs_arc(const jerry_call_info_t *call_info_p,
                              const jerry_value_t args_p[],
                              const jerry_length_t args_count)
{
    lv_obj_t *obj;
    int       width = arg_int(args_p, args_count, 3, 6);
    int       rgb   = arg_int(args_p, args_count, 4, 0x4da3ff);
    int       bg    = arg_int(args_p, args_count, 5, 0x223049);

    (void)call_info_p;

    if (!g_inited)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.arc(): call lv.init() first");
    }
    if (args_count < 3)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.arc(): x, y, size expected");
    }

    obj = lv_arc_create(create_parent());
    /* LVGL 的 arc 默认可点、还自己处理拖动（改自己的值）。脚本里的弧几乎
     * 都是纯显示：进度环这种画在封面外面的控件不该抢走封面的触摸，也不该
     * 让一次翻页滑动变成改弧值。要交互请显式 lv.set_clickable(h, true)。 */
    lv_obj_set_clickable(obj, false);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, arg_int(args_p, args_count, 0, 0),
                        arg_int(args_p, args_count, 1, 0));
    lv_obj_set_size(obj, arg_int(args_p, args_count, 2, 0),
                         arg_int(args_p, args_count, 2, 0));
    lv_obj_remove_style(obj, NULL, LV_PART_KNOB);

    lv_arc_set_bg_angles(obj, 0, 360);
    lv_arc_set_rotation(obj, 270);          /* 0° is 12 o'clock */
    lv_arc_set_range(obj, 0, 1000);
    lv_arc_set_value(obj, 0);

    lv_obj_set_style_arc_width(obj, width, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_color(obj, lv_color_hex((uint32_t)bg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, LV_PART_MAIN);

    lv_obj_set_style_arc_width(obj, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(obj, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(obj, lv_color_hex((uint32_t)rgb),
                               LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, LV_PART_INDICATOR);
    return handle_value(obj);
}

/* lv.parent(h) - subsequent widgets become children of h (0 = the screen). */
static jerry_value_t lvjs_parent(const jerry_call_info_t *call_info_p,
                                 const jerry_value_t args_p[],
                                 const jerry_length_t args_count)
{
    (void)call_info_p;

    own()->new_parent = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    return jerry_undefined();
}

/* lv.screen() - handle of the active screen.
 *
 * Gestures are the one event that does not land where the finger is: LVGL
 * gives every object created inside a parent LV_OBJ_FLAG_GESTURE_BUBBLE, so
 * a swipe is re-sent up the parent chain until it reaches an object that
 * does not bubble - normally the screen.  A "gesture" handler therefore
 * belongs on lv.screen(), not on the pressed widget or its page.
 * (Swipes that start inside a scrolling container never get here: they are
 * consumed as scrolling.) */
static jerry_value_t lvjs_screen(const jerry_call_info_t *call_info_p,
                                 const jerry_value_t args_p[],
                                 const jerry_length_t args_count)
{
    (void)call_info_p;
    (void)args_p;
    (void)args_count;

    if (!g_inited)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.screen(): call lv.init() first");
    }
    return handle_value(own_screen());
}

static jerry_value_t lvjs_set_opa(const jerry_call_info_t *call_info_p,
                                  const jerry_value_t args_p[],
                                  const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    int       opa = arg_int(args_p, args_count, 1, -1);

    (void)call_info_p;

    if (obj == NULL || opa < 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_opa(): widget, 0..255 expected");
    }
    lv_obj_set_style_opa(obj, (lv_opa_t)LV_MIN(opa, 255), 0);
    return jerry_undefined();
}

static jerry_value_t lvjs_set_radius(const jerry_call_info_t *call_info_p,
                                     const jerry_value_t args_p[],
                                     const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;

    (void)call_info_p;

    if (obj == NULL || args_count < 2)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_radius(): widget, radius expected");
    }
    lv_obj_set_style_radius(obj, arg_int(args_p, args_count, 1, 0), 0);
    return jerry_undefined();
}

/* lv.set_gradient(h, rgb[, "ver"|"hor"]) - second colour of a two-tone
 * background.  The first colour is whatever lv.set_color()/lv.panel() set. */
static jerry_value_t lvjs_set_gradient(const jerry_call_info_t *call_info_p,
                                       const jerry_value_t args_p[],
                                       const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t   *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    int         rgb = arg_int(args_p, args_count, 1, -1);
    lv_grad_dir_t dir = LV_GRAD_DIR_VER;

    (void)call_info_p;

    if (obj == NULL || rgb < 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_gradient(): widget, 0xRRGGBB expected");
    }
    if (args_count >= 3)
    {
        lvjs_str_t s;

        if (str_from_value(args_p[2], &s) == 0)
        {
            if (strcmp(s.p, "hor") == 0)
            {
                dir = LV_GRAD_DIR_HOR;
            }
            str_free(&s);
        }
    }
    lv_obj_set_style_bg_grad_color(obj, lv_color_hex((uint32_t)rgb), 0);
    lv_obj_set_style_bg_grad_dir(obj, dir, 0);
    return jerry_undefined();
}

static jerry_value_t lvjs_set_border(const jerry_call_info_t *call_info_p,
                                     const jerry_value_t args_p[],
                                     const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    int       width = arg_int(args_p, args_count, 1, -1);
    int       rgb   = arg_int(args_p, args_count, 2, -1);

    (void)call_info_p;

    if (obj == NULL || width < 0 || rgb < 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_border(): widget, width, 0xRRGGBB expected");
    }
    lv_obj_set_style_border_width(obj, width, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex((uint32_t)rgb), 0);
    lv_obj_set_style_border_opa(obj, LV_OPA_COVER, 0);
    return jerry_undefined();
}

/* lv.set_scale(h, percent) - 100 is the natural size. */
static jerry_value_t lvjs_set_scale(const jerry_call_info_t *call_info_p,
                                    const jerry_value_t args_p[],
                                    const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    int       pct = arg_int(args_p, args_count, 1, 100);

    (void)call_info_p;

    if (obj == NULL)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.set_scale(): invalid widget");
    }
    if (pct < 0)
    {
        pct = 0;
    }
    lv_obj_set_style_transform_pivot_x(obj, lv_obj_get_width(obj) / 2, 0);
    lv_obj_set_style_transform_pivot_y(obj, lv_obj_get_height(obj) / 2, 0);
    /* LVGL scales in 1/256ths. */
    lv_obj_set_style_transform_scale(obj, (int32_t)(pct * 256 / 100), 0);
    return jerry_undefined();
}

static jerry_value_t lvjs_set_hidden(const jerry_call_info_t *call_info_p,
                                     const jerry_value_t args_p[],
                                     const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;

    (void)call_info_p;

    if (obj == NULL || args_count < 2)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_hidden(): widget, on expected");
    }
    lv_obj_set_hidden(obj, jerry_value_to_boolean(args_p[1]));
    return jerry_undefined();
}

/* lv.set_value(h, v) - arc/bar/slider value.  The watch UI builds progress
 * from these widgets; panels and labels have no value and are ignored. */
static jerry_value_t lvjs_set_value(const jerry_call_info_t *call_info_p,
                                    const jerry_value_t args_p[],
                                    const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    int       value = arg_int(args_p, args_count, 1, 0);

    (void)call_info_p;

    if (obj == NULL)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.set_value(): invalid widget");
    }
    if (lv_obj_check_type(obj, &lv_arc_class))
    {
        lv_arc_set_value(obj, value);
    }
    else if (lv_obj_check_type(obj, &lv_bar_class))
    {
        lv_bar_set_value(obj, value, LV_ANIM_OFF);
    }
    else if (lv_obj_check_type(obj, &lv_slider_class))
    {
        lv_slider_set_value(obj, value, LV_ANIM_OFF);
    }
    return jerry_undefined();
}

/* lv.set_width(h, w) —— 只改宽度，高度仍按内容。给会换行的段落标签用：
 * 宽度定下来以后 LVGL 自动折行并把高度撑开（不必自己数字数）。 */
static jerry_value_t lvjs_set_width(const jerry_call_info_t *call_info_p,
                                    const jerry_value_t args_p[],
                                    const jerry_length_t args_count)
{
    lv_obj_t *obj;

    (void)call_info_p;

    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    if (obj == NULL || args_count < 2)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.set_width(): widget, width expected");
    }
    lv_obj_set_width(obj, arg_int(args_p, args_count, 1, 0));
    return jerry_undefined();
}

static jerry_value_t lvjs_scroll_to(const jerry_call_info_t *call_info_p,
                                    const jerry_value_t args_p[],
                                    const jerry_length_t args_count)
{
    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;

    (void)call_info_p;

    if (obj == NULL)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.scroll_to(): invalid widget");
    }
    lv_obj_scroll_to(obj, arg_int(args_p, args_count, 1, 0),
                          arg_int(args_p, args_count, 2, 0), LV_ANIM_OFF);
    return jerry_undefined();
}

/* lv.scroll_by(h, dx, dy[, anim]) —— 在当前位置上挪多少像素。
 *
 * 两个细节是给"表冠转一格滚一行"和长列表准备的：
 *
 *   - **有界**（lv_obj_scroll_by_bounded）：滚到顶 / 底就停住，不会滚出内容
 *     范围留下一条空白 —— 无界的 scroll_by 可以超过边界，画面上就是空的；
 *   - **默认带缓停**（LV_ANIM_ON，LVGL 的 ease-out）：每一格滑过去慢慢停下，
 *     连续转时下一次从当前位置接着滑。第 4 个参数传 false 则直接跳到位。
 *
 * 符号沿用 LVGL：dy 为负 = 往下滚（显示后面的内容），为正 = 往上滚。 */
static jerry_value_t lvjs_scroll_by(const jerry_call_info_t *call_info_p,
                                    const jerry_value_t args_p[],
                                    const jerry_length_t args_count)
{
    lv_obj_t          *obj;
    lv_anim_enable_t   anim = LV_ANIM_ON;

    (void)call_info_p;

    if (ui_off())
    {
        return jerry_undefined();   /* background: keep the state, drop the paint */
    }
    obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    if (obj == NULL)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.scroll_by(): invalid widget");
    }
    if (args_count >= 4 && jerry_value_is_boolean(args_p[3]))
    {
        anim = jerry_value_is_true(args_p[3]) ? LV_ANIM_ON : LV_ANIM_OFF;
    }

    lv_obj_scroll_by_bounded(obj, arg_int(args_p, args_count, 1, 0),
                                  arg_int(args_p, args_count, 2, 0), anim);
    return jerry_undefined();
}

/* lv.scroll_step(h, detents[, stepPx[, reverse]]) —— 表冠步进：把一个滚动
 * 容器按"一格 = stepPx 像素"滚 detents 格。
 *
 * C 页面的 counterparts 是 sys_ui_encoder_scroll()（sys_interface.h）：同样
 * 有界（滚到顶 / 底停住）+ 缓停动画，默认步长也一样。绑定层不能依赖框架，
 * 所以两边的几行算式各写一份。
 *
 *   detents  这次转动的格数，正 = 顺时针 / 向前
 *   stepPx   一格多少像素，缺省 64（每个列表 / 长页自己可调）
 *   reverse  真 / 非零 = 反向：正转往上滚
 *
 * @return true = 这次转动归这个容器（脚本应 return false 消费掉）。 */
#define JS_SCROLL_STEP_DEF  64

static jerry_value_t lvjs_scroll_step(const jerry_call_info_t *call_info_p,
                                      const jerry_value_t args_p[],
                                      const jerry_length_t args_count)
{
    lv_obj_t *obj;
    int       detents;
    int       step;
    int       reverse = 0;
    int32_t   dy;

    (void)call_info_p;

    if (ui_off())
    {
        return jerry_boolean(true);     /* background: keep the state, drop the paint */
    }
    obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    if (obj == NULL)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.scroll_step(): invalid widget");
    }

    detents = arg_int(args_p, args_count, 1, 0);
    step    = arg_int(args_p, args_count, 2, JS_SCROLL_STEP_DEF);
    if (args_count >= 4)
    {
        reverse = jerry_value_is_boolean(args_p[3])
                      ? (jerry_value_is_true(args_p[3]) ? 1 : 0)
                      : (arg_int(args_p, args_count, 3, 0) != 0);
    }
    if (step <= 0)
    {
        step = JS_SCROLL_STEP_DEF;
    }

    /* LVGL 的 scroll_by：dy 为负 = 往下滚。默认正转 = 往下。 */
    dy = detents * step;
    if (reverse)
    {
        dy = -dy;
    }
    lv_obj_scroll_by_bounded(obj, 0, -dy, LV_ANIM_ON);
    return jerry_boolean(true);
}

/* Current pointer position, in screen coordinates.  Inside a "press" / "move"
 * handler this is where the finger is now - what a slider or a scrub bar
 * needs to follow it. */
static int pointer_coord(int axis)
{
    lv_indev_t *indev = lv_indev_active();
    lv_point_t  p;
    int32_t     px = 0;
    int32_t     py = 0;

    if (g_touch_have)
    {
        return (axis == 0) ? (int)g_touch_x : (int)g_touch_y;
    }
    if (indev != NULL)
    {
        lv_indev_get_point(indev, &p);
        return (axis == 0) ? (int)p.x : (int)p.y;
    }
    /* Outside an LVGL event (the shell polls the drag from a timer) the port
     * still has the latest sample. */
    if (lv_port_pointer_point(&px, &py))
    {
        return (axis == 0) ? (int)px : (int)py;
    }
    return 0;
}

static jerry_value_t lvjs_pointer_x(const jerry_call_info_t *call_info_p,
                                    const jerry_value_t args_p[],
                                    const jerry_length_t args_count)
{
    (void)call_info_p;
    (void)args_p;
    (void)args_count;
    return jerry_number((double)pointer_coord(0));
}

static jerry_value_t lvjs_pointer_y(const jerry_call_info_t *call_info_p,
                                    const jerry_value_t args_p[],
                                    const jerry_length_t args_count)
{
    (void)call_info_p;
    (void)args_p;
    (void)args_count;
    return jerry_number((double)pointer_coord(1));
}

/* lv.gesture() - direction of the swipe being reported to a "gesture"
 * handler.  LVGL names the direction the finger moved in. */
static jerry_value_t lvjs_gesture(const jerry_call_info_t *call_info_p,
                                  const jerry_value_t args_p[],
                                  const jerry_length_t args_count)
{
    lv_dir_t dir;

    (void)call_info_p;
    (void)args_p;
    (void)args_count;

    dir = lv_indev_get_gesture_dir(lv_indev_active());
    switch (dir)
    {
        case LV_DIR_TOP:    return jerry_string_sz("up");
        case LV_DIR_BOTTOM: return jerry_string_sz("down");
        case LV_DIR_LEFT:   return jerry_string_sz("left");
        case LV_DIR_RIGHT:  return jerry_string_sz("right");
        default:            return jerry_string_sz("");
    }
}

static jerry_value_t lvjs_del(const jerry_call_info_t *call_info_p,
                              const jerry_value_t args_p[],
                              const jerry_length_t args_count)
{
    lv_obj_t *obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    int       h   = (args_count >= 1 && jerry_value_is_number(args_p[0]))
                        ? (int)jerry_value_as_number(args_p[0]) : 0;

    (void)call_info_p;

    if (obj == NULL || h < 1 || h > LVJS_MAX_OBJS)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.del(): invalid widget");
    }
    lv_obj_del(obj);
    obj_forget(h);
    if (own()->new_parent == obj)
    {
        own()->new_parent = NULL;
    }
    return jerry_undefined();
}

static jerry_value_t lvjs_clear(const jerry_call_info_t *call_info_p,
                                const jerry_value_t args_p[],
                                const jerry_length_t args_count)
{
    lv_obj_t *scr = script_parent();
    int       i;

    (void)call_info_p;
    (void)args_p;
    (void)args_count;

    for (i = 0; i < LVJS_MAX_OBJS; i++)
    {
        if (g_objs[i] != NULL &&
            (int)g_objs_owner[i] == js_engine_owner() &&
            lv_obj_get_parent(g_objs[i]) == scr)
        {
            lv_obj_del(g_objs[i]);
            obj_forget(i + 1);
        }
    }
    /* A page that just went away cannot stay the parent of new widgets. */
    own()->new_parent = NULL;
    return jerry_undefined();
}

static jerry_value_t lvjs_on(const jerry_call_info_t *call_info_p,
                             const jerry_value_t args_p[],
                             const jerry_length_t args_count)
{
    lv_obj_t   *obj;
    lvjs_str_t  s;
    lv_event_code_t code;

    (void)call_info_p;

    obj = (args_count >= 1) ? obj_get(args_p[0]) : NULL;
    if (obj == NULL || args_count < 3 || !jerry_value_is_function(args_p[2]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "lv.on(): widget, event name, function expected");
    }
    if (str_from_value(args_p[1], &s) != 0)
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "lv.on(): bad event name");
    }
    code = event_from_string(s.p);
    str_free(&s);

    {
        lvjs_cb_t *c = cb_slot_alloc();

        if (c == NULL)
        {
            return jerry_throw_sz(JERRY_ERROR_RANGE,
                                  "lv.on(): out of callbacks");
        }
        c->fn     = jerry_value_copy(args_p[2]);
        c->handle = (uint16_t)((int)jerry_value_as_number(args_p[0]));
        c->code   = code;
        c->owner  = (uint8_t)js_engine_owner();
        c->used   = true;
        c->warned = false;

        /* Touch events are dispatched by the host, control by control, so
         * that an ancestor's handler runs after (and only if) the inner one
         * let it through — see js_bindings_lvgl_touch().  Click / long /
         * change / gesture stay ordinary LVGL events on the widget. */
        if (!is_touch_code(code))
        {
            lv_obj_add_event_cb(obj, lvjs_event_cb, code, c);
        }
    }

    return jerry_undefined();
}

/*----------------------------------------------------------------------------
 * Registration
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

int js_bindings_lvgl_setup(void)
{
    if (g_inited)
    {
        return 0;
    }

    lv_init();
    /* Scripts address images as "A:<path on the device volume>"; the drive
     * has to be known to LVGL before any lv.image() call. */
    (void)lv_port_fs_init();
    if (lv_port_display_init() == NULL)
    {
        return -1;
    }
    g_inited = 1;
    return 0;
}

int js_bindings_lvgl_ready(void)
{
    return g_inited;
}

int js_bindings_lvgl_init(void)
{
    jerry_value_t global;
    jerry_value_t lv;
    int ok = 1;

    if (g_bound)
    {
        return 0;
    }
    if (!g_inited)
    {
        return -1;
    }

    global = jerry_current_realm();
    lv     = jerry_object();

    ok = set_fn(lv, "init",           lvjs_init)           && ok;
    ok = set_fn(lv, "update",         lvjs_update)         && ok;
    ok = set_fn(lv, "label",          lvjs_label)          && ok;
    ok = set_fn(lv, "button",         lvjs_button)         && ok;
    ok = set_fn(lv, "panel",          lvjs_panel)          && ok;
    ok = set_fn(lv, "image",          lvjs_image)          && ok;
#if (CONFIG_GIF > 0)
    ok = set_fn(lv, "gif",            lvjs_gif)            && ok;
#endif
    ok = set_fn(lv, "canvas",         lvjs_canvas)         && ok;
    ok = set_fn(lv, "scroll",         lvjs_scroll)         && ok;
    ok = set_fn(lv, "arc",            lvjs_arc)            && ok;
    ok = set_fn(lv, "parent",         lvjs_parent)         && ok;
    ok = set_fn(lv, "screen",         lvjs_screen)         && ok;
    ok = set_fn(lv, "set_text",       lvjs_set_text)       && ok;
    ok = set_fn(lv, "set_image",      lvjs_set_image)      && ok;
#if (CONFIG_GIF > 0)
    ok = set_fn(lv, "set_gif",        lvjs_set_gif)        && ok;
#endif
    ok = set_fn(lv, "set_pos",        lvjs_set_pos)        && ok;
    ok = set_fn(lv, "set_size",       lvjs_set_size)       && ok;
    ok = set_fn(lv, "set_color",      lvjs_set_color)      && ok;
    ok = set_fn(lv, "set_text_color", lvjs_set_text_color) && ok;
    ok = set_fn(lv, "set_gradient",   lvjs_set_gradient)   && ok;
    ok = set_fn(lv, "set_border",     lvjs_set_border)     && ok;
    ok = set_fn(lv, "set_radius",     lvjs_set_radius)     && ok;
    ok = set_fn(lv, "set_opa",        lvjs_set_opa)        && ok;
    ok = set_fn(lv, "set_scale",      lvjs_set_scale)      && ok;
    ok = set_fn(lv, "set_hidden",     lvjs_set_hidden)     && ok;
    ok = set_fn(lv, "set_value",      lvjs_set_value)      && ok;
    ok = set_fn(lv, "scroll_to",      lvjs_scroll_to)      && ok;
    ok = set_fn(lv, "scroll_by",      lvjs_scroll_by)      && ok;
    ok = set_fn(lv, "scroll_step",    lvjs_scroll_step)    && ok;
    ok = set_fn(lv, "set_width",      lvjs_set_width)      && ok;
    ok = set_fn(lv, "gesture",        lvjs_gesture)        && ok;
    ok = set_fn(lv, "pointer_x",      lvjs_pointer_x)      && ok;
    ok = set_fn(lv, "pointer_y",      lvjs_pointer_y)      && ok;
    ok = set_fn(lv, "set_font",       lvjs_set_font)       && ok;
    ok = set_fn(lv, "align",          lvjs_align)          && ok;
    ok = set_fn(lv, "set_angle",      lvjs_set_angle)      && ok;
    ok = set_fn(lv, "set_clickable",  lvjs_set_clickable)  && ok;
    ok = set_fn(lv, "on",             lvjs_on)             && ok;
    ok = set_fn(lv, "del",            lvjs_del)            && ok;
    ok = set_fn(lv, "clear",          lvjs_clear)          && ok;
    ok = set_prop(global, "lv", lv) && ok;

    jerry_value_free(lv);
    jerry_value_free(global);

    g_bound = ok;
    return ok ? 0 : -1;
}

void js_bindings_lvgl_deinit(void)
{
    int i;

    for (i = 0; i < g_cbs_cap; i++)
    {
        lvjs_cb_t *c = g_cbs[i];

        if (c->used)
        {
            lv_obj_t *obj = (c->handle >= 1 && c->handle <= LVJS_MAX_OBJS)
                                ? g_objs[c->handle - 1] : NULL;

            if (obj != NULL)
            {
                lv_obj_remove_event_cb_with_user_data(obj, lvjs_event_cb, c);
            }
            jerry_value_free(c->fn);
            c->fn   = jerry_undefined();
            c->used = false;
        }
    }
    g_bound = 0;
}

void js_bindings_lvgl_forget_all(void)
{
    int i;

    /* Callbacks are gone already (js_bindings_lvgl_deinit); only the handle
     * table still points at widgets the caller is about to delete. */
    for (i = 0; i < LVJS_MAX_OBJS; i++)
    {
        /* The caller deletes the widgets, so the canvas buffers the binding
         * owns have to go with them. */
        canvas_release(i + 1);
        g_objs[i] = NULL;
    }
    for (i = 0; i < LVJS_OWNERS; i++)
    {
        g_own[i].parent     = NULL;
        g_own[i].new_parent = NULL;
        g_own[i].screen     = NULL;
        g_own[i].no_ui      = 0;
    }
}

/*----------------------------------------------------------------------------
 * One script leaving (the engine as a whole stays up)
 *--------------------------------------------------------------------------*/
static void cb_drop_for_owner(int owner)
{
    int i;

    for (i = 0; i < g_cbs_cap; i++)
    {
        lvjs_cb_t *c = g_cbs[i];

        if (!c->used || (int)c->owner != owner)
        {
            continue;
        }
        if (c->handle >= 1 && c->handle <= LVJS_MAX_OBJS)
        {
            lv_obj_t *obj = g_objs[c->handle - 1];

            if (obj != NULL)
            {
                lv_obj_remove_event_cb_with_user_data(obj, lvjs_event_cb, c);
            }
        }
        jerry_value_free(c->fn);
        c->fn   = jerry_undefined();
        c->used = false;
    }
}

void js_bindings_lvgl_app_reset(int owner)
{
    if (owner < 0 || owner >= LVJS_OWNERS)
    {
        return;
    }
    g_own[owner].parent     = NULL;
    g_own[owner].new_parent = NULL;
    g_own[owner].screen     = NULL;
    g_own[owner].no_ui      = 0;
}

void js_bindings_lvgl_app_set_screen(int owner, lv_obj_t *screen)
{
    if (owner < 0 || owner >= LVJS_OWNERS)
    {
        return;
    }
    g_own[owner].screen = screen;
    g_own[owner].parent = screen;
}

void js_bindings_lvgl_app_set_ui_live(int owner, int live)
{
    if (owner < 0 || owner >= LVJS_OWNERS)
    {
        return;
    }
    g_own[owner].no_ui = live ? 0 : 1;
}

void js_bindings_lvgl_deinit_app(int owner)
{
    cb_drop_for_owner(owner);
}

void js_bindings_lvgl_forget_app(int owner)
{
    int i;

    cb_drop_for_owner(owner);
    for (i = 0; i < LVJS_MAX_OBJS; i++)
    {
        if (g_objs[i] != NULL && (int)g_objs_owner[i] == owner)
        {
            /* Still alive: the canvas buffer has to go with the widget. */
            canvas_release(i + 1);
            g_objs[i] = NULL;
        }
    }
    js_bindings_lvgl_app_reset(owner);
}

#else /* !CONFIG_LVGL */

#include <stddef.h>

int  js_bindings_lvgl_setup(void) { return -1; }
int  js_bindings_lvgl_ready(void) { return 0; }
int  js_bindings_lvgl_init(void)  { return -1; }
void js_bindings_lvgl_deinit(void) { }
void js_bindings_lvgl_forget_all(void) { }
void js_bindings_lvgl_app_reset(int owner) { (void)owner; }
void js_bindings_lvgl_app_set_screen(int owner, struct _lv_obj_t *screen)
{ (void)owner; (void)screen; }
void js_bindings_lvgl_app_set_ui_live(int owner, int live)
{ (void)owner; (void)live; }
void js_bindings_lvgl_deinit_app(int owner) { (void)owner; }
void js_bindings_lvgl_forget_app(int owner) { (void)owner; }
int  js_bindings_lvgl_register_font(const char *name,
                                    const struct _lv_font_t *font)
{ (void)name; (void)font; return -1; }
void *js_bindings_lvgl_canvas_data(int handle, int *w, int *h, int *stride)
{ (void)handle; (void)w; (void)h; (void)stride; return NULL; }
void js_bindings_lvgl_canvas_refresh(int handle) { (void)handle; }

#endif /* CONFIG_LVGL */
