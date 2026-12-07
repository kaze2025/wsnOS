/**
 * @file js_background_service.c
 * Resident mini-programs - see js_background_service.h for the model.
 *
 * One slot per application: the script, its closure (the whole application
 * state), its widgets and its screen.  A slot holds one engine reference, so
 * the engine, the realm and every other application survive a script that
 * comes and goes (a watch face, another mini-program).
 *
 * The pump is the only place frames are called.  It is re-entrant-safe: the
 * host calls it from its main loop, and os.sleep() calls it from inside a
 * blocking script, which may itself be a frame of an application (nested
 * pump) - the guard drops the inner call.
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0) && (CONFIG_JS > 0)

#include "js_background_service.h"

#include "js_app.h"
#include "js_bindings_audio.h"
#include "js_bindings_lvgl.h"
#include "js_bindings_video.h"
#include "js_engine.h"

#include "wsn_api.h"

#include <stdint.h>
#include <string.h>

/** Default frame period when sys.frame() is called without one. */
#define BG_DEF_PERIOD_MS     33u
/** Fastest period a script may ask for (a 60 Hz screen is the limit). */
#define BG_MIN_PERIOD_MS     16u
/** Watchdog for a frame: longer than any sane frame, short enough to notice
 *  a script that stopped yielding on the first frame after it happens. */
#define BG_FRAME_TIMEOUT_MS  250u
/** Watchdog for a script's top level (building the UI, decoding images). */
#define BG_LAUNCH_TIMEOUT_MS 15000u
/** Frames that throw before the application is stopped. */
#define BG_MAX_ERRORS        3u
/** One [bg] log line per this window (0 = off). */
#define BG_LOG_INTERVAL_MS   10000u
/** How often the chip state (green dot) is pushed to the host. */
#define BG_SOUND_INTERVAL_MS 500u
/** How long a sound counts as going on after it was last seen.  A looping
 *  track goes quiet for a poll while the driver refills it; nothing may be
 *  judged silent - for the green dot or for the channel - on that gap. */
#define BG_SOUND_HOLD_MS     1500u

typedef struct
{
    js_bg_state_t  state;
    char           path[128];
    char           name[40];
    char           state_str[64];   /* sys.background() payload */
    char           resume_str[64];  /* handed to sys.resume()    */
    void          *screen;
    jerry_value_t  frame_fn;
    jerry_value_t  show_fn;
    jerry_value_t  hide_fn;
    jerry_value_t  encoder_fn;      /* sys.onEncoder(fn) */
    uint32_t       period_ms;
    uint32_t       next_ms;
    uint32_t       last_ms;         /* when the last frame ran (elapsed time) */
    uint32_t       sound_ms;        /* when sound was last seen (see
                                     *   BG_SOUND_HOLD_MS; 0 = never)          */
    uint32_t       frames;
    uint32_t       errors;
    uint32_t       born_ms;         /* LRU when every slot is busy */
    uint8_t        has_frame;
    uint8_t        has_show;
    uint8_t        has_hide;
    uint8_t        has_encoder;
    uint8_t        hide_req;
    uint8_t        exit_req;
    uint8_t        paused;          /* 预加载：界面建好了，帧与声音还没开始 */
} js_bg_app_t;

static js_bg_app_t        g_apps[JS_BG_MAX_APPS];
static const js_bg_host_t *g_host;
static int                g_current = JS_BG_SLOT_NONE;
static int                g_pumping;
static int                g_count;
static int                g_next_paused;   /* 下一次启动只跑界面 */
static uint32_t           g_log_ms;
static uint32_t           g_sound_ms;

/*----------------------------------------------------------------------------
 * Small helpers
 *--------------------------------------------------------------------------*/
static int slot_valid(int slot)
{
    return (slot >= 0 && slot < JS_BG_MAX_APPS) &&
           (g_apps[slot].state != JS_BG_FREE);
}

static int owner_of(int slot)
{
    return JS_BG_OWNER_OF(slot);
}

/* The slot the bindings should act for: the one being executed, or - for a
 * call made from an event callback - the owner the engine reports. */
static int current_slot(void)
{
    int o;

    if (g_current >= 0)
    {
        return g_current;
    }
    o = js_engine_owner();
    if (o <= 0 || o > JS_BG_MAX_APPS)
    {
        return JS_BG_SLOT_NONE;
    }
    return o - 1;
}

static void values_release(js_bg_app_t *app)
{
    if (app->has_frame)
    {
        jerry_value_free(app->frame_fn);
        app->has_frame = 0;
    }
    if (app->has_show)
    {
        jerry_value_free(app->show_fn);
        app->has_show = 0;
    }
    if (app->has_hide)
    {
        jerry_value_free(app->hide_fn);
        app->has_hide = 0;
    }
    if (app->has_encoder)
    {
        jerry_value_free(app->encoder_fn);
        app->has_encoder = 0;
    }
}

