/**
 * @file lv_port_display.c
 * wsnOS <-> LVGL display/input glue.
 *
 * LVGL is a third-party stack, so it only ever talks to wsnOS interfaces:
 *
 *   time      lv_tick_set_cb(wsn_get_msec), lv_delay_set_cb(wsn_sleep)
 *   memory    LV_STDLIB_CUSTOM -> port/lvgl/lv_port_mem.c -> wsn_mem_alloc
 *   display   /vbus/lcd   (bdd/bdd_lcd/, bdd_lcd_*())
 *   input     /vbus/touch (bdd/bdd_touch/, bdd_touch_*())
 *   tasking   the LVGL loop runs in a wsnOS task; the LCD device owns its own
 *             message-pump task
 *
 * No <windows.h>, GDI or board LCD API appears here.  Both devices are BDD
 * devices, exactly like /vbus/speaker and /vbus/video, so an MCU port only
 * replaces the drivers: the panel on the bus is an LCD controller with a
 * frame buffer in PSRAM, and the touch device is whatever produces pointer
 * and key samples.  This file does not change.
 *
 * The frame buffer lives in the panel's PSRAM, not in the kernel heap, and
 * the band draw buffer is taken from the same PSRAM when it fits (the
 * lv_malloc() fallback is for panels without external memory).
 *
 * Because only one task ever calls into LVGL, LV_USE_OS is LV_OS_NONE.
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "lv_port.h"
#include "wsn_api.h"

#include "bdd_lcd.h"
#include "bdd_touch.h"

#include <string.h>

/*----------------------------------------------------------------------------
 * Configuration
 *--------------------------------------------------------------------------*/
#define LV_PORT_DEF_HOR_RES 800
#define LV_PORT_DEF_VER_RES 480
/* Panel pixel size, from the same switch that formats the frame buffer. */
#define LV_PORT_BPP         (CONFIG_LCD_BPP)

/* Partial draw buffer.  One band of the panel is rendered at a time, and the
 * temporary layer used to draw a transformed object (the 3D page transitions
 * in sys_framework) is clipped to that band, so its row count - and therefore its
 * size - follows this value.  Keeping the band small therefore keeps the
 * layer small in the shared wsnOS pool (8 MB on the PC simulator): 24 lines
 * is 466*24*2 = 22 KB with RGB565 (44 KB with ARGB8888), and a transformed
 * page layer is correspondingly smaller, where 40 lines needed 268 KB. */
#define LV_PORT_BUF_LINES   24
#define LV_PORT_BUF_ALIGN   64u
#define LV_PORT_TITLE       "wsnOS + LVGL 9.6 (wsnOS GUI port)"
/* Key/text samples waiting for the keypad indev.  Pointer samples are handled
 * where they are read; key events are rare (typing), so a few slots are
 * plenty even when both indev callbacks run in the same LVGL cycle. */
#define LV_PORT_KEY_STASH   16

/*----------------------------------------------------------------------------
 * State
 *--------------------------------------------------------------------------*/
static lv_display_t *g_display;
static lv_indev_t   *g_pointer;
static lv_indev_t   *g_keypad;

static DEV_OPEN_ID   g_lcd_fid   = DEV_OPEN_ID_INVALID;
static DEV_OPEN_ID   g_touch_fid = DEV_OPEN_ID_INVALID;

static WSN_U8       *g_draw_buf;
static int           g_draw_buf_psram;

/* The panel's frame buffer (inside the LCD device's PSRAM) and its stride. */
static WSN_U8       *g_fb;
static WSN_U32       g_fb_stride;

static int32_t       g_hor_res = LV_PORT_DEF_HOR_RES;
static int32_t       g_ver_res = LV_PORT_DEF_VER_RES;

static const char   *g_title = LV_PORT_TITLE;
static char          g_title_buf[96];

/* Presenting the panel once per flushed LVGL area tears the frame apart while
 * something big is scrolling: band k reaches the screen while band k+1 is
 * still being rendered.  So flush_cb() only copies into the frame buffer and
 * accumulates the dirty rectangle; the device flush happens once, when LVGL
 * finishes the whole refresh cycle. */
static lv_area_t g_dirty;
static int       g_dirty_valid;

/* Set to 1 to print the number of presented frames per second. */
#define LV_PORT_FPS_TRACE   0
#if LV_PORT_FPS_TRACE
static uint32_t g_fps_ms;
static uint32_t g_fps_frames;
#endif

