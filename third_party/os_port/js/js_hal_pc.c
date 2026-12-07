/**
 * @file js_hal_pc.c
 * HAL implementation for the PC simulator.
 *
 * This file is deliberately a thin adapter over wsnOS interfaces only:
 *
 *   console    wsn_console_write()            (BSP: host stdout)
 *   time       wsn_get_msec()                 kernel clock
 *              wsn_get_unix_msec()            (BSP: host wall clock / RTC)
 *              wsn_get_tz_offset_min()        (BSP: host time zone)
 *   sleep      wsn_sleep(MSEC2TICKS(ms))      scheduler yield
 *   memory     wsn_mem_alloc() / wsn_mem_free()  kernel heap
 *
 * There is no <windows.h>, <stdio.h>, <time.h> or libc malloc here, and no
 * file I/O: scripts are loaded through the wsnOS filesystem API (fs_*) in
 * js_app.c / jerry_port.c, whose PC backend is port/fs/fs_backend_pc.c.
 */

#include "js_hal.h"
#include "wsn_api.h"
#include "wsn_services.h"

/*----------------------------------------------------------------------------
 * console
 *--------------------------------------------------------------------------*/
static void pc_write(const char *data, size_t len)
{
    if (data == NULL || len == 0)
    {
        return;
    }
    wsn_console_write(data, (WSN_U32)len);
}

/*----------------------------------------------------------------------------
 * time
 *--------------------------------------------------------------------------*/
/* The port uses the RTOS clock everywhere: wsn_get_msec().  The Windows BSP
 * derives it from the wall clock (the simulator is cooperative, so the tick
 * count alone freezes while a script spins), which keeps the script watchdog
 * working without a PC-only clock in the HAL. */
static uint32_t pc_uptime_ms(void)
{
    return (uint32_t)wsn_get_msec();
}

static void pc_sleep_ms(uint32_t ms)
{
    uint32_t ticks;

    if (ms == 0)
    {
        return;
    }
    ticks = MSEC2TICKS(ms);
    if (ticks == 0)
    {
        ticks = 1;   /* never pass 0 to wsn_sleep() */
    }
    wsn_sleep(ticks);
}

static double pc_unix_time_ms(void)
{
    return wsn_get_unix_msec();
}

static int32_t pc_local_tza_min(double unix_ms)
{
    (void)unix_ms;
    return wsn_get_tz_offset_min();
}

/*----------------------------------------------------------------------------
 * memory
 *--------------------------------------------------------------------------*/
/* Temporary buffers come from the same kernel heap as LVGL and the FS layer
 * (CONFIG_MEM_SIZE), so the PC simulator exercises the real allocator. */
static void *pc_alloc(size_t size)
{
    if (size == 0)
    {
        size = 1;
    }
    if (size > (size_t)0x7FFFFFF0u)
    {
        return NULL;    /* wsn_mem_alloc() takes a 32-bit size */
    }
    return wsn_mem_alloc((WSN_U32)size);
}

static void pc_free(void *ptr)
{
    WSN_U8 *p = (WSN_U8 *)ptr;

    if (p == NULL)
    {
        return;
    }
    wsn_mem_free(&p);   /* takes WSN_U8 ** and clears the caller's copy */
}

/*----------------------------------------------------------------------------
 * HAL table
 *--------------------------------------------------------------------------*/
static const js_hal_t g_pc_hal =
{
    pc_write,
    pc_sleep_ms,
    pc_uptime_ms,
    pc_unix_time_ms,
    pc_local_tza_min,
    pc_alloc,
    pc_free
};

const js_hal_t *js_hal_get(void)
{
    return &g_pc_hal;
}
