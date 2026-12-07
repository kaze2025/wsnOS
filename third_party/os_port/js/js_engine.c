/**
 * @file js_engine.c
 * JerryScript lifecycle and script execution with a wall-clock watchdog.
 *
 * The watchdog uses jerry_halt_handler(): with JERRY_VM_HALT=1 the engine
 * calls the handler every N VM ticks (backward branches).  The handler
 * compares the HAL uptime against the deadline, so a script that spins
 * forever is stopped from inside the VM and reported as an exception.
 * The HAL clock must keep moving while the script does not yield (wall
 * clock on the cooperative PC simulator, SysTick counter on an MCU).
 *
 * VM ticks are byte-code steps, not milliseconds; the interval only bounds
 * how often the (cheap) clock check runs.
 *
 * Nested runs: the background service calls an application's frame function
 * from inside another script's os.sleep().  Every entry point therefore
 * pushes its own watchdog record (deadline, timeout, context id) on a small
 * stack, and a stop request is tagged with the context it is aimed at, so
 * the inner call can neither disarm the outer deadline nor abort the wrong
 * script.
 */

#include "js_engine.h"
#include "js_bindings.h"
#include "js_hal.h"
#include "jerryscript.h"

#include <stdbool.h>
#include <string.h>

#define JS_HALT_INTERVAL   1000u   /* VM ticks between watchdog checks */
#define JS_WD_DEPTH           8    /* nested runs: frame in sleep, ... */
#define JS_OWNER_DEPTH      (JS_WD_DEPTH + 4)  /* runs + event trampolines */

/* One entry per active run.  ctx -1 (legacy) maps to bit 0, ctx 0 to bit 1. */
typedef struct
{
    uint32_t deadline_ms;          /* 0 = watchdog disarmed for this run */
    uint32_t timeout_ms;           /* window used by js_engine_kick() */
    int      ctx;
    bool     timed_out;
} js_wd_t;

static js_wd_t       g_wd[JS_WD_DEPTH];
static int           g_wd_depth;

/* Return value of the last js_engine_call_function*(): the LVGL event
 * dispatcher needs the script's verdict on a touch (true = hand it back to
 * the system, false = consumed), not just success / error.  Only a boolean
 * is remembered. */
static int           g_last_bool;
static int           g_last_bool_valid;

/* Which script the bindings should act for.  A run pushes its context, the
 * event trampolines push the owner a widget belongs to.  Owner 0 (the system)
 * is what the shell sees when no script is running. */
static int           g_owner[JS_OWNER_DEPTH];
static int           g_owner_depth;
static uint32_t      g_stop_mask;      /* bit per (ctx + 1) */
static bool          g_stop_pending;   /* asked for while no run was active */
static int           g_engine_refs;    /* init / deinit pairs */
static bool          g_engine_up;
static jerry_value_t g_timeout_error;  /* reused while the VM unwinds */
static jerry_value_t g_stop_error;     /* same, for the stop request */

static unsigned ctx_bit(int ctx)
{
    int bit = ctx + 1;

    if (bit < 0 || bit > 31)
    {
        bit = 0;
    }
    return 1u << bit;
}

static js_wd_t *wd_top(void)
{
    return &g_wd[g_wd_depth - 1];
}

int js_engine_owner(void)
{
    return (g_owner_depth > 0) ? g_owner[g_owner_depth - 1]
                               : JS_ENGINE_OWNER_SYSTEM;
}

void js_engine_enter(int owner)
{
    if (owner < 0 || owner >= JS_ENGINE_OWNER_MAX)
    {
        owner = JS_ENGINE_OWNER_SYSTEM;
    }
    if (g_owner_depth < JS_OWNER_DEPTH)
    {
        g_owner[g_owner_depth++] = owner;
    }
}

void js_engine_leave(void)
{
    if (g_owner_depth > 0)
    {
        g_owner_depth--;
    }
}

static void wd_push(int ctx, uint32_t timeout_ms)
{
    js_wd_t *w;

    if (g_wd_depth >= JS_WD_DEPTH)
    {
        /* Deeper than the design allows: run without a watchdog entry
         * rather than corrupt the stack. */
        return;
    }
    w = &g_wd[g_wd_depth++];
    w->timeout_ms  = timeout_ms;
    w->deadline_ms = (timeout_ms > 0)
                         ? (js_hal_get()->uptime_ms() + timeout_ms) : 0;
    w->ctx         = ctx;
    w->timed_out   = false;

    /* A run is also the identity the bindings see: a legacy top-level script
     * is the system context, a frame called for slot n is application n. */
    js_engine_enter(ctx < 0 ? JS_ENGINE_OWNER_SYSTEM : ctx);

    if (g_stop_pending)
    {
        g_stop_mask   |= ctx_bit(ctx);
        g_stop_pending = false;
    }
}

