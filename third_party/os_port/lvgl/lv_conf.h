/**
 * @file lv_conf.h
 * LVGL configuration for the wsnOS port.
 *
 * This is a deliberately small override file: LVGL v9 fills every option
 * that is not set here from its built-in defaults (lv_conf_internal.h).
 * Only the choices that matter for this port are listed.
 *
 * The file is found through the compiler flag
 *     -DLV_CONF_INCLUDE_SIMPLE -Iport/lvgl
 * (see Makefile.mingw).
 */

#ifndef LV_CONF_H
#define LV_CONF_H

/* The panel pixel format is a system-wide build choice, so it lives with the
 * other CONFIG_* switches (kernel/inc/wsn_config.h): 16 = RGB565 (default),
 * 32 = ARGB8888.  Keep LVGL's default draw format in sync with it; the LCD
 * BDD device derives its frame-buffer stride and size from the same macro. */
#include "wsn_config.h"

/* Everything LVGL runs on the wsnOS scheduler:
 *
 *   - lv_timer_handler() is called from a wsnOS task (app/lvgl_demo.c and
 *     app/js_ui_demo.c), which then wsn_sleep()s what LVGL asks for;
 *   - the platform display + message pump is a wsnOS task as well
 *     (bdd/bdd_lcd/ on the PC, an LCD driver on a board), reached
 *     through the /vbus/lcd BDD device; input comes from /vbus/touch;
 *   - the tick is wsn_get_msec() and the delay is wsn_sleep().
 *
 * Only one task ever touches LVGL, so LVGL needs no internal locking at all:
 * LV_OS_NONE (lv_lock/lv_unlock compile to no-ops).  The official
 * drivers/windows backend is not used - it would spawn its own Win32 thread
 * and is exactly what this port replaces. */
#define LV_USE_OS               LV_OS_NONE
#define LV_USE_WINDOWS          0

/*----------------------------------------------------------------------------
 * Memory / standard library
 *--------------------------------------------------------------------------*/
/* All LVGL allocation goes through the wsnOS kernel heap: port/lvgl/
 * lv_port_mem.c implements lv_malloc_core()/lv_free_core()/... on top of
 * wsn_mem_alloc()/wsn_mem_free() (pool size = CONFIG_MEM_SIZE).  No libc
 * malloc is used for the UI, same as on the target. */
#define LV_USE_STDLIB_MALLOC    LV_STDLIB_CUSTOM
#define LV_USE_STDLIB_STRING    LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF   LV_STDLIB_CLIB

/*----------------------------------------------------------------------------
 * Rendering
 *--------------------------------------------------------------------------*/
/* Matches the frame buffer format the /vbus/lcd device exposes:
 *   16 -> RGB565, 2 bytes per pixel, no alpha in the final frame buffer
 *         (LVGL still blends source alpha before writing it);
 *   32 -> ARGB8888, B,G,R,A bytes, top-down.
 * The draw buffer and the PSRAM frame buffer both follow this choice. */
#if (CONFIG_LCD_COLOR_DEPTH == 16)
#  define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_RGB565
#else
#  define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_ARGB8888
#endif

/* ~60 FPS max; lv_timer_handler() returns the real time to the next timer. */
#define LV_DEF_REFR_PERIOD      16

/* Single software draw unit: no rendering threads, keeps the RTOS demo
 * deterministic and avoids touching LVGL from more than one thread. */
#define LV_DRAW_SW_DRAW_UNIT_CNT 1

/*----------------------------------------------------------------------------
 * Fonts
 *--------------------------------------------------------------------------*/
#define LV_FONT_MONTSERRAT_14   1
#define LV_FONT_MONTSERRAT_20   1
#define LV_FONT_MONTSERRAT_28   1
/* Big shell clock (sys_framework).  Chinese text uses the subset
 * fonts generated into sys_framework/fonts/ instead of Montserrat. */
#define LV_FONT_MONTSERRAT_48   1
#define LV_FONT_DEFAULT         &lv_font_montserrat_14

/*----------------------------------------------------------------------------
 * Images
 *--------------------------------------------------------------------------*/
/* Mini-programs load their artwork from the mounted filesystem
 * ("A:watch/apps/music/img/cover.png" - see third_party/os_port/lvgl/
 * lv_port_fs.c), so LVGL needs a decoder that understands the file format.
 * lodepng is the small zlib+PNG decoder bundled with LVGL; the pictures are
 * pre-sized PNGs, which keeps both storage and RAM modest.
 *
 * The decoded-image cache matters more than it looks: with the default size
 * of 0 every redraw decodes the file again, which on a 466x466 panel makes
 * a 176x176 cover cost tens of milliseconds *per frame*.  1 MB holds the
 * covers and the thumbnail strip this port needs. */
#define LV_USE_LODEPNG          1
#define LV_CACHE_DEF_SIZE       (1024 * 1024)

/* Animated GIFs come from the same volume as the apps (LVGL path "A:...",
 * any ".gif") and are decoded by the AnimatedGIF bundled with LVGL.
 * The switch belongs to the wsnOS build (CONFIG_GIF, see
 * kernel/inc/wsn_config.h and Makefile.mingw GIF=0/1) so that the framework
 * and LVGL never disagree: turning GIF off must remove the decoder and
 * sys_ui_gif()/lv.gif() together. */
#ifndef LV_USE_GIF
#  ifdef CONFIG_GIF
#    define LV_USE_GIF          ((CONFIG_GIF) ? 1 : 0)
#  else
#    define LV_USE_GIF          1
#  endif
#endif

/*----------------------------------------------------------------------------
 * Logging (goes to stdout; useful when running the .exe from a console)
 *--------------------------------------------------------------------------*/
#define LV_USE_LOG              1
#define LV_LOG_LEVEL            LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF           1

/*----------------------------------------------------------------------------
 * Demos / examples are not vendored in this tree
 *--------------------------------------------------------------------------*/
#define LV_BUILD_EXAMPLES       0
#define LV_USE_DEMO_WIDGETS     0

#endif /* LV_CONF_H */