/* Call a JS callback of @p slot with that application's identity. */
static void call_value(int slot, jerry_value_t fn)
{
    if (!jerry_value_is_function(fn))
    {
        return;
    }
    g_current = slot;
    (void)js_engine_call_function(fn, BG_FRAME_TIMEOUT_MS, owner_of(slot));
    g_current = JS_BG_SLOT_NONE;
}

/*----------------------------------------------------------------------------
 * Slot lifecycle
 *--------------------------------------------------------------------------*/
static void do_stop(int slot)
{
    js_bg_app_t *app = &g_apps[slot];
    int          owner = owner_of(slot);
    void        *screen = app->screen;
    char         path[sizeof(app->path)];

    memcpy(path, app->path, sizeof(path));
    path[sizeof(path) - 1] = '\0';

    /* JS values first: they belong to the engine, which is still up. */
    values_release(app);

    /* Widget handles and callbacks of this script - before the host deletes
     * the widgets they point at. */
    js_bindings_lvgl_forget_app(owner);
    if (g_host != NULL && g_host->script_end != NULL)
    {
        g_host->script_end(owner);
    }

    /* Whatever the script put on the shared devices goes with it.  Each
     * device is single-channel, so "this owner loaded it" is enough. */
    js_engine_enter(owner);
    if (js_bindings_audio_used_for(owner))
    {
        js_bindings_audio_halt();
    }
    if (js_bindings_video_used_for(owner))
    {
        js_bindings_video_halt();
    }
    js_engine_leave();
    js_bindings_audio_app_reset(owner);
    js_bindings_video_app_reset(owner);

    app->state     = JS_BG_FREE;
    app->screen    = NULL;
    app->hide_req  = 0;
    app->exit_req  = 0;
    app->paused    = 0;
    app->period_ms = 0;
    app->frames    = 0;
    app->errors    = 0;
    app->sound_ms  = 0;
    app->path[0]   = '\0';
    app->name[0]   = '\0';
    if (g_count > 0)
    {
        g_count--;
    }

    wsn_printf("[bg] %s stopped\r\n", path);

    /* The host leaves the app list on screen when this was the app on screen
     * (and drops the control-centre chip in any case). */
    if (g_host != NULL && g_host->screen_delete != NULL && screen != NULL)
    {
        g_host->screen_delete(screen);
    }
    if (g_host != NULL && g_host->app_gone != NULL)
    {
        g_host->app_gone(path);
    }

    /* One reference per resident application; the last stop closes the
     * engine. */
    js_engine_deinit();
}

/* Take @p slot out of the foreground.  @p to_dial is 0 when another
 * application takes the screen right away (show): the dial must not be
 * loaded in between. */
static void do_hide(int slot, int to_dial)
{
    js_bg_app_t *app = &g_apps[slot];

    app->hide_req = 0;
    if (app->state != JS_BG_FOREGROUND)
    {
        return;
    }

    /* The script sees the transition while its UI is still writable, so it
     * can leave the screen in a sensible state. */
    if (app->has_hide)
    {
        call_value(slot, app->hide_fn);
    }

    app->state = JS_BG_BACKGROUND;

    /* From here on the application keeps every widget and all of its state,
     * but its lv.* writes are dropped instead of being painted. */
    js_bindings_lvgl_app_set_ui_live(owner_of(slot), 0);

    if (to_dial && g_host != NULL && g_host->screen_hide != NULL)
    {
        g_host->screen_hide(app->screen);
    }
    if (g_host != NULL && g_host->resident_hidden != NULL)
    {
        g_host->resident_hidden(app->path);
    }
    wsn_printf("[bg] %s -> background\r\n", app->name);
}

