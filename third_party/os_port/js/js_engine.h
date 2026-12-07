/**
 * @file js_engine.h
 * Small wrapper around JerryScript: one engine instance per process, several
 * scripts alive at once in it (see js_background_service.h).
 *
 * Usage (inside a wsnOS task):
 *
 *   js_engine_init();
 *   js_engine_run(source, strlen(source), 5000);  // 5 s watchdog
 *   js_engine_deinit();
 *
 * The engine is not thread-safe: call it from a single task.  `os.sleep()`
 * inside a legacy script yields the CPU to the rest of the RTOS through the
 * HAL.  Frame-driven applications never sleep - the background service calls
 * their frame callbacks from the shell loop / the JS tick.
 *
 * Engine lifetime is reference counted: a watch-face run and the resident
 * background applications each hold a reference, so a face stopping does not
 * tear the engine (and the applications living in it) down.
 *
 * Watchdog: every entry point pushes a record on a small stack (deadline,
 * timeout, target context), so a nested call made from inside another script
 * (background frame called from a face's os.sleep) never disarms or misfires
 * the outer script's watchdog.
 */

#ifndef JS_ENGINE_H_
#define JS_ENGINE_H_

#include <stddef.h>
#include <stdint.h>

#include "jerryscript.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Context ids used by the watchdog / stop requests. */
#define JS_ENGINE_CTX_LEGACY  (-1)  /**< top-level scripts (demos, one-shots) */
#define JS_ENGINE_CTX_HOST    (-2)  /**< no script context entered */

/** Script identity used by the bindings (owner of widgets, audio claims, ...):
 *  every binding keeps one small record per owner.  Owner 0 is the system
 *  context (watch faces, the shell, stand-alone demos), 1..N are the
 *  applications of the background service. */
#define JS_ENGINE_OWNER_SYSTEM  0
#define JS_ENGINE_OWNER_MAX     8

/** Create the engine and register the wsnOS bindings.  Reference counted:
 *  the first call initializes, later calls only bump the count.
 *  @return 0 on success, -1 on failure. */
int js_engine_init(void);

/** Parse and run a UTF-8 script synchronously (top-level script semantics).
 *
 *  @param source     JavaScript source, need not be NUL-terminated.
 *  @param length     Source length in bytes.
 *  @param timeout_ms Watchdog: abort the script after this many
 *                    milliseconds; 0 disables the watchdog.
 *  @return 0 if the script ran to completion, 1 if it was stopped with
 *          js_engine_request_stop(), -1 on parse/runtime error or timeout
 *          (the error is printed through the HAL). */
int js_engine_run(const char *source, size_t length, uint32_t timeout_ms);

/** Parse a script as the body of a function (empty argument list).
 *
 *  The result is a function object; calling it evaluates the script in a
 *  fresh function scope, so two applications can use the same `var` names
 *  without colliding.  Line numbers in error messages are unchanged.
 *  Free the value with jerry_value_free() when done (the closures the script
 *  created keep the bytecode alive on their own).
 *
 *  @return the function, or an exception value. */
jerry_value_t js_engine_parse_function(const char *source, size_t length,
                                       const char *source_name);

/** Call a JavaScript function with no arguments and no `this`, nested-safe.
 *
 *  Arms the watchdog for @p timeout_ms and tags the run with @p ctx so a stop
 *  request aimed at another script cannot abort this one.  Exceptions are
 *  printed through the HAL and reported as -1 (a stop request gives 1).
 *
 *  @return 0 on success, 1 when stopped, -1 on error/timeout. */
int js_engine_call_function(jerry_value_t function, uint32_t timeout_ms,
                            int ctx);

/** 上一次 js_engine_call_function*() 的返回值如果是布尔值，写进 @p out
 *  并返回 1；否则返回 0（调用方据此判断脚本有没有表态 —— 例如触摸
 *  事件回调返回 true = 交还系统，false = 已消费）。 */
int js_engine_last_bool(int *out);

/** Same, passing @p argc arguments (the background service hands a frame its
 *  elapsed milliseconds).  @return 0 on success, 1 when stopped, -1 on
 *  error/timeout. */
int js_engine_call_function_args(jerry_value_t function,
                                 const jerry_value_t *args, uint32_t argc,
                                 uint32_t timeout_ms, int ctx);

/** Ask the running script to stop.
 *
 *  Targets the outermost run on the watchdog stack (a face script, a legacy
 *  demo).  Frame-driven applications are stopped by the service, not by
 *  aborting the VM.  A request made while no script runs is applied to the
 *  next js_engine_run(). */
void js_engine_request_stop(void);

/** Ask the script running for context @p ctx to stop. */
void js_engine_request_stop_ctx(int ctx);

/** @return non-zero when a stop was requested for context @p ctx. */
int js_engine_stop_requested_ctx(int ctx);

/** @return the owner of the script executing right now (see
 *          JS_ENGINE_OWNER_SYSTEM).  Bindings use it to pick the record they
 *          read and write, so two applications in one engine never touch each
 *          other's widgets or handles. */
int js_engine_owner(void);

/** Execute @p fn (and anything it calls) as owner @p owner.  The event
 *  trampolines use it to re-enter the application a widget belongs to; pair
 *  every call with js_engine_leave(). */
void js_engine_enter(int owner);
void js_engine_leave(void);

/** Re-arm the watchdog deadline (current time + the timeout of the current
 *  run). Bindings call this after any operation that yields the CPU -
 *  os.sleep(), lv.update() - so event-loop style scripts can run
 *  indefinitely while still being stopped if they start spinning.
 *  No effect when the watchdog is disabled (timeout_ms == 0). */
void js_engine_kick(void);

/** Drop one reference; the last one destroys the engine and its heap. */
void js_engine_deinit(void);

/** @return non-zero while the engine is up. */
int js_engine_up(void);

#ifdef __cplusplus
}
#endif

#endif /* JS_ENGINE_H_ */