static void wd_pop(void)
{
    if (g_wd_depth <= 0)
    {
        return;
    }
    js_engine_leave();
    g_stop_mask &= ~ctx_bit(g_wd[g_wd_depth - 1].ctx);
    g_wd_depth--;
}

/*----------------------------------------------------------------------------
 * Watchdog
 *--------------------------------------------------------------------------*/
static jerry_value_t js_halt_cb(void *user_p)
{
    const js_hal_t *hal = js_hal_get();
    js_wd_t        *w;

    (void)user_p;

    if (g_wd_depth <= 0)
    {
        return jerry_undefined();
    }
    w = wd_top();

    if ((g_stop_mask & ctx_bit(w->ctx)) != 0)
    {
        /* The engine may call the handler repeatedly while it aborts; the
         * API requires the same non-undefined result each time. */
        return jerry_value_copy(g_stop_error);
    }

    if (w->timed_out)
    {
        return jerry_value_copy(g_timeout_error);
    }

    if (w->deadline_ms != 0)
    {
        uint32_t now = hal->uptime_ms();

        /* Unsigned arithmetic: valid across a 2^32 ms wrap. */
        if ((int32_t)(now - w->deadline_ms) >= 0)
        {
            static const char msg[] = "\r\n[js] watchdog: script timed out\r\n";

            w->timed_out = true;
            hal->write(msg, sizeof(msg) - 1);
            return jerry_value_copy(g_timeout_error);
        }
    }

    return jerry_undefined();
}

/*----------------------------------------------------------------------------
 * Error reporting
 *--------------------------------------------------------------------------*/
static void print_prefixed(const char *prefix, jerry_value_t value)
{
    const js_hal_t *hal = js_hal_get();
    jerry_value_t plain;

    /* The value carries the exception flag; toString() on it would just
     * return another exception, so unwrap it first. */
    plain = jerry_value_is_exception(value) ? jerry_exception_value(value, false)
                                            : jerry_value_copy(value);

    hal->write(prefix, strlen(prefix));
    js_bindings_print_value(plain);
    hal->write("\r\n", 2);
    jerry_value_free(plain);
}

static void print_backtrace(void)
{
    const js_hal_t *hal = js_hal_get();
    jerry_value_t trace = jerry_backtrace(8);
    jerry_length_t length;
    jerry_length_t i;

    if (jerry_value_is_exception(trace))
    {
        jerry_value_free(trace);
        return;
    }

    length = jerry_array_length(trace);
    for (i = 0; i < length; i++)
    {
        jerry_value_t frame = jerry_object_get_index(trace, (uint32_t)i);

        hal->write("    at ", 7);
        js_bindings_print_value(frame);
        hal->write("\r\n", 2);
        jerry_value_free(frame);
    }
    jerry_value_free(trace);
}

/* Interpret a call result: print the error, map a stop request to rc 1. */
static int finish_result(jerry_value_t result, int ctx)
{
    int rc = 0;

    if (jerry_value_is_exception(result))
    {
        if ((g_stop_mask & ctx_bit(ctx)) != 0)
        {
            rc = 1;             /* asked to stop: not an error */
        }
        else
        {
            print_prefixed("[js] uncaught exception: ", result);
            print_backtrace();
            rc = -1;
        }
    }
    jerry_value_free(result);
    return rc;
}

static void drain_jobs(void)
{
    jerry_value_t result = jerry_run_jobs();

    if (!jerry_value_is_exception(result))
    {
        jerry_value_free(result);
        return;
    }
    print_prefixed("[js] uncaught exception: ", result);
    print_backtrace();
    jerry_value_free(result);
}

/*----------------------------------------------------------------------------
 * Public API
 *--------------------------------------------------------------------------*/
int js_engine_init(void)
{
    if (g_engine_refs++ > 0)
    {
        return 0;
    }

    jerry_init(JERRY_INIT_EMPTY);

    g_wd_depth     = 0;
    g_owner_depth  = 0;
    g_stop_mask    = 0;
    g_stop_pending = false;

    /* Build the abort values once, the engine owns every copy it receives. */
    g_timeout_error = jerry_throw_sz(JERRY_ERROR_TYPE,
                                     "script execution timed out");
    g_stop_error    = jerry_throw_sz(JERRY_ERROR_TYPE, "script stopped");

    jerry_halt_handler(JS_HALT_INTERVAL, js_halt_cb, NULL);

    if (js_bindings_init() != 0)
    {
        jerry_value_free(g_timeout_error);
        jerry_value_free(g_stop_error);
        jerry_cleanup();
        g_engine_refs = 0;
        return -1;
    }

    g_engine_up = true;
    return 0;
}

int js_engine_up(void)
{
    return g_engine_up ? 1 : 0;
}