/* A free slot, or the oldest background application's. */
static int slot_alloc(void)
{
    int i;
    int best = JS_BG_SLOT_NONE;

    for (i = 0; i < JS_BG_MAX_APPS; i++)
    {
        if (g_apps[i].state == JS_BG_FREE)
        {
            return i;
        }
    }
    /* 优先逐出“预加载起来、还没人用”的页面应用：它只是为了滑过去时界面
     * 已经在，占着槽位却不跑任何逻辑。真正的后台应用（在放歌、在导航）
     * 留到没有别的选择时再说 —— 那样才会丢进度。 */
    for (i = 0; i < JS_BG_MAX_APPS; i++)
    {
        if (g_apps[i].paused && g_apps[i].state != JS_BG_BACKGROUND &&
            (best < 0 ||
             (int32_t)(g_apps[i].born_ms - g_apps[best].born_ms) < 0))
        {
            best = i;
        }
    }
    if (best >= 0)
    {
        wsn_printf("[bg] no free slot, stopping %s\r\n", g_apps[best].name);
        do_stop(best);
        return best;
    }

    for (i = 0; i < JS_BG_MAX_APPS; i++)
    {
        if (g_apps[i].state != JS_BG_BACKGROUND && !g_apps[i].paused)
        {
            continue;
        }
        if (best < 0 ||
            (int32_t)(g_apps[i].born_ms - g_apps[best].born_ms) < 0)
        {
            best = i;
        }
    }
    if (best >= 0)
    {
        wsn_printf("[bg] no free slot, stopping %s\r\n", g_apps[best].name);
        do_stop(best);
        return best;
    }
    return JS_BG_SLOT_NONE;
}

/*----------------------------------------------------------------------------
 * Launch
 *--------------------------------------------------------------------------*/
int js_bg_launch(const char *path, const char *name, const char *resume)
{
    js_app_t      js;
    js_bg_app_t  *app;
    jerry_value_t fn;
    int           slot;
    int           owner;
    int           fresh;
    int           paused = g_next_paused;
    int           rc;

    /* 一次性意图：无论这次启动成功与否都在这里消费掉。 */
    g_next_paused = 0;

    if (path == NULL || path[0] == '\0')
    {
        return -1;
    }

    /* Already resident: opening it again means bringing it to the front. */
    slot = js_bg_find(path);
    if (slot >= 0)
    {
        return js_bg_show(path);
    }

    if (js_bindings_lvgl_setup() != 0)
    {
        wsn_printf("[bg] display not available\r\n");
        return -1;
    }

    slot = slot_alloc();
    if (slot < 0)
    {
        wsn_printf("[bg] no slot for %s\r\n", path);
        return -1;
    }

    if (js_app_load(&js, path, path, NULL) != 0)
    {
        wsn_printf("[bg] cannot read %s\r\n", path);
        return -1;
    }

    app = &g_apps[slot];
    memset(app, 0, sizeof(*app));
    strncpy(app->path, path, sizeof(app->path) - 1);
    strncpy(app->name, (name != NULL) ? name : path, sizeof(app->name) - 1);
    strncpy(app->resume_str, (resume != NULL) ? resume : "",
            sizeof(app->resume_str) - 1);
    app->born_ms = (uint32_t)wsn_get_msec();
    app->paused  = (uint8_t)(paused ? 1 : 0);

    /* The application's own screen: created empty here, filled by the script
     * from its top level. */
    if (g_host != NULL && g_host->screen_begin != NULL)
    {
        app->screen = g_host->screen_begin(app->name);
    }
    if (app->screen == NULL)
    {
        wsn_printf("[bg] no screen for %s\r\n", app->name);
        js_app_free(&js);
        app->state = JS_BG_FREE;
        app->path[0] = '\0';
        return -1;
    }

    fresh = !js_engine_up();
    if (js_engine_init() != 0)
    {
        wsn_printf("[bg] engine init failed\r\n");
        js_app_free(&js);
        app->state = JS_BG_FREE;
        app->path[0] = '\0';
        if (g_host != NULL && g_host->screen_delete != NULL)
        {
            g_host->screen_delete(app->screen);
        }
        app->screen = NULL;
        return -1;
    }

    owner = owner_of(slot);

    /* The host registers its own JS objects on a new engine, or forgets the
     * ones the previous script of this slot left. */
    if (g_host != NULL && g_host->script_begin != NULL)
    {
        g_host->script_begin(owner, fresh);
    }

    /* Everything the bindings remember about this slot starts from scratch:
     * a new script owns no widget, no track and no clip. */
    js_engine_enter(owner);
    js_bindings_lvgl_app_reset(owner);
    js_bindings_audio_app_reset(owner);
    js_bindings_video_app_reset(owner);
    js_engine_leave();
    js_bindings_lvgl_app_set_screen(owner, app->screen);
    js_bindings_lvgl_app_set_ui_live(owner, 1);

    app->state     = JS_BG_FOREGROUND;
    app->hide_req  = 0;
    app->exit_req  = 0;
    app->has_frame   = 0;
    app->has_show    = 0;
    app->has_hide    = 0;
    app->has_encoder = 0;
    g_count++;

    wsn_printf("[bg] launching %s (%u bytes) in slot %d\r\n",
               js.path, (unsigned)js.length, slot);

    /* The script is parsed as a function and called: its top-level `var`s
     * live in that function scope, so two applications never share a name. */
    fn = js_engine_parse_function(js.data, js.length, js.path);
    js_app_free(&js);
    if (jerry_value_is_exception(fn))
    {
        wsn_printf("[bg] syntax error in %s\r\n", app->name);
        jerry_value_free(fn);
        do_stop(slot);
        return -1;
    }

    g_current = slot;
    rc = js_engine_call_function(fn, BG_LAUNCH_TIMEOUT_MS, owner);
    g_current = JS_BG_SLOT_NONE;
    jerry_value_free(fn);

    if (app->state == JS_BG_FREE)
    {
        return (rc >= 0) ? 0 : -1;      /* the script stopped itself */
    }
    if (rc < 0)
    {
        do_stop(slot);
        return -1;
    }
    if (app->exit_req)
    {
        do_stop(slot);
        return 0;
    }
    if (!app->has_frame)
    {
        /* One-shot script: it never asked to be driven, so it is over. */
        wsn_printf("[bg] %s registered no frame, leaving\r\n", app->name);
        do_stop(slot);
        return 0;
    }

    app->next_ms = (uint32_t)wsn_get_msec();
    return 0;
}