/*----------------------------------------------------------------------------
 * wsnOS callbacks for LVGL
 *--------------------------------------------------------------------------*/
static WSN_U32 port_tick_cb(void)
{
    return (WSN_U32)wsn_get_msec();
}

static void port_delay_cb(uint32_t ms)
{
    WSN_U32 ticks;

    if (ms == 0)
    {
        return;
    }
    ticks = MSEC2TICKS(ms);
    if (ticks == 0)
    {
        ticks = 1;      /* never pass 0 to wsn_sleep() */
    }
    wsn_sleep(ticks);
}

/*----------------------------------------------------------------------------
 * Display
 *--------------------------------------------------------------------------*/

/* Copy one flushed area into the panel's frame buffer and remember it as
 * dirty.  The panel is not touched here - see present_dirty(). */
static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    int32_t       w = lv_area_get_width(area);
    int32_t       h = lv_area_get_height(area);

    const WSN_U8 *src = (const WSN_U8 *)px_map;
    int32_t       row;

    if (g_fb == NULL || g_fb_stride == 0)
    {
        lv_display_flush_ready(disp);
        return;
    }

    /* The panel and LVGL use the same pixel format, so a band is a straight
     * byte copy: RGB565 (2 bytes, little-endian) or ARGB8888 (B,G,R,A). */
    for (row = 0; row < h; row++)
    {
        WSN_U8 *dst = g_fb
                      + (size_t)(area->y1 + row) * (size_t)g_fb_stride
                      + (size_t)area->x1 * LV_PORT_BPP;

        memcpy(dst, src + (size_t)row * (size_t)w * LV_PORT_BPP,
               (size_t)w * LV_PORT_BPP);
    }

    if (!g_dirty_valid)
    {
        g_dirty       = *area;
        g_dirty_valid = 1;
    }
    else
    {
        /* Union.  lv_area_join() is private to LVGL's own sources. */
        if (area->x1 < g_dirty.x1) g_dirty.x1 = area->x1;
        if (area->y1 < g_dirty.y1) g_dirty.y1 = area->y1;
        if (area->x2 > g_dirty.x2) g_dirty.x2 = area->x2;
        if (area->y2 > g_dirty.y2) g_dirty.y2 = area->y2;
    }

    lv_display_flush_ready(disp);
}

/* Hand everything drawn during the current refresh to the panel in one go:
 * LVGL sends LV_EVENT_REFR_READY after the last flush callback of the cycle,
 * and the device then copies that rectangle from PSRAM to the panel, so the
 * window never shows half of a frame.  A closed window is not an error - the
 * device drops the flush and lv_port_display_closed() ends the demo. */
static void present_dirty(void)
{
    if (!g_dirty_valid)
    {
        return;
    }
    g_dirty_valid = 0;

    if (g_lcd_fid != DEV_OPEN_ID_INVALID)
    {
        (void)bdd_lcd_flush(g_lcd_fid, (WSN_U32)g_dirty.x1, (WSN_U32)g_dirty.y1,
                            (WSN_U32)lv_area_get_width(&g_dirty),
                            (WSN_U32)lv_area_get_height(&g_dirty));
    }

#if LV_PORT_FPS_TRACE
    {
        uint32_t now = (uint32_t)wsn_get_msec();

        if (g_fps_ms == 0)
        {
            g_fps_ms = now;
        }
        g_fps_frames++;
        if (now - g_fps_ms >= 1000)
        {
            wsn_printf("[fps] %u frames/s (%dx%d dirty)\r\n",
                       (unsigned)g_fps_frames,
                       (int)lv_area_get_width(&g_dirty),
                       (int)lv_area_get_height(&g_dirty));
            g_fps_frames = 0;
            g_fps_ms     = now;
        }
    }
#endif
}

static void display_event_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_REFR_READY)
    {
        present_dirty();
    }
}

/*----------------------------------------------------------------------------
 * Input
 *--------------------------------------------------------------------------*/
/* Where the current press started.  A single read can drain several queued
 * events, so the newest sample is not necessarily the press. */
static lv_point_t g_ptr_last;
static lv_point_t g_ptr_down;
static int        g_ptr_pressed;
static int        g_ptr_down_seen;
/* Squared distance of the farthest sample from the press point.  LVGL hands a
 * widget CLICKED as soon as the pointer is released over it, however far the
 * finger travelled first, so the shell needs this to tell a tap from a drag
 * that happened to end on the same button. */
static int32_t    g_ptr_travel2;

