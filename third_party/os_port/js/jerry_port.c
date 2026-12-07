/**
 * @file jerry_port.c
 * JerryScript port API (jerryscript-port.h) on top of js_hal.
 *
 * Keeping this file free of platform APIs is what makes the engine portable:
 * console/time/memory go through js_hal.h (itself only a wsnOS adapter) and
 * source files come from the wsnOS filesystem API (fs_*), never from host
 * stdio.  Build settings used by wsnOS (see Makefile.mingw):
 *
 *   JERRY_SYSTEM_ALLOCATOR=1  -> jerry_port_context_* are never called
 *   JERRY_EXTERNAL_CONTEXT=0  -> ditto
 *   JERRY_MODULE_SYSTEM=0     -> path/source functions are only used by
 *                                jerry-ext helpers, not by the engine core
 */

#include "js_hal.h"
#include "wsn_config.h"
#include "wsn_services.h"
#include "jerryscript.h"   /* the amalgamated header also declares the port API */

#if (CONFIG_FS > 0)
#  include "fs.h"          /* script sources come from the wsnOS filesystem */
#endif

#include <stddef.h>
#include <stdio.h>
#include <string.h>

void jerry_port_init(void)
{
    /* Nothing to do: the HAL is statically initialised. */
}

void JERRY_ATTR_NORETURN jerry_port_fatal(jerry_fatal_code_t code)
{
    const js_hal_t *hal = js_hal_get();
    char msg[64];
    int n = snprintf(msg, sizeof(msg),
                     "\r\n[js] fatal engine error (%d)\r\n", (int)code);

    if (n > 0)
    {
        hal->write(msg, (size_t)n);
    }

    /* A corrupted engine heap cannot recover: terminate the simulator, or
     * let the BSP reset/halt the board (port/wsn_services.h). */
    wsn_system_exit(1);
    for (;;)
    {
        /* unreachable */
    }
}

void jerry_port_sleep(uint32_t sleep_time)
{
    js_hal_get()->sleep_ms(sleep_time);
}

void jerry_port_log(const char *message_p)
{
    if (message_p != NULL)
    {
        js_hal_get()->write(message_p, strlen(message_p));
    }
}

void jerry_port_print_buffer(const jerry_char_t *buffer_p, jerry_size_t buffer_size)
{
    if (buffer_p != NULL && buffer_size > 0)
    {
        js_hal_get()->write((const char *)buffer_p, (size_t)buffer_size);
    }
}

double jerry_port_current_time(void)
{
    return js_hal_get()->unix_time_ms();
}

int32_t jerry_port_local_tza(double unix_ms)
{
    /* The port API wants milliseconds (ECMA-262 LocalTZA), the HAL works in
     * whole minutes (what the OS time-zone APIs expose). */
    return js_hal_get()->local_tza_min(unix_ms) * 60000;
}

/*----------------------------------------------------------------------------
 * Standard input - unused by the embedded scripts.
 *--------------------------------------------------------------------------*/
jerry_char_t *jerry_port_line_read(jerry_size_t *out_size_p)
{
    if (out_size_p != NULL)
    {
        *out_size_p = 0;
    }
    return NULL;
}

void jerry_port_line_free(jerry_char_t *buffer_p)
{
    (void)buffer_p;
}

/*----------------------------------------------------------------------------
 * Filesystem - only used if JERRY_MODULE_SYSTEM / jerry-ext is enabled.
 *--------------------------------------------------------------------------*/
jerry_char_t *jerry_port_source_read(const char *file_name_p, jerry_size_t *out_size_p)
{
#if (CONFIG_FS > 0)
    char  *buffer = NULL;
    size_t length = 0;

    if (file_name_p == NULL || out_size_p == NULL)
    {
        return NULL;
    }

    /* Same volume the applications are loaded from (fs_win32/ on the PC). */
    if (!fs_is_mounted())
    {
        (void)fs_mount(NULL);
    }
    if (fs_read_file(file_name_p, &buffer, &length) != 0)
    {
        return NULL;
    }

    *out_size_p = (jerry_size_t)length;
    return (jerry_char_t *)buffer;
#else
    (void)file_name_p;
    (void)out_size_p;
    return NULL;    /* no filesystem in this build */
#endif
}

void jerry_port_source_free(jerry_char_t *buffer_p)
{
#if (CONFIG_FS > 0)
    fs_free(buffer_p);
#else
    (void)buffer_p;
#endif
}

jerry_char_t *jerry_port_path_normalize(const jerry_char_t *path_p, jerry_size_t path_size)
{
    jerry_char_t *copy;

    if (path_p == NULL)
    {
        return NULL;
    }

    /* The port must not return the input buffer. The PC build has no need to
     * resolve ".."; a NUL-terminated copy is sufficient for jerry-ext. */
    copy = (jerry_char_t *)js_hal_get()->mem_alloc((size_t)path_size + 1);
    if (copy == NULL)
    {
        return NULL;
    }

    memcpy(copy, path_p, path_size);
    copy[path_size] = '\0';
    return copy;
}

void jerry_port_path_free(jerry_char_t *path_p)
{
    js_hal_get()->mem_free(path_p);
}

jerry_size_t jerry_port_path_base(const jerry_char_t *path_p)
{
    jerry_size_t i = 0;
    jerry_size_t base = 0;

    if (path_p == NULL)
    {
        return 0;
    }

    while (path_p[i] != '\0')
    {
        if (path_p[i] == '/' || path_p[i] == '\\')
        {
            base = (jerry_size_t)(i + 1);
        }
        i++;
    }
    return base;
}

/*----------------------------------------------------------------------------
 * External context - not used (JERRY_EXTERNAL_CONTEXT=0).
 *--------------------------------------------------------------------------*/
size_t jerry_port_context_alloc(size_t context_size)
{
    return context_size;
}

struct jerry_context_t *jerry_port_context_get(void)
{
    return NULL;
}

void jerry_port_context_free(void)
{
}