/*----------------------------------------------------------------------------
 * State queries
 *--------------------------------------------------------------------------*/
int js_bg_foreground(void)
{
    int i;

    for (i = 0; i < JS_BG_MAX_APPS; i++)
    {
        /* 预加载起来的（还没唤醒的）不在屏幕上，别人不该因为它让路。 */
        if (g_apps[i].state == JS_BG_FOREGROUND && !g_apps[i].paused)
        {
            return i;
        }
    }
    return JS_BG_SLOT_NONE;
}

const char *js_bg_foreground_path(void)
{
    int slot = js_bg_foreground();

    return (slot >= 0) ? g_apps[slot].path : NULL;
}

const char *js_bg_foreground_name(void)
{
    int slot = js_bg_foreground();

    return (slot >= 0) ? g_apps[slot].name : NULL;
}

int js_bg_find(const char *path)
{
    int i;

    if (path == NULL)
    {
        return JS_BG_SLOT_NONE;
    }
    for (i = 0; i < JS_BG_MAX_APPS; i++)
    {
        if (g_apps[i].state != JS_BG_FREE && strcmp(g_apps[i].path, path) == 0)
        {
            return i;
        }
    }
    return JS_BG_SLOT_NONE;
}

js_bg_state_t js_bg_state(int slot)
{
    if (slot < 0 || slot >= JS_BG_MAX_APPS)
    {
        return JS_BG_FREE;
    }
    return g_apps[slot].state;
}

int js_bg_count(void)
{
    return g_count;
}

int js_bg_current(void)
{
    return g_current;
}

int js_bg_owner_foreground(void)
{
    int slot = js_bg_foreground();

    return (slot >= 0) ? owner_of(slot) : JS_ENGINE_OWNER_SYSTEM;
}

int js_bg_exit_requested(void)
{
    int slot = current_slot();

    return (slot >= 0) ? g_apps[slot].exit_req : 0;
}

/* The device's own answer: is sound going out right now? */
static int slot_sounding_now(int slot)
{
    int owner = owner_of(slot);

    if (js_bindings_video_sounding_for(owner))
    {
        return 1;
    }
    return js_bindings_audio_sounding_for(owner);
}

int js_bg_slot_sounding(int slot)
{
    uint32_t now;

    if (!slot_valid(slot))
    {
        return 0;
    }
    if (slot_sounding_now(slot))
    {
        now = (uint32_t)wsn_get_msec();
        g_apps[slot].sound_ms = (now != 0u) ? now : 1u;
        return 1;
    }
    /* The driver refills a looping track in bursts; between two bursts the
     * queue is empty for a poll.  The app has not stopped - it is the same
     * hold the host applies to the app on screen before believing it went
     * quiet (FG_QUIET_MS). */
    now = (uint32_t)wsn_get_msec();
    if (g_apps[slot].sound_ms != 0u &&
        (int32_t)(now - g_apps[slot].sound_ms) < (int32_t)BG_SOUND_HOLD_MS)
    {
        return 1;
    }
    return 0;
}

int js_bg_other_sounding(int slot)
{
    int i;

    for (i = 0; i < JS_BG_MAX_APPS; i++)
    {
        if (i != slot && slot_valid(i) && js_bg_slot_sounding(i))
        {
            return 1;
        }
    }
    return 0;
}

int js_bg_background_sounding(void)
{
    int i;

    for (i = 0; i < JS_BG_MAX_APPS; i++)
    {
        if (g_apps[i].state == JS_BG_BACKGROUND && js_bg_slot_sounding(i))
        {
            return 1;
        }
    }
    return 0;
}

