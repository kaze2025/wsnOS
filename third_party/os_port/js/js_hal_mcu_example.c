/**
 * @file js_hal_mcu_example.c
 * Bare-metal HAL template - NOT part of the PC build.
 *
 * To port the JavaScript engine to an MCU:
 *
 *   1. Copy this file to your board port (e.g. port/bsp_stm32/js_hal_stm32.c),
 *      remove it from the PC build and stop compiling js_hal_pc.c.
 *   2. Rebuild the engine for the MCU with a fixed heap instead of libc:
 *        -DJERRY_SYSTEM_ALLOCATOR=0
 *        -DJERRY_GLOBAL_HEAP_SIZE=<KB>     (64..512 typical)
 *        -DJERRY_MODULE_SYSTEM=0
 *        -DJERRY_VM_HALT=1
 *        -DJERRY_NDEBUG=1
 *      With JERRY_SYSTEM_ALLOCATOR=0 the engine uses its own heap; mem_alloc
 *      below then only serves the port layer's temporary buffers.
 *   3. Make sure the JS task stack is large enough for the parser (several
 *      KB; recursion depth matters) and that wsn_mem_alloc/CONFIG_MEM_SIZE
 *      or your own pool is big enough for the engine heap.
 *   4. Flash cost: the engine is roughly 150-200 KB of code with default
 *      builtins. Trim JERRY_BUILTIN_* macros if that does not fit.
 *
 * Like the PC implementation, this template calls wsnOS interfaces only:
 * the board-specific console/RTC/time-zone details belong to the BSP
 * (port/bsp_*/), not to the JavaScript layer.  Script files are loaded via
 * the wsnOS filesystem API (fs_*) in js_app.c / jerry_port.c; a board
 * enables CONFIG_FS and links a FatFs backend (see
 * port/fs/fs_backend_fatfs_example.c).
 */

#include "js_hal.h"
#include "wsn_api.h"
#include "wsn_services.h"

static void mcu_write(const char *data, size_t len)
{
    wsn_console_write(data, (WSN_U32)len);
}

static void mcu_sleep_ms(uint32_t ms)
{
    uint32_t ticks = MSEC2TICKS(ms > 0 ? ms : 1);

    if (ticks == 0)
    {
        ticks = 1;
    }
    wsn_sleep(ticks);   /* yields to the scheduler */
}

static uint32_t mcu_uptime_ms(void)
{
    /* Same API as on the PC: wsn_get_msec(). On bare metal the SysTick
     * interrupt keeps wsn_tick_count moving even while a task spins, so the
     * script watchdog still fires. If your port stops SysTick for some
     * reason, make wsn_get_msec() read a free-running hardware timer. */
    return (uint32_t)wsn_get_msec();
}

static double mcu_unix_time_ms(void)
{
    /* The BSP implements wsn_get_unix_msec() from its RTC; returning 0
     * (Unix epoch) when there is no RTC is correct. */
    return wsn_get_unix_msec();
}

static int32_t mcu_local_tza_min(double unix_ms)
{
    (void)unix_ms;
    return wsn_get_tz_offset_min();
}

static void *mcu_alloc(size_t size)
{
    if (size > (size_t)0x7FFFFFF0u)
    {
        return NULL;
    }
    return wsn_mem_alloc((WSN_U32)(size > 0 ? size : 1));
}

static void mcu_free(void *ptr)
{
    WSN_U8 *p = (WSN_U8 *)ptr;

    if (p != NULL)
    {
        wsn_mem_free(&p);
    }
}

static const js_hal_t g_mcu_hal =
{
    mcu_write,
    mcu_sleep_ms,
    mcu_uptime_ms,
    mcu_unix_time_ms,
    mcu_local_tza_min,
    mcu_alloc,
    mcu_free
};

const js_hal_t *js_hal_get(void)
{
    return &g_mcu_hal;
}
