/**
 * @file js_hal.h
 * Minimal board abstraction used by the JerryScript port layer.
 *
 * The engine port (jerry_port.c) and the wsnOS JavaScript bindings
 * (js_bindings.c) never call platform APIs directly: everything goes through
 * this table or through wsnOS generic interfaces.  On the PC simulator the
 * table is implemented entirely on top of wsnOS services
 * (port/wsn_services.h) and the kernel heap:
 *
 *   port/js/js_hal_pc.c            PC implementation (wsnOS services only)
 *   port/js/js_hal_mcu_example.c   bare-metal template (not compiled)
 *
 * File access is deliberately not a HAL entry: scripts are loaded with the
 * wsnOS filesystem API (fs_*(), port/fs) in js_app.c / jerry_port.c.
 *
 * Only one implementation may be linked at a time; it provides
 * js_hal_get().
 */

#ifndef JS_HAL_H_
#define JS_HAL_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct js_hal_s
{
    /** Write a byte buffer to the system console. Must not append anything;
     *  callers include their own line endings. The PC implementation calls
     *  wsn_console_write() (port/wsn_services.h). */
    void (*write)(const char *data, size_t len);

    /** Sleep for at least @p ms milliseconds, yielding the CPU
     *  (wsn_sleep(MSEC2TICKS(ms))). */
    void (*sleep_ms)(uint32_t ms);

    /** Monotonic milliseconds since boot: wsn_get_msec(). Used by
     *  `os.uptime()` and by the script timeout watchdog. May wrap at 2^32.
     *
     *  IMPORTANT: it must keep advancing while a script spins without
     *  calling os.sleep(), otherwise the watchdog can never fire. On an MCU
     *  the SysTick interrupt guarantees that; on the cooperative Windows
     *  simulator the BSP implements wsn_get_msec() from the wall clock. */
    uint32_t (*uptime_ms)(void);

    /** Wall-clock time, milliseconds since the Unix epoch (UTC), for the
     *  JavaScript Date object: wsn_get_unix_msec() (port/wsn_services.h).
     *  The BSP returns 0 when the target has no RTC. */
    double (*unix_time_ms)(void);

    /** Local time zone offset (minutes east of UTC): BSP-provided
     *  wsn_get_tz_offset_min(). Return 0 when unknown. */
    int32_t (*local_tza_min)(double unix_ms);

    /** Heap used by the port layer for temporary buffers (values printed by
     *  console.log, path names): wsn_mem_alloc()/wsn_mem_free(), the same
     *  pool as LVGL and the filesystem. The engine itself has its own fixed
     *  heap (JERRY_GLOBAL_HEAP_SIZE). */
    void *(*mem_alloc)(size_t size);
    void (*mem_free)(void *ptr);
} js_hal_t;

/** Return the active HAL implementation. Never NULL. */
const js_hal_t *js_hal_get(void);

#ifdef __cplusplus
}
#endif

#endif /* JS_HAL_H_ */