int js_engine_run(const char *source, size_t length, uint32_t timeout_ms)
{
    jerry_value_t parsed;
    jerry_value_t result;
    int rc;

    if (source == NULL)
    {
        return -1;
    }

    wd_push(JS_ENGINE_CTX_LEGACY, timeout_ms);

    parsed = jerry_parse((const jerry_char_t *)source, length, NULL);
    if (jerry_value_is_exception(parsed))
    {
        print_prefixed("[js] syntax error: ", parsed);
        jerry_value_free(parsed);
        wd_pop();
        return -1;
    }

    result = jerry_run(parsed);
    jerry_value_free(parsed);

    rc = finish_result(result, JS_ENGINE_CTX_LEGACY);
    if (rc == 0)
    {
        drain_jobs();
    }
    wd_pop();
    return rc;
}

jerry_value_t js_engine_parse_function(const char *source, size_t length,
                                       const char *source_name)
{
    jerry_parse_options_t opts;
    jerry_value_t        arg_list;
    jerry_value_t        name;
    jerry_value_t        res;

    memset(&opts, 0, sizeof(opts));
    arg_list = jerry_string_sz("");
    name     = jerry_string_sz(source_name != NULL ? source_name : "script");

    opts.options       = JERRY_PARSE_HAS_ARGUMENT_LIST |
                         JERRY_PARSE_HAS_SOURCE_NAME;
    opts.argument_list = arg_list;
    opts.source_name   = name;

    res = jerry_parse((const jerry_char_t *)source, length, &opts);

    jerry_value_free(arg_list);
    jerry_value_free(name);
    return res;
}

int js_engine_last_bool(int *out)
{
    if (!g_last_bool_valid)
    {
        return 0;
    }
    if (out != NULL)
    {
        *out = g_last_bool;
    }
    return 1;
}

int js_engine_call_function(jerry_value_t function, uint32_t timeout_ms,
                            int ctx)
{
    return js_engine_call_function_args(function, NULL, 0, timeout_ms, ctx);
}

int js_engine_call_function_args(jerry_value_t function,
                                 const jerry_value_t *args, uint32_t argc,
                                 uint32_t timeout_ms, int ctx)
{
    jerry_value_t result;
    int outer;
    int rc;

    if (!jerry_value_is_function(function))
    {
        return -1;
    }

    outer = (g_wd_depth == 0);
    wd_push(ctx, timeout_ms);

    result = jerry_call(function, jerry_undefined(),
                        (const jerry_value_t *)args, (jerry_length_t)argc);

    g_last_bool_valid = jerry_value_is_boolean(result) ? 1 : 0;
    if (g_last_bool_valid)
    {
        g_last_bool = jerry_value_is_true(result) ? 1 : 0;
    }

    rc = finish_result(result, ctx);
    if (rc == 0 && outer)
    {
        drain_jobs();
    }
    wd_pop();
    return rc;
}

void js_engine_kick(void)
{
    if (g_wd_depth > 0 && wd_top()->timeout_ms != 0)
    {
        wd_top()->deadline_ms = js_hal_get()->uptime_ms() + wd_top()->timeout_ms;
    }
}

void js_engine_request_stop(void)
{
    int ctx = JS_ENGINE_CTX_LEGACY;

    if (g_wd_depth > 0)
    {
        ctx = g_wd[0].ctx;          /* outermost run */
    }
    else
    {
        g_stop_pending = true;
    }
    g_stop_mask |= ctx_bit(ctx);

    if (!g_engine_up)
    {
        return;
    }

    /* The halt handler is called once every JS_HALT_INTERVAL *backward
     * branches* (JERRY_VM_HALT), so a UI loop that sleeps 33..100 ms per turn
     * would take tens of seconds to notice a plain flag - far too slow for
     * 返回 / 隐藏后台.  Re-registering resets the counter to the new interval,
     * so the next branch through the loop throws the stop exception.
     * (JerryScript only allocates here; calling it from inside a binding while
     * the VM runs is safe.) */
    jerry_halt_handler(1, js_halt_cb, NULL);
}

void js_engine_request_stop_ctx(int ctx)
{
    g_stop_mask |= ctx_bit(ctx);

    if (!g_engine_up)
    {
        return;
    }
    jerry_halt_handler(1, js_halt_cb, NULL);
}

int js_engine_stop_requested_ctx(int ctx)
{
    return (g_stop_mask & ctx_bit(ctx)) != 0;
}

void js_engine_deinit(void)
{
    if (g_engine_refs <= 0)
    {
        return;
    }
    if (--g_engine_refs > 0)
    {
        return;
    }

    g_engine_up = false;
    js_bindings_deinit();
    jerry_value_free(g_timeout_error);
    jerry_value_free(g_stop_error);
    jerry_cleanup();
}