int js_bg_focus(void)
{
    int slot = g_current;

    /* Not an application (the shell, a watch face, a legacy script): the old
     * model arbitrates itself, nothing is muted here. */
    if (slot < 0 || slot >= JS_BG_MAX_APPS)
    {
        return 1;
    }
    /* 预加载起来的应用界面都还没见面：它出声只会是"凭空"的。脚本问
     * sys.audioFocus() 就会得到 false，于是自己安静地等到被唤醒。 */
    if (g_apps[slot].paused)
    {
        return 0;
    }
    if (g_host == NULL || g_host->may_sound == NULL)
    {
        return 1;
    }
    return g_host->may_sound(slot) ? 1 : 0;
}

/*----------------------------------------------------------------------------
 * Requests
 *--------------------------------------------------------------------------*/
void js_bg_hide(void)
{
    int slot = js_bg_foreground();

    if (slot >= 0)
    {
        /* Carried out by the pump: whoever asked (an LVGL callback, a frame)
         * is still on the stack and the screen cannot go away under it. */
        g_apps[slot].hide_req = 1;
    }
}

void js_bg_request_exit(void)
{
    int slot = current_slot();

    if (slot < 0)
    {
        slot = js_bg_foreground();
    }
    if (slot >= 0)
    {
        g_apps[slot].exit_req = 1;
        return;
    }
    /* Neither an application nor one on screen: the shell's own script (a
     * face, a one-shot) is what has to stop. */
    js_engine_request_stop();
}

void js_bg_hide_path(const char *path)
{
    int slot = js_bg_find(path);

    if (slot >= 0)
    {
        g_apps[slot].hide_req = 1;
    }
}

void js_bg_exit_path(const char *path)
{
    int slot = js_bg_find(path);

    if (slot >= 0)
    {
        g_apps[slot].exit_req = 1;
    }
}

int js_bg_show(const char *path)
{
    int          slot = js_bg_find(path);
    js_bg_app_t *app;
    int          fg;

    if (slot < 0)
    {
        return -1;
    }
    app = &g_apps[slot];
    if (app->state == JS_BG_FOREGROUND && !app->paused)
    {
        return 0;
    }

    /* 谁真的在屏幕上（预加载的不算），先问清楚再把这个应用转正。 */
    fg = js_bg_foreground();
    if (fg >= 0 && fg != slot)
    {
        do_hide(fg, 0);                 /* the one in front steps back */
    }

    /* 预加载起来的：界面早就画好了，现在真的把它放到屏幕上，第一帧立刻
     * 跑（它要补上停留期间的数据，比如音乐从这里开始出声）。 */
    app->paused   = 0;
    app->state    = JS_BG_FOREGROUND;
    app->hide_req = 0;
    js_bindings_lvgl_app_set_ui_live(owner_of(slot), 1);
    if (g_host != NULL && g_host->screen_show != NULL)
    {
        g_host->screen_show(app->screen, app->name);
    }
    if (app->has_show)
    {
        call_value(slot, app->show_fn);
    }
    /* The first frame is due at once: it repaints what the background frames
     * were not allowed to draw. */
    app->next_ms = 0;
    app->last_ms = 0;
    wsn_printf("[bg] %s -> foreground\r\n", app->name);
    return 0;
}

/*----------------------------------------------------------------------------
 * 预加载：只跑界面
 *
 * 一级页面的相邻页要在用户还没滑到它时就画好，但那时候页面还看不见，它的
 * 数据（进度、列表、声音）没有任何理由开始跑。所以启动分成两半：顶层照常
 * 建控件树（界面），然后挂起 —— 帧不泵、扬声器不给；页面露出一部分时再
 * js_bg_resume_path()。
 *--------------------------------------------------------------------------*/
void js_bg_launch_paused(void)
{
    g_next_paused = 1;
}

int js_bg_paused(const char *path)
{
    int slot = js_bg_find(path);

    return (slot >= 0) ? g_apps[slot].paused : 0;
}

int js_bg_resume_path(const char *path)
{
    int          slot = js_bg_find(path);
    js_bg_app_t *app;

    if (slot < 0)
    {
        return 0;
    }
    app = &g_apps[slot];
    if (!app->paused)
    {
        return 0;
    }

    app->paused  = 0;
    app->next_ms = 0;       /* 下一帧立刻跑：页面露出来的这一刻数据就该动 */
    app->last_ms = 0;
    wsn_printf("[bg] %s resumed (page in sight)\r\n", app->name);
    return 1;
}

int js_bg_free_slots(void)
{
    int i;
    int n = 0;

    for (i = 0; i < JS_BG_MAX_APPS; i++)
    {
        if (g_apps[i].state == JS_BG_FREE)
        {
            n++;
        }
    }
    return n;
}