/* Key/text samples the pointer callback happened to drain first. */
static bdd_touch_event_t g_stash[LV_PORT_KEY_STASH];
static WSN_U32           g_stash_head;
static WSN_U32           g_stash_tail;

static WSN_U32 stash_count(void)
{
    return (g_stash_head + LV_PORT_KEY_STASH - g_stash_tail) % LV_PORT_KEY_STASH;
}

static void stash_push(const bdd_touch_event_t *ev)
{
    WSN_U32 next = (g_stash_head + 1u) % LV_PORT_KEY_STASH;

    if (next == g_stash_tail)
    {
        /* Full: the oldest one goes, the newest keystroke matters most. */
        g_stash_tail = (g_stash_tail + 1u) % LV_PORT_KEY_STASH;
    }
    g_stash[g_stash_head] = *ev;
    g_stash_head = next;
}

static int stash_pop(bdd_touch_event_t *ev)
{
    if (g_stash_head == g_stash_tail)
    {
        return 0;
    }
    *ev = g_stash[g_stash_tail];
    g_stash_tail = (g_stash_tail + 1u) % LV_PORT_KEY_STASH;
    return 1;
}

/* Drain the whole device queue: pointer samples update the pointer state,
 * key/text samples wait in the stash for the keypad callback. */
static void drain_input(void)
{
    bdd_touch_event_t ev;

    if (g_touch_fid == DEV_OPEN_ID_INVALID)
    {
        return;
    }

    while (bdd_touch_read(g_touch_fid, &ev))
    {
        if (ev.type == BDD_TOUCH_TYPE_POINTER)
        {
            g_ptr_last.x = ev.x;
            g_ptr_last.y = ev.y;
            if (ev.action == BDD_TOUCH_DOWN)
            {
                g_ptr_down.x = ev.x;
                g_ptr_down.y = ev.y;
                g_ptr_down_seen = 1;
                g_ptr_pressed = 1;
                g_ptr_travel2 = 0;
            }
            else
            {
                /* Includes the release sample: the last place the finger was
                 * is what decides whether this press was a drag. */
                int32_t dx = ev.x - g_ptr_down.x;
                int32_t dy = ev.y - g_ptr_down.y;
                int32_t d2 = dx * dx + dy * dy;

                if (g_ptr_down_seen && d2 > g_ptr_travel2)
                {
                    g_ptr_travel2 = d2;
                }
                if (ev.action == BDD_TOUCH_UP)
                {
                    g_ptr_pressed = 0;
                }
            }
        }
        else
        {
            /* A key is its own input: the click LVGL raises for it must not
             * be judged by how far the last *touch* travelled. */
            g_ptr_travel2 = 0;
            stash_push(&ev);
        }
    }
}

static void pointer_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;

    drain_input();

    data->point = g_ptr_last;
    data->state = g_ptr_pressed ? LV_INDEV_STATE_PRESSED
                                : LV_INDEV_STATE_RELEASED;
}

int lv_port_pointer_dragged(int32_t px)
{
    return g_ptr_down_seen && g_ptr_travel2 > px * px;
}

int lv_port_pointer_point(int32_t *x, int32_t *y)
{
    if (!g_ptr_down_seen)
    {
        return 0;
    }
    if (x != NULL)
    {
        *x = g_ptr_last.x;
    }
    if (y != NULL)
    {
        *y = g_ptr_last.y;
    }
    return 1;
}

int lv_port_pointer_down_point(int32_t *x, int32_t *y)
{
    if (!g_ptr_down_seen)
    {
        return 0;
    }
    if (x != NULL)
    {
        *x = g_ptr_down.x;
    }
    if (y != NULL)
    {
        *y = g_ptr_down.y;
    }
    return 1;
}

static uint32_t lv_key_from_touch(uint16_t key)
{
    switch (key)
    {
        case BDD_TOUCH_KEY_UP:        return LV_KEY_UP;
        case BDD_TOUCH_KEY_DOWN:      return LV_KEY_DOWN;
        case BDD_TOUCH_KEY_LEFT:      return LV_KEY_LEFT;
        case BDD_TOUCH_KEY_RIGHT:     return LV_KEY_RIGHT;
        case BDD_TOUCH_KEY_ESC:       return LV_KEY_ESC;
        case BDD_TOUCH_KEY_DEL:       return LV_KEY_DEL;
        case BDD_TOUCH_KEY_BACKSPACE: return LV_KEY_BACKSPACE;
        case BDD_TOUCH_KEY_ENTER:     return LV_KEY_ENTER;
        case BDD_TOUCH_KEY_NEXT:      return LV_KEY_NEXT;
        case BDD_TOUCH_KEY_PREV:      return LV_KEY_PREV;
        case BDD_TOUCH_KEY_HOME:      return LV_KEY_HOME;
        case BDD_TOUCH_KEY_END:       return LV_KEY_END;
        default:                      return 0;
    }
}

