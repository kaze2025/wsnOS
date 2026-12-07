/**
 * @file js_background_service.h
 * Resident mini-programs: several scripts alive in one engine, each with its
 * own screen, all of them running at the same time.
 *
 * The engine can only execute one script at a time (one context, one heap,
 * one task), so "running at the same time" is cooperative: an application
 * keeps its whole state in its own JavaScript closure and hands the service a
 * frame callback with `sys.frame(fn, periodMs)`.  The host pumps the
 * service from its main loop - and, while a blocking script (a watch face)
 * owns the task, from that script's os.sleep() tick - and the service calls
 * every application's frame in turn.
 *
 * States of a slot:
 *
 *   FREE        no application
 *   FOREGROUND  its screen is loaded, it receives touches, its frames paint
 *   BACKGROUND  it keeps running (frames, timers, audio, data) but its screen
 *               is not loaded and the `lv` binding drops its UI writes: the
 *               widgets and their state stay, only the painting stops, and the
 *               shell has the screen.  sys.onShow()/sys.onHide() let a
 *               script react.
 *
 * Slots are also the identity the JS bindings see: slot n is owner n + 1
 * (js_engine_owner()), so widgets, event callbacks and audio/video claims of
 * one application never reach another.
 *
 * The service knows nothing about the smartwatch UI: screens, session chips
 * and the back button are the host's job, reached through js_bg_host_t.
 * Requests that arrive from an LVGL callback (sys.exit(), 隐藏后台, a stop)
 * are only recorded; the next js_bg_pump() carries them out, when LVGL is
 * idle again.
 */

#ifndef JS_BACKGROUND_SERVICE_H_
#define JS_BACKGROUND_SERVICE_H_

#include <stdint.h>

#include "jerryscript.h"

