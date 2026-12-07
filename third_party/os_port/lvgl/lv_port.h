/**
 * @file lv_port.h
 * wsnOS <-> LVGL glue.
 *
 * Only the display/input bring-up lives here.  The LVGL main loop is driven
 * by a wsnOS task (see app/lvgl_demo.c), which calls lv_timer_handler() and
 * then sleeps with wsn_sleep(), so LVGL participates in RTOS scheduling
 * instead of owning a thread of its own.
 *
 * LVGL talks to wsnOS only through generic interfaces: wsn_get_msec() /
 * wsn_sleep() for time, wsn_mem_alloc() for memory (lv_port_mem.c), and two
 * BDD devices for the panel and the input: /vbus/lcd (frame buffer in the
 * panel's PSRAM, flush) and /vbus/touch (pointer/key samples).  The drivers
 * behind those paths (bdd/bdd_lcd/, bdd/bdd_touch/ on the
 * simulator; an LCD controller and a touch controller on a board) are not
 * visible here.
 */

#ifndef LV_PORT_H_
#define LV_PORT_H_

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Set the display resolution used by lv_port_display_init() (default
 * 800x480).  Call before the display exists; an application such as the
 * smartwatch demo uses it to get a square, round-faced panel (466x466).
 */
void lv_port_set_resolution(int32_t hor_res, int32_t ver_res);

/**
 * Set the window title used when the panel device is opened (default
 * "wsnOS + LVGL 9.6 (wsnOS GUI port)").  Call before lv_port_display_init();
 * the string is copied, so it does not have to outlive the call.  On a board
 * without a window title the setting is ignored.
 */
void lv_port_set_title(const char *title);

/**
 * Register the filesystem drive 'A' with LVGL, backed by port/fs.
 *
 * Call once, after lv_init() and after the volume is mounted (port/fs mounts
 * lazily, so an unmounted volume just means "not ready" until then).  Image
 * sources used by scripts look like "A:watch/apps/music/img/cover.png".
 *
 * @return 0 on success (also when the drive already exists)
 */
int lv_port_fs_init(void);

/**
 * Create the display (800x480 unless lv_port_set_resolution() was called):
 * open /vbus/lcd (the panel device creates its frame buffer in PSRAM and
 * starts its message-pump task) and /vbus/touch, then attach pointer +
 * keyboard input devices to the display.
 *
 * Must be called from a wsnOS task.  Both devices stay open for the life of
 * the process: their memory (the frame buffer and the band draw buffer) is
 * handed to LVGL.
 *
 * @return the LVGL display, or NULL on failure
 */
lv_display_t *lv_port_display_init(void);

/**
 * Non-zero once the user has closed the display (or the platform reported
 * it closed).
 *
 * The demos poll this after lv_timer_handler() and exit the process. Use it
 * instead of checking lv_display_get_next(), because this port keeps the
 * display object alive until the process exits.
 */
int lv_port_display_closed(void);

/**
 * The pointer (touch) input device created by lv_port_display_init(), or
 * NULL before the display exists.
 *
 * Applications use it to attach their own gesture handling, e.g.
 *
 *     lv_indev_add_event_cb(lv_port_pointer(), cb, LV_EVENT_ALL, NULL);
 *
 * so swipes are recognised at the input-device level, independent of which
 * widget happens to be under the finger.
 */
lv_indev_t *lv_port_pointer(void);

/**
 * Where the current (or last) press started, in display coordinates.
 *
 * lv_indev_get_point() during LV_EVENT_PRESSED returns the newest sample the
 * platform delivered, which may already be a move or two after the press if
 * the platform queued several events at once.  This returns the coordinates
 * of the press itself, so drags can be measured from where the finger landed.
 *
 * @param x  filled with the press x
 * @param y  filled with the press y
 * @return 1 if a press has been seen, 0 if not
 */
int lv_port_pointer_down_point(int32_t *x, int32_t *y);

/**
 * Did the last press travel farther than @p px before it was released?
 *
 * LVGL sends CLICKED on release over the pressed object even when the finger
 * slid across half the panel first, so a shell that recognises swipes on the
 * input device has to filter those clicks out itself.  The value is kept
 * until the next press, so it can be read while handling CLICKED (which
 * arrives after the release sample).
 *
 * @param px  distance in display pixels (the press counts as a drag when it
 *            moved farther than this)
 * @return 1 if the press was a drag, 0 for a tap (or before any press)
 */
int lv_port_pointer_dragged(int32_t px);

/**
 * Where the finger is right now (the most recent sample).
 *
 * Inside an event callback LVGL's own pointers answer this; outside one (a
 * shell timer polling the drag, for example) `lv_indev_active()` is NULL, so
 * handlers that follow the finger read it from here instead.
 *
 * @return 1 if a press has been seen, 0 if not
 */
int lv_port_pointer_point(int32_t *x, int32_t *y);

#ifdef __cplusplus
}
#endif

#endif /* LV_PORT_H_ */