/* Encode a Unicode code point the way LVGL's keypad input expects it: as a
 * little-endian UTF-8 sequence packed into a uint32_t (LV_TXT_ENC_UTF8, the
 * default). ASCII values are unchanged. */
static WSN_U32 port_utf8_encode(uint32_t cp)
{
    if (cp < 0x80u)
    {
        return cp;
    }
    if (cp < 0x800u)
    {
        return (0xC0u | (cp >> 6))
               | ((0x80u | (cp & 0x3Fu)) << 8);
    }
    if (cp < 0x10000u)
    {
        return (0xE0u | (cp >> 12))
               | ((0x80u | ((cp >> 6) & 0x3Fu)) << 8)
               | ((0x80u | (cp & 0x3Fu)) << 16);
    }
    return (0xF0u | (cp >> 18))
           | ((0x80u | ((cp >> 12) & 0x3Fu)) << 8)
           | ((0x80u | ((cp >> 6) & 0x3Fu)) << 16)
           | ((0x80u | (cp & 0x3Fu)) << 24);
}

static void keypad_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    bdd_touch_event_t ev;
    uint32_t key;

    (void)indev;

    if (!stash_pop(&ev))
    {
        drain_input();
        if (!stash_pop(&ev))
        {
            return;
        }
    }

    key = (ev.type == BDD_TOUCH_TYPE_TEXT) ? port_utf8_encode(ev.code)
                                           : lv_key_from_touch((uint16_t)ev.code);
    if (key != 0)
    {
        data->key = key;
        data->state = ev.action ? LV_INDEV_STATE_PRESSED
                                : LV_INDEV_STATE_RELEASED;
    }

    /* More keys pending: let LVGL call us again in this indev cycle. */
    if (stash_count() > 0u || bdd_touch_pending(g_touch_fid) > 0u)
    {
        data->continue_reading = true;
    }
}

/*----------------------------------------------------------------------------
 * Public API
 *--------------------------------------------------------------------------*/
int lv_port_display_closed(void)
{
    if (g_lcd_fid == DEV_OPEN_ID_INVALID)
    {
        return 1;
    }
    return bdd_lcd_closed(g_lcd_fid) ? 1 : 0;
}

lv_indev_t *lv_port_pointer(void)
{
    return g_pointer;
}

void lv_port_set_resolution(int32_t hor_res, int32_t ver_res)
{
    if (hor_res > 0 && ver_res > 0)
    {
        g_hor_res = hor_res;
        g_ver_res = ver_res;
    }
}

void lv_port_set_title(const char *title)
{
    size_t len;

    if (title == NULL)
    {
        return;
    }
    len = strlen(title);
    if (len >= sizeof(g_title_buf))
    {
        len = sizeof(g_title_buf) - 1u;
    }
    memcpy(g_title_buf, title, len);
    g_title_buf[len] = '\0';
    g_title = g_title_buf;
}

/* Release whatever lv_port_display_init() managed to open. */
static void close_devices(void)
{
    if (g_touch_fid != DEV_OPEN_ID_INVALID)
    {
        (void)bdd_touch_close(g_touch_fid);
        g_touch_fid = DEV_OPEN_ID_INVALID;
    }
    if (g_lcd_fid != DEV_OPEN_ID_INVALID)
    {
        (void)bdd_lcd_close(g_lcd_fid);
        g_lcd_fid = DEV_OPEN_ID_INVALID;
    }
    g_fb = NULL;
    g_fb_stride = 0;
}