int js_bg_pause_path(const char *path)
{
    int          slot = js_bg_find(path);
    int          owner;
    js_bg_app_t *app;

    if (slot < 0)
    {
        return 0;
    }
    app = &g_apps[slot];
    if (app->paused || app->state != JS_BG_FOREGROUND)
    {
        return 0;
    }

    app->paused = 1;

    /* 帧停了，循环播放的曲目就没有人再给它补数据：把设备收回来。脚本的
     * 看门狗在页面重新露出来、帧恢复时自己接着放。 */
    owner = owner_of(slot);
    js_engine_enter(owner);
    if (js_bindings_audio_used_for(owner))
    {
        js_bindings_audio_halt();
    }
    js_engine_leave();

    wsn_printf("[bg] %s paused (page left sight)\r\n", app->name);
    return 1;
}

/*----------------------------------------------------------------------------
 * Registrations (sys.frame / onShow / onHide / background)
 *--------------------------------------------------------------------------*/
int js_bg_register_frame(jerry_value_t fn, uint32_t period_ms)
{
    int          slot = current_slot();
    js_bg_app_t *app;

    if (slot < 0 || !jerry_value_is_function(fn))
    {
        return -1;
    }
    app = &g_apps[slot];

    if (period_ms == 0)
    {
        period_ms = BG_DEF_PERIOD_MS;
    }
    else if (period_ms < BG_MIN_PERIOD_MS)
    {
        period_ms = BG_MIN_PERIOD_MS;
    }
    if (app->has_frame)
    {
        jerry_value_free(app->frame_fn);
    }
    app->frame_fn  = jerry_value_copy(fn);
    app->has_frame = 1;
    app->period_ms = period_ms;
    app->next_ms   = (uint32_t)wsn_get_msec();
    return 0;
}

int js_bg_register_show(jerry_value_t fn)
{
    int          slot = current_slot();
    js_bg_app_t *app;

    if (slot < 0 || !jerry_value_is_function(fn))
    {
        return -1;
    }
    app = &g_apps[slot];
    if (app->has_show)
    {
        jerry_value_free(app->show_fn);
    }
    app->show_fn  = jerry_value_copy(fn);
    app->has_show = 1;
    return 0;
}

int js_bg_register_hide(jerry_value_t fn)
{
    int          slot = current_slot();
    js_bg_app_t *app;

    if (slot < 0 || !jerry_value_is_function(fn))
    {
        return -1;
    }
    app = &g_apps[slot];
    if (app->has_hide)
    {
        jerry_value_free(app->hide_fn);
    }
    app->hide_fn  = jerry_value_copy(fn);
    app->has_hide = 1;
    return 0;
}

int js_bg_register_encoder(jerry_value_t fn)
{
    int          slot = current_slot();
    js_bg_app_t *app;

    if (slot < 0 || !jerry_value_is_function(fn))
    {
        return -1;
    }
    app = &g_apps[slot];
    if (app->has_encoder)
    {
        jerry_value_free(app->encoder_fn);
    }
    app->encoder_fn  = jerry_value_copy(fn);
    app->has_encoder = 1;
    return 0;
}

/* 旋转编码器的一个事件交给**屏幕上那个应用**（框架已经把轮询到的 BDD
 * 事件翻译成 type/delta/held_ms）。回调的约定和触摸一样：
 *
 *     return true;   → 交还外层（页面 → 框架），框架拿转动去翻一级界面
 *     return false;  → 这个应用消费了，框架什么都不做
 *     没有返回       → 按消费处理（同触摸：不表态不等于放行）
 *
 * 没有应用、或它没登记 sys.onEncoder() 时返回 0 —— 事件直接落到下面的
 * 页面 / 框架。
 *
 * 回调以应用自己的身份运行（owner = slot + 1），和帧回调一样：它里面的
 * lv.*、sys.frame()、sys.background() 看到的都是这个应用的记录。事件
 * 回调抛异常会计数，连错 3 次结束应用，与帧同一条规矩。
 *
 * @return 1 = 这一层消费了；0 = 交还外层。 */
