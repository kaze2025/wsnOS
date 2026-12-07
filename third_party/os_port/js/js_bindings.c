/**
 * @file js_bindings.c
 * wsnOS objects offered to JavaScript programs.
 *
 * Scripts get a deliberately small surface:
 *
 *   console.log(...)   output
 *   os.uptime()        RTOS milliseconds since boot
 *   os.sleep(ms)       sleep (yields to other wsnOS tasks)
 *   os.engine()        "JerryScript x.y.z"
 *   os.audio.*         the BDD speaker device (js_bindings_audio.c)
 *   os.video.*         the BDD video device (js_bindings_video.c)
 *
 * Add board-specific APIs here (GPIO, UART, timers, ...) following the same
 * pattern: a jerry_external_handler_t plus set_fn() registration.
 */

#include "js_bindings.h"
#include "js_hal.h"
#include "js_engine.h"
#include "js_bindings_audio.h"
#include "js_bindings_video.h"
#include "js_bindings_lvgl.h"

#include <stdio.h>

static char g_engine_version[48];

/*----------------------------------------------------------------------------
 * Helpers
 *--------------------------------------------------------------------------*/
void js_bindings_print_value(jerry_value_t value)
{
    const js_hal_t *hal = js_hal_get();
    jerry_value_t str = jerry_value_to_string(value);
    jerry_size_t size;
    char local[256];
    char *buf = local;

    if (jerry_value_is_exception(str))
    {
        /* value has no usable toString(); print a placeholder instead. */
        jerry_value_free(str);
        hal->write("[value]", 7);
        return;
    }

    size = jerry_string_size(str, JERRY_ENCODING_UTF8);
    if ((size_t)size + 1 > sizeof(local))
    {
        buf = (char *)hal->mem_alloc((size_t)size + 1);
        if (buf == NULL)
        {
            hal->write("[oom]", 5);
            jerry_value_free(str);
            return;
        }
    }

    if (size > 0)
    {
        jerry_string_to_buffer(str, JERRY_ENCODING_UTF8,
                               (jerry_char_t *)buf, size);
    }
    buf[size] = '\0';
    hal->write(buf, (size_t)size);

    if (buf != local)
    {
        hal->mem_free(buf);
    }
    jerry_value_free(str);
}

/*----------------------------------------------------------------------------
 * Sleep hook
 *--------------------------------------------------------------------------*/
static void (*g_tick_cb)(void);

void js_bindings_set_tick_cb(void (*cb)(void))
{
    g_tick_cb = cb;
}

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

/*----------------------------------------------------------------------------
 * console.log(value, ...)
 *--------------------------------------------------------------------------*/
static jerry_value_t console_log(const jerry_call_info_t *call_info_p,
                                 const jerry_value_t args_p[],
                                 const jerry_length_t args_count)
{
    const js_hal_t *hal = js_hal_get();
    jerry_length_t i;

    (void)call_info_p;

    for (i = 0; i < args_count; i++)
    {
        if (i > 0)
        {
            hal->write(" ", 1);
        }
        js_bindings_print_value(args_p[i]);
    }
    hal->write("\r\n", 2);
    return jerry_undefined();
}

/*----------------------------------------------------------------------------
 * os.uptime() -> Number
 *--------------------------------------------------------------------------*/
static jerry_value_t os_uptime(const jerry_call_info_t *call_info_p,
                               const jerry_value_t args_p[],
                               const jerry_length_t args_count)
{
    (void)call_info_p;
    (void)args_p;
    (void)args_count;

    return jerry_number((double)js_hal_get()->uptime_ms());
}

/*----------------------------------------------------------------------------
 * os.sleep(ms)
 *--------------------------------------------------------------------------*/
static jerry_value_t os_sleep(const jerry_call_info_t *call_info_p,
                              const jerry_value_t args_p[],
                              const jerry_length_t args_count)
{
    double ms;

    (void)call_info_p;

    if (args_count < 1 || !jerry_value_is_number(args_p[0]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE, "os.sleep(ms): number expected");
    }

    ms = jerry_value_as_number(args_p[0]);
    if (!(ms > 0.0))
    {
        /* Negative or NaN: nothing to wait for. */
        return jerry_undefined();
    }
    if (ms > 3600000.0)
    {
        ms = 3600000.0;   /* clamp to one hour */
    }

    js_hal_get()->sleep_ms((uint32_t)ms);

    /* The script just gave the CPU back: whoever asked for it gets a turn
     * too (a hidden app's looping track is refilled from here). */
    if (g_tick_cb != NULL)
    {
        g_tick_cb();
    }

    /* Sleeping means the script is waiting, not spinning: give it a fresh
     * watchdog window (UI loops run indefinitely this way). */
    js_engine_kick();
    return jerry_undefined();
}

/*----------------------------------------------------------------------------
 * os.engine() -> String
 *--------------------------------------------------------------------------*/
static jerry_value_t os_engine(const jerry_call_info_t *call_info_p,
                               const jerry_value_t args_p[],
                               const jerry_length_t args_count)
{
    (void)call_info_p;
    (void)args_p;
    (void)args_count;

    return jerry_string_sz(g_engine_version);
}

/*----------------------------------------------------------------------------
 * Registration
 *--------------------------------------------------------------------------*/
int js_bindings_init(void)
{
    jerry_value_t global;
    jerry_value_t console;
    jerry_value_t os;
    int ok = 1;

    snprintf(g_engine_version, sizeof(g_engine_version),
             "JerryScript %d.%d.%d",
             JERRY_API_MAJOR_VERSION,
             JERRY_API_MINOR_VERSION,
             JERRY_API_PATCH_VERSION);

    global = jerry_current_realm();

    console = jerry_object();
    ok = set_fn(console, "log", console_log) && ok;
    ok = set_prop(global, "console", console) && ok;
    jerry_value_free(console);

    os = jerry_object();
    ok = set_fn(os, "uptime", os_uptime) && ok;
    ok = set_fn(os, "sleep", os_sleep) && ok;
    ok = set_fn(os, "engine", os_engine) && ok;
    ok = set_prop(global, "os", os) && ok;
    jerry_value_free(os);

    /* os.audio lives in its own file: it is the one part of `os` that talks
     * to a BDD device instead of the kernel. */
    if (js_bindings_audio_init() != 0)
    {
        ok = 0;
    }

    /* os.video decodes into an lv.canvas() and sends its sound through the
     * speaker os.audio owns; both are looked up when a script calls it, so it
     * registers here even on builds where LVGL is not up yet. */
    if (js_bindings_video_init() != 0)
    {
        ok = 0;
    }

    jerry_value_free(global);

    /* `lv` is only registered when the demo brought LVGL up (the `jsui`
     * demo does that before the script runs). */
    if (js_bindings_lvgl_ready() && js_bindings_lvgl_init() != 0)
    {
        ok = 0;
    }

    return ok ? 0 : -1;
}

void js_bindings_deinit(void)
{
    /* Video first: it writes into canvases that js_bindings_lvgl_deinit()
     * is about to destroy, and into the speaker audio_deinit() closes. */
    js_bindings_video_deinit();
    js_bindings_audio_deinit();
    js_bindings_lvgl_deinit();
}