lv_display_t *lv_port_display_init(void)
{
    bdd_lcd_fb_t    fb;
    bdd_lcd_alloc_t alloc;
    uint32_t        buf_size;

    if (g_display != NULL)
    {
        return g_display;
    }

    /* 1. The panel: /vbus/lcd owns the window, the surface and the PSRAM
     * frame buffer, and starts its message-pump task. */
    if (g_lcd_fid == DEV_OPEN_ID_INVALID &&
        bdd_lcd_open(&g_lcd_fid) != WSN_ERR_NON)
    {
        wsn_printf("[lvgl] no display device at %s\r\n", BDD_LCD_PATH);
        return NULL;
    }
    if (bdd_lcd_init(g_lcd_fid, (WSN_U32)g_hor_res, (WSN_U32)g_ver_res,
                     0u, g_title) != WSN_ERR_NON)
    {
        close_devices();
        return NULL;
    }
    if (bdd_lcd_fb(g_lcd_fid, &fb) != WSN_ERR_NON || fb.addr == 0)
    {
        wsn_printf("[lvgl] panel has no frame buffer\r\n");
        close_devices();
        return NULL;
    }
    g_fb        = (WSN_U8 *)fb.addr;
    g_fb_stride = fb.stride;

    /* 2. Input: /vbus/touch, fed by the window procedure of the panel. */
    if (bdd_touch_open(&g_touch_fid) != WSN_ERR_NON)
    {
        wsn_printf("[lvgl] no input device at %s\r\n", BDD_TOUCH_PATH);
        close_devices();
        return NULL;
    }
    g_stash_head = g_stash_tail = 0;
    g_ptr_pressed = 0;
    g_ptr_down_seen = 0;

    /* 3. wsnOS clock + sleep for LVGL.  Must be in place before the first
     * lv_timer_handler() call. */
    lv_tick_set_cb(port_tick_cb);
    lv_delay_set_cb(port_delay_cb);

    g_display = lv_display_create(g_hor_res, g_ver_res);
    if (g_display == NULL)
    {
        close_devices();
        return NULL;
    }
#if (CONFIG_LCD_COLOR_DEPTH == 16)
    lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
#else
    lv_display_set_color_format(g_display, LV_COLOR_FORMAT_ARGB8888);
#endif
    lv_display_set_flush_cb(g_display, flush_cb);
    lv_display_add_event_cb(g_display, display_event_cb, LV_EVENT_REFR_READY,
                            NULL);

    /* 4. Band draw buffer, preferably in the panel's PSRAM: on a board that
     * is where LVGL's render buffer lives anyway (internal SRAM is far too
     * small for a full-width band of a 466 px panel). */
    buf_size = (uint32_t)g_hor_res * LV_PORT_BUF_LINES * LV_PORT_BPP;
    g_draw_buf = NULL;
    g_draw_buf_psram = 0;

    if (bdd_lcd_psram_alloc(g_lcd_fid, buf_size, LV_PORT_BUF_ALIGN,
                            &alloc) == WSN_ERR_NON && alloc.addr != 0)
    {
        g_draw_buf       = (WSN_U8 *)alloc.addr;
        g_draw_buf_psram = 1;
        wsn_printf("[lvgl] draw buffer %u KB in panel PSRAM (offset 0x%X)\r\n",
                   (unsigned)(buf_size / 1024u), (unsigned)alloc.offset);
    }
    else
    {
        g_draw_buf = (WSN_U8 *)lv_malloc(buf_size);
        if (g_draw_buf != NULL)
        {
            wsn_printf("[lvgl] draw buffer %u KB in the system heap "
                       "(panel PSRAM too small)\r\n",
                       (unsigned)(buf_size / 1024u));
        }
    }
    if (g_draw_buf == NULL)
    {
        lv_display_delete(g_display);
        g_display = NULL;
        close_devices();
        return NULL;
    }
    lv_display_set_buffers(g_display, g_draw_buf, NULL, buf_size,
                           LV_DISPLAY_RENDER_MODE_PARTIAL);

    /* 5. Input devices read from /vbus/touch. */
    g_pointer = lv_indev_create();
    if (g_pointer != NULL)
    {
        lv_indev_set_type(g_pointer, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(g_pointer, pointer_read_cb);
        lv_indev_set_display(g_pointer, g_display);
    }

    g_keypad = lv_indev_create();
    if (g_keypad != NULL)
    {
        lv_group_t *group = lv_group_get_default();

        if (group == NULL)
        {
            group = lv_group_create();
            if (group != NULL)
            {
                lv_group_set_default(group);
            }
        }
        lv_indev_set_type(g_keypad, LV_INDEV_TYPE_KEYPAD);
        lv_indev_set_read_cb(g_keypad, keypad_read_cb);
        lv_indev_set_display(g_keypad, g_display);
        if (group != NULL)
        {
            lv_indev_set_group(g_keypad, group);
        }
    }

    return g_display;
}

#endif /* CONFIG_LVGL */