int js_bg_encoder_event(const char *type, int32_t delta, uint32_t held_ms)
{
    jerry_value_t args[3];
    js_bg_app_t  *app;
    int           slot = js_bg_foreground();
    int           rc;
    int           pass = 0;
    int           consumed = 1;

    if (slot < 0 || !js_engine_up())
    {
        return 0;
    }
    app = &g_apps[slot];
    if (!app->has_encoder)
    {
        return 0;
    }

    args[0] = jerry_string_sz((type != NULL) ? type : "");
    args[1] = jerry_number((double)delta);
    args[2] = jerry_number((double)held_ms);

    g_current = slot;
    rc = js_engine_call_function_args(app->encoder_fn, args, 3,
                                      BG_FRAME_TIMEOUT_MS, owner_of(slot));
    g_current = JS_BG_SLOT_NONE;

    jerry_value_free(args[0]);
    jerry_value_free(args[1]);
    jerry_value_free(args[2]);

    /* 只有**明确返回 true** 才算放行。异常 / 超时 / 没表态都按消费算，
     * 免得一个坏掉的回调让框架同时去翻页。 */
    if (rc == 0 && js_engine_last_bool(&pass) && pass)
    {
        consumed = 0;
    }

    if (app->state == JS_BG_FREE || rc == 1)
    {
        return 1;                       /* 回调里把自己结束了 */
    }
    if (rc < 0)
    {
        app->errors++;
        if (app->errors >= BG_MAX_ERRORS)
        {
            wsn_printf("[bg] %s: %u encoder errors, stopping\r\n",
                       app->name, (unsigned)app->errors);
            app->exit_req = 1;
        }
    }
    return consumed;
}

int js_bg_set_state(const char *state)
{
    int          slot = current_slot();
    js_bg_app_t *app;

    if (slot < 0)
    {
        return -1;
    }
    app = &g_apps[slot];
    if (state == NULL)
    {
        app->state_str[0] = '\0';
        return 0;
    }
    strncpy(app->state_str, state, sizeof(app->state_str) - 1);
    app->state_str[sizeof(app->state_str) - 1] = '\0';
    return 0;
}

const char *js_bg_resume(void)
{
    int slot = current_slot();

    return (slot >= 0) ? g_apps[slot].resume_str : "";
}

/*----------------------------------------------------------------------------
 * Frames and the pump
 *--------------------------------------------------------------------------*/
static void call_frame(int slot, uint32_t now_ms)
{
    js_bg_app_t  *app = &g_apps[slot];
    jerry_value_t arg;
    uint32_t      dt;
    int           rc;

    /* Elapsed time since the previous frame, the one thing a script cannot
     * compute for itself (it may have been in the background in between).
     * Capped: a stall of the whole system is not a second of app logic. */
    dt = (app->last_ms != 0) ? (now_ms - app->last_ms) : app->period_ms;
    if (dt > 1000u)
    {
        dt = 1000u;
    }
    app->last_ms = now_ms;
    app->next_ms = now_ms + app->period_ms;
    app->frames++;

    arg = jerry_number((double)dt);
    g_current = slot;
    rc = js_engine_call_function_args(app->frame_fn, &arg, 1,
                                      BG_FRAME_TIMEOUT_MS, owner_of(slot));
    g_current = JS_BG_SLOT_NONE;
    jerry_value_free(arg);

    if (app->state == JS_BG_FREE)
    {
        return;                         /* the frame stopped itself */
    }
    if (rc == 1)
    {
        app->exit_req = 1;              /* a stop request aimed at this slot */
        return;
    }
    if (rc < 0)
    {
        app->errors++;
        if (app->errors >= BG_MAX_ERRORS)
        {
            wsn_printf("[bg] %s: %u frame errors, stopping\r\n",
                       app->name, (unsigned)app->errors);
            app->exit_req = 1;
        }
    }
}

