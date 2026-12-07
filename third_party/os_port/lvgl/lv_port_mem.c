/**
 * @file lv_port_mem.c
 * LVGL custom allocator backed by the wsnOS kernel heap.
 *
 * lv_conf.h selects LV_USE_STDLIB_MALLOC = LV_STDLIB_CUSTOM, so LVGL calls
 * the five hooks implemented here instead of libc.  Every LVGL allocation
 * therefore comes out of the same pool the RTOS hands to os_mem_init()
 * (wsn_mem_alloc/wsn_mem_free, sized by CONFIG_MEM_SIZE), exactly like it
 * would on a real board.  Nothing in the GUI path touches malloc().
 *
 * Layout of one block:
 *
 *     wsn_mem_alloc() --> [ MEM_BLOCK header (24 B, belongs to the kernel) ]
 *                         [ padding ] [ lv_port_mem_hdr_t ] [ <-- returned ]
 *                                     [ requested bytes            ]
 *
 * The extra header keeps two things the kernel API does not provide:
 *   - the raw pointer wsn_mem_free() needs (it takes WSN_U8 **),
 *   - the old size, which makes realloc a plain alloc + memcpy + free.
 * The user pointer is rounded up to 16 bytes, enough for LVGL's draw
 * buffers (4-byte pixels plus SIMD-friendly alignment).
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "lv_port.h"
#include "wsn_api.h"

#if (CONFIG_MEM_MANAGE == 0)
#  error "wsnOS LVGL port: LV_USE_STDLIB_MALLOC=LV_STDLIB_CUSTOM needs CONFIG_MEM_MANAGE"
#endif

#include <string.h>

#define LV_PORT_MEM_ALIGN   16u

typedef struct
{
    WSN_U8 *base;   /**< block as returned by wsn_mem_alloc()          */
    WSN_U32 size;   /**< bytes requested by LVGL (not the padded total) */
} lv_port_mem_hdr_t;

/* Statistics for lv_mem_monitor(). The kernel's free list does not expose
 * its counters, so free space is reported relative to the whole pool. */
static size_t g_used_size;
static size_t g_peak_size;
static size_t g_used_cnt;

static void *lv_port_alloc(size_t size)
{
    lv_port_mem_hdr_t *hdr;
    WSN_ADDR addr;
    WSN_U8  *raw;
    size_t   total;

    if (size == 0)
    {
        size = 1;
    }
    /* wsn_mem_alloc() takes a 32-bit size; refuse anything that cannot be
     * represented (also keeps the size arithmetic below from overflowing). */
    if (size > (size_t)0x7FFFFFF0u)
    {
        return WSN_NULL;
    }

    total = size + sizeof(lv_port_mem_hdr_t) + LV_PORT_MEM_ALIGN;
    raw = wsn_mem_alloc((WSN_U32)total);
    if (raw == WSN_NULL)
    {
        return WSN_NULL;
    }

    addr = (WSN_ADDR)raw + sizeof(lv_port_mem_hdr_t);
    addr = (addr + (LV_PORT_MEM_ALIGN - 1)) & ~((WSN_ADDR)LV_PORT_MEM_ALIGN - 1);

    hdr = (lv_port_mem_hdr_t *)(addr - sizeof(lv_port_mem_hdr_t));
    hdr->base = raw;
    hdr->size = (WSN_U32)size;

    g_used_size += size;
    g_used_cnt++;
    if (g_used_size > g_peak_size)
    {
        g_peak_size = g_used_size;
    }

    return (void *)addr;
}

static void lv_port_release(void *p)
{
    lv_port_mem_hdr_t *hdr;

    if (p == NULL)
    {
        return;
    }
    hdr = (lv_port_mem_hdr_t *)((WSN_U8 *)p - sizeof(lv_port_mem_hdr_t));

    if (g_used_size >= hdr->size)
    {
        g_used_size -= hdr->size;
    }
    else
    {
        g_used_size = 0;
    }
    if (g_used_cnt > 0)
    {
        g_used_cnt--;
    }

    wsn_mem_free(&hdr->base);   /* also sets base to WSN_NULL */
}

/*----------------------------------------------------------------------------
 * LVGL hooks (LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM)
 *
 * In CUSTOM mode LVGL expects the application to supply the whole mem core,
 * including lv_mem_init()/lv_mem_deinit() (lv_init()/lv_deinit() call them).
 * The pool itself is owned by the kernel, so there is nothing to set up or
 * tear down here.
 *--------------------------------------------------------------------------*/
void lv_mem_init(void)
{
}

void lv_mem_deinit(void)
{
}

void *lv_malloc_core(size_t size)
{
    return lv_port_alloc(size);
}

void *lv_realloc_core(void *p, size_t new_size)
{
    lv_port_mem_hdr_t *hdr;
    size_t old_size;
    void  *fresh;

    if (p == NULL)
    {
        return lv_port_alloc(new_size);
    }

    fresh = lv_port_alloc(new_size);
    if (fresh == NULL)
    {
        return NULL;
    }

    hdr = (lv_port_mem_hdr_t *)((WSN_U8 *)p - sizeof(lv_port_mem_hdr_t));
    old_size = hdr->size;
    memcpy(fresh, p, old_size < new_size ? old_size : new_size);

    lv_port_release(p);
    return fresh;
}

void lv_free_core(void *p)
{
    lv_port_release(p);
}

void lv_mem_monitor_core(lv_mem_monitor_t *mon_p)
{
    size_t total = (size_t)CONFIG_MEM_SIZE;

    /* Only the pool total and our own bookkeeping are known here. The
     * kernel heap has no public "free bytes" query, so free_size is the
     * part of CONFIG_MEM_SIZE nobody has asked LVGL for (an upper bound:
     * the JS HAL and FS backend share the same pool). */
    mon_p->total_size    = total;
    mon_p->free_size     = (g_used_size < total) ? (total - g_used_size) : 0;
    mon_p->free_biggest_size = mon_p->free_size;
    mon_p->used_cnt      = g_used_cnt;
    mon_p->max_used      = g_peak_size;
    mon_p->used_pct      = (uint8_t)((g_used_size * 100u) / total);
    mon_p->frag_pct      = 0;
}

lv_result_t lv_mem_test_core(void)
{
    /* Allocate/free a small block through the kernel heap. wsn_mem_alloc()
     * returns NULL when the pool is exhausted, which is the only failure
     * this test can detect. */
    void *p = lv_port_alloc(32);

    if (p == NULL)
    {
        return LV_RESULT_INVALID;
    }
    lv_port_release(p);
    return LV_RESULT_OK;
}

#endif /* CONFIG_LVGL */
