/**
 * @file js_bindings.h
 * JavaScript objects exposed to scripts by wsnOS.
 *
 *   console.log(...args)   print values to the console
 *   os.uptime()            milliseconds since boot
 *   os.sleep(ms)           sleep, yielding the CPU to other wsnOS tasks
 *   os.engine()            engine name/version string
 */

#ifndef JS_BINDINGS_H_
#define JS_BINDINGS_H_

#include "jerryscript.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Register console/os (and `lv` when LVGL is up) on the current global
 *  object.  Must be called after jerry_init().
 *  @return 0 on success, -1 on failure. */
int js_bindings_init(void);

/** Release JS values held by the bindings; call before jerry_cleanup(). */
void js_bindings_deinit(void);

/** Convert any JS value to a string and write it through the HAL.
 *  Used by console.log and by the engine's exception reporter. */
void js_bindings_print_value(jerry_value_t value);

/** Run @p cb every time a script calls os.sleep() - the only place where the
 *  VM gives the host CPU back.  The mini-program host uses it to keep a
 *  hidden app's looping track fed while another app's UI loop is running
 *  (the main loop is blocked inside the script until it exits).  Pass NULL
 *  to remove it. */
void js_bindings_set_tick_cb(void (*cb)(void));

#ifdef __cplusplus
}
#endif

#endif /* JS_BINDINGS_H_ */