void js_bg_pump(uint32_t now_ms)
{
    uint32_t total = 0;
    int      i;

    if (g_pumping || g_count <= 0 || !js_engine_up())
    {
        return;
    }
    g_pumping = 1;

    /* 1. What an LVGL callback asked for: nothing is deleted or stopped while
     *    an event is still being dispatched. */
    for (i = 0; i < JS_BG_MAX_APPS; i++)
    {
        if (g_apps[i].state == JS_BG_FREE)
        {
            continue;
        }
        if (g_apps[i].exit_req)
        {
            do_stop(i);
        }
        else if (g_apps[i].hide_req)
        {
            do_hide(i, 1);
        }
    }

    /* 2. One frame per application that is due.  Foreground and background
     *    slots alike: that is what "a backgrounded app keeps running" means. */
    for (i = 0; i < JS_BG_MAX_APPS; i++)
    {
        js_bg_app_t *app = &g_apps[i];

        if (app->state == JS_BG_FREE || !app->has_frame || app->exit_req ||
            app->paused)
        {
            continue;                   /* 预加载：只建了界面，逻辑还没开始 */
        }
        if ((int32_t)(now_ms - app->next_ms) < 0)
        {
            continue;
        }
        call_frame(i, now_ms);
    }

    /* 3. The control centre's green dots. */
    if ((int32_t)(now_ms - g_sound_ms) >= 0)
    {
        g_sound_ms = now_ms + BG_SOUND_INTERVAL_MS;
        if (g_host != NULL && g_host->resident_sound != NULL)
        {
            for (i = 0; i < JS_BG_MAX_APPS; i++)
            {
                if (g_apps[i].state == JS_BG_BACKGROUND)
                {
                    g_host->resident_sound(g_apps[i].path,
                                           js_bg_slot_sounding(i));
                }
            }
        }
    }

    /* 4. [bg] line: the proof, on the console, that hidden applications are
     *    still being driven. */
    if (BG_LOG_INTERVAL_MS > 0 && (int32_t)(now_ms - g_log_ms) >= 0)
    {
        g_log_ms = now_ms + BG_LOG_INTERVAL_MS;

        /* JerryScript 自己的堆（和内核堆分开）：实际分配 / 池大小 / 历史峰值。
         * 需要编译期打开 JERRY_MEM_STATS（Makefile.mingw 里开着）。 */
        {
            jerry_heap_stats_t hs;

            if (jerry_heap_stats(&hs))
            {
                wsn_printf("[js] heap %uK/%uK peak %uK\r\n",
                           (unsigned)(hs.allocated_bytes / 1024u),
                           (unsigned)(hs.size / 1024u),
                           (unsigned)(hs.peak_allocated_bytes / 1024u));
            }
        }

        for (i = 0; i < JS_BG_MAX_APPS; i++)
        {
            total += g_apps[i].frames;
        }
        if (total > 0)
        {
            const char *fg = js_bg_foreground_name();

            wsn_printf("[bg] fg=%s apps=%d frames=%u",
                       (fg != NULL) ? fg : "-", g_count, (unsigned)total);
            for (i = 0; i < JS_BG_MAX_APPS; i++)
            {
                if (g_apps[i].state != JS_BG_FREE)
                {
                    wsn_printf(" %s%s=%u", g_apps[i].name,
                               (g_apps[i].state == JS_BG_FOREGROUND) ? "(fg)"
                                                                    : "",
                               (unsigned)g_apps[i].frames);
                }
            }
            wsn_printf("\r\n");
        }
    }

    g_pumping = 0;
}

void js_bg_set_host(const js_bg_host_t *host)
{
    g_host = host;
}

#else /* !(CONFIG_LVGL && CONFIG_JS) */

#include "js_background_service.h"
#include <stddef.h>

void js_bg_set_host(const js_bg_host_t *host) { (void)host; }
int  js_bg_launch(const char *p, const char *n, const char *r)
{ (void)p; (void)n; (void)r; return -1; }
void js_bg_hide(void) { }
int  js_bg_show(const char *p) { (void)p; return -1; }
void js_bg_launch_paused(void) { }
int  js_bg_paused(const char *p) { (void)p; return 0; }
int  js_bg_resume_path(const char *p) { (void)p; return 0; }
int  js_bg_pause_path(const char *p) { (void)p; return 0; }
int  js_bg_free_slots(void) { return 0; }
void js_bg_request_exit(void) { }
void js_bg_hide_path(const char *p) { (void)p; }
void js_bg_exit_path(const char *p) { (void)p; }
int  js_bg_exit_requested(void) { return 0; }
int  js_bg_foreground(void) { return JS_BG_SLOT_NONE; }
const char *js_bg_foreground_path(void) { return NULL; }
const char *js_bg_foreground_name(void) { return NULL; }
int  js_bg_find(const char *p) { (void)p; return JS_BG_SLOT_NONE; }
js_bg_state_t js_bg_state(int slot) { (void)slot; return JS_BG_FREE; }
int  js_bg_count(void) { return 0; }
int  js_bg_current(void) { return JS_BG_SLOT_NONE; }
int  js_bg_owner_foreground(void) { return 0; }
int  js_bg_slot_sounding(int slot) { (void)slot; return 0; }
int  js_bg_background_sounding(void) { return 0; }
int  js_bg_focus(void) { return 1; }
void js_bg_pump(uint32_t now_ms) { (void)now_ms; }
int  js_bg_register_frame(jerry_value_t fn, uint32_t period_ms)
{ (void)fn; (void)period_ms; return -1; }
int  js_bg_register_show(jerry_value_t fn) { (void)fn; return -1; }
int  js_bg_register_hide(jerry_value_t fn) { (void)fn; return -1; }
int  js_bg_register_encoder(jerry_value_t fn) { (void)fn; return -1; }
int  js_bg_encoder_event(const char *t, int32_t d, uint32_t ms)
{ (void)t; (void)d; (void)ms; return 0; }
int  js_bg_set_state(const char *s) { (void)s; return -1; }
const char *js_bg_resume(void) { return ""; }

#endif /* CONFIG_LVGL && CONFIG_JS */