#ifdef __cplusplus
extern "C" {
#endif

/** How many applications can be resident at once (foreground included).
 *
 *  Six, not four: a first-tier pager keeps up to four pages preloaded (the
 *  two on each side) on top of whatever the user has open, and a preload
 *  must never have to evict a running application. */
#define JS_BG_MAX_APPS      6

/** "no slot" / "nothing is executing". */
#define JS_BG_SLOT_NONE     (-1)

/** Owner id of the application in @p slot (slot + 1). */
#define JS_BG_OWNER_OF(slot) ((slot) + 1)

typedef enum
{
    JS_BG_FREE = 0,
    JS_BG_FOREGROUND,
    JS_BG_BACKGROUND
} js_bg_state_t;

/** What the service needs from the host.  Every member is optional except
 *  screen_begin(); a NULL member is simply not called. */
typedef struct js_bg_host_s
{
    /** Build the application's screen (chrome + an empty body) and make it
     *  the active screen.  @return the screen, or NULL on failure. */
    void *(*screen_begin)(const char *name);

    /** Make @p screen the active screen again (the application came back).
     *  @p name is its launcher name, for the chrome the host may repaint. */
    void  (*screen_show)(void *screen, const char *name);

    /** @p screen goes away without being destroyed: the dial takes over and
     *  the application keeps running in the background. */
    void  (*screen_hide)(void *screen);

    /** Destroy @p screen (the application ended).  The host returns to the
     *  app list when @p screen was the one on screen. */
    void  (*screen_delete)(void *screen);

    /** A frame-driven application went to the background: the control centre
     *  wants a chip for it. */
    void  (*resident_hidden)(const char *path);

    /** The application is gone (stopped, finished or failed). */
    void  (*app_gone)(const char *path);

    /** The application's sound came or went: a chip shows a green dot while
     *  @p sounding is non-zero. */
    void  (*resident_sound)(const char *path, int sounding);

    /** A script is about to run: @p fresh is non-zero when the engine was
     *  just created (register the host's own JS objects then), otherwise a
     *  script of @p owner already ran in this slot and its leftovers have to
     *  be dropped. */
    void  (*script_begin)(int owner, int fresh);

    /** Free the JS values the host keeps for @p owner (sys.onBack, ...).
     *  Called while the engine is still up, before the screen is deleted. */
    void  (*script_end)(int owner);

    /** May the application in @p slot put sound on the device right now?
     *  The host owns the arbitration: the application on screen always may,
     *  a background one only while nothing on screen wants the channel.
     *  With no member installed every application may sound. */
    int   (*may_sound)(int slot);
} js_bg_host_t;

/** Install the host interface.  Call once, before the first launch. */
void js_bg_set_host(const js_bg_host_t *host);

/** Start the application at @p path (a script on the device filesystem) in a
 *  free slot and run its top level.
 *
 *  The script must call sys.frame() before its top level returns; one that
 *  does not is treated as a one-shot: it runs and is stopped again (the
 *  blocking mini-programs of the old model do not use this service).
 *
 *  When no slot is free, the oldest background application is stopped first.
 *
 *  @param resume  payload for sys.resume() (may be NULL).
 *  @return 0 on success, -1 when the script cannot be loaded or the engine
 *          cannot be started. */
int  js_bg_launch(const char *path, const char *name, const char *resume);

/** The next js_bg_launch() builds the interface only.
 *
 *  The script's top level still runs (its widgets are created, laid out and
 *  painted as usual), but the service then holds the application still: no
 *  frame is pumped, `sys.audioFocus()` answers false and os.audio.play() is
 *  refused, and nothing is pushed to the host's screen callbacks.  This is
 *  what a first-tier page is preloaded with - the page is already drawn when
 *  the finger brings it in, while its data (progress, list, sound) has not
 *  started yet.  js_bg_resume_path() starts it.
 *
 *  A preloaded application is not "on screen" for anybody else: it does not
 *  count as the foreground, so it neither mutes nor hides the application
 *  that is really on screen. */
void js_bg_launch_paused(void);

/** @return 1 when @p path is resident but held back by js_bg_launch_paused()
 *          and not resumed yet. */
int  js_bg_paused(const char *path);

/** Resume a preloaded application: its frames run again from this very pump
 *  (the first one immediately), sound may claim the speaker again.  The
 *  application stays in whatever state it was - this is not js_bg_show().
 *  @return 1 when it was paused and is now running, 0 otherwise. */
int  js_bg_resume_path(const char *path);

/** Hold @p path back again (the page it belongs to left the screen without
 *  being entered): frames stop, sound stops, the widgets stay.  The mirror of
 *  js_bg_resume_path().
 *  @return 1 when it was running and is now paused, 0 otherwise. */
int  js_bg_pause_path(const char *path);

/** How many applications could be launched right now without stopping one.
 *
 *  Preloading asks this before starting a page's script: a preload must never
 *  evict a running application (and a preload that evicts another preload
 *  only to be evicted back would churn forever). */
int  js_bg_free_slots(void);

/** Send the application on screen to the background (carried out by the next
 *  js_bg_pump()).  No-op when nothing is on screen. */
void js_bg_hide(void);

/** Bring @p path back to the foreground.  The application on screen steps
 *  back to the background if it is a different one.
 *  @return 0 on success, -1 when @p path is not resident. */
int  js_bg_show(const char *path);

/** Ask the application on screen to leave (`sys.exit()`, 结束应用).  The
 *  next js_bg_pump() tears it down; it does not get another frame. */
void js_bg_request_exit(void);

/** Same as js_bg_hide(), but for the application at @p path: it steps back to
 *  the background and keeps running.  A no-op when @p path is not on screen —
 *  a first-tier page that lives in the pager hands its screen back without
 *  giving up the foreground state. */
void js_bg_hide_path(const char *path);

/** Same as js_bg_request_exit(), but for the application at @p path, whether
 *  it is on screen or in the background.  The next js_bg_pump() tears it
 *  down. */
void js_bg_exit_path(const char *path);

/** @return non-zero when the application executing right now was asked to
 *  leave - this is what `sys.exited()` reports. */
int  js_bg_exit_requested(void);

/** slot of the application on screen, or JS_BG_SLOT_NONE. */
int  js_bg_foreground(void);

/** Metadata of the application on screen ("" / NULL when there is none). */
const char *js_bg_foreground_path(void);
const char *js_bg_foreground_name(void);

/** @return the slot holding @p path, or JS_BG_SLOT_NONE. */
int  js_bg_find(const char *path);

/** @return the state of @p slot (JS_BG_FREE for an invalid slot). */
js_bg_state_t js_bg_state(int slot);

/** @return how many slots are in use (foreground included). */
int  js_bg_count(void);

/** @return the slot whose frame/callback is executing right now, or
 *          JS_BG_SLOT_NONE (the shell, a face or a legacy script). */
int  js_bg_current(void);

/** @return the owner of the application on screen (JS_ENGINE_OWNER_SYSTEM
 *          when the shell has the screen). */
int  js_bg_owner_foreground(void);

/** @return 1 while @p slot has a sound going out (audio track or clip), so
 *          the control centre can draw its green dot.  A sound seen within
 *          the last ~1.5 s still counts: the driver refills a looping track
 *          in bursts and the queue is empty between them. */
int  js_bg_slot_sounding(int slot);

/** @return 1 when any application other than @p slot has a sound going out
 *          (same hold).  The host's channel arbitration uses it: with nothing
 *          on screen the app that is already sounding keeps the speaker, and
 *          a silent one could not take it from it. */
int  js_bg_other_sounding(int slot);

/** @return 1 when some *background* application is making sound. */
int  js_bg_background_sounding(void);

/** @return 1 when the application executing right now may put sound on the
 *          device (the host's may_sound() for its slot; always 1 when the
 *          shell, a watch face or a legacy script is what is running). */
int  js_bg_focus(void);

/** Run the service: carry out deferred hide/stop requests, then call the
 *  frame of every resident application that is due.
 *
 *  Called from the host's main loop and from the JS tick (os.sleep), so a
 *  watch face that owns the task does not freeze the applications behind it.
 *  Re-entrant calls are ignored.
 *
 *  @param now_ms  the host clock (ms), the same one os.uptime() reports. */
void js_bg_pump(uint32_t now_ms);

/** `sys.frame(fn[, periodMs])`: the script's frame callback, called with
 *  that application's identity and its elapsed milliseconds.  Replaces an
 *  earlier registration.
 *  @return 0 on success, -1 when no application is executing. */
int  js_bg_register_frame(jerry_value_t fn, uint32_t period_ms);

/** `sys.onShow(fn)` / `sys.onHide(fn)`: called when the application
 *  comes to the foreground / goes to the background.
 *  @return 0 on success, -1 when no application is executing. */
int  js_bg_register_show(jerry_value_t fn);
int  js_bg_register_hide(jerry_value_t fn);

/** `sys.onEncoder(fn)`: the application's rotary-encoder callback, called as
 *  `fn(type, delta, heldMs)` with that application's identity.
 *
 *  type is "rotate" | "down" | "up" | "click" | "double" | "long";
 *  delta is the detent count of a "rotate" (positive = forward/clockwise);
 *  heldMs is how long the button has been held on a "long".
 *
 *  Only the application on screen receives events (见 js_bg_encoder_event()).
 *  Replaces an earlier registration.
 *  @return 0 on success, -1 when no application is executing. */
int  js_bg_register_encoder(jerry_value_t fn);

/** Deliver one rotary-encoder event to the application on screen.
 *
 *  The shell reads /vbus/encoder and translates its events into
 *  @p type / @p delta / @p held_ms before calling this.  Nothing happens
 *  when no application is on screen, or when it did not register
 *  sys.onEncoder() — the encoder belongs to the app whose screen is up.
 *
 *  The callback bubbles like a touch handler: returning `true` hands the
 *  event back to the outer layer (the shell, which uses rotation to switch
 *  first-tier pages); `false` or no return value consumes it.
 *
 *  @return 1 when the application consumed the event, 0 when the shell
 *          should handle it (no app, no handler, or the handler returned
 *          true). */
int  js_bg_encoder_event(const char *type, int32_t delta, uint32_t held_ms);

/** `sys.background(state)`: the payload the *next* run of the application
 *  sees through sys.resume().  Kept per slot.
 *  @return 0 on success, -1 when no application is executing. */
int  js_bg_set_state(const char *state);

/** `sys.resume()`: the payload handed to the application executing now
 *  ("" when there is none). */
const char *js_bg_resume(void);

#ifdef __cplusplus
}
#endif

#endif /* JS_BACKGROUND_SERVICE_H_ */
