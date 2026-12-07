/**
 * @file js_bindings_audio.h
 * `os.audio` - the BDD speaker device exposed to JavaScript.
 *
 *   os.audio.available()          -> Boolean   device can be opened
 *   os.audio.play(path[, loop])   -> Boolean   WAV from the device filesystem
 *   os.audio.stop()               -> undefined silence, drop the queue
 *   os.audio.tone(hz[, ms])       -> Boolean   synthesised beep
 *   os.audio.busy()               -> Boolean   still playing (also pumps a
 *                                              looping track; poll it from a
 *                                              UI loop)
 *   os.audio.volume([0..100])     -> Number    set and/or read the volume
 *
 * Only compiled into the build when CONFIG_JS > 0.  The object is registered
 * on the `os` object created by js_bindings_init().
 */

#ifndef JS_BINDINGS_AUDIO_H_
#define JS_BINDINGS_AUDIO_H_

/* wsn_bdd.h builds on the base types (DEV_OPEN_ID, ...) but does not include
 * them itself; pull wsn_type.h in first so this header works whatever the
 * caller's include order. */
#include "wsn_type.h"
#include "wsn_bdd.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Register `os.audio` on the current realm.
 *  Must be called after jerry_init() and after js_bindings_init() created
 *  `os`.  The speaker device is opened lazily on first use.
 *  @return 0 on success, -1 on failure. */
int js_bindings_audio_init(void);

/** Stop playback and give the device back (engine teardown).
 *
 *  Skipped when js_bindings_audio_keep_alive(1) was called just before:
 *  the device then stays open and keeps playing, so a mini-program that is
 *  sent to the background does not take its music with it.  The session
 *  layer (sys_sessions.c) polls it from then on and calls
 *  js_bindings_audio_halt() when it is done. */
void js_bindings_audio_deinit(void);

/** Hand the open speaker over to a background app (1) or tear it down with
 *  the engine as usual (0).  Must be called after the script has stopped and
 *  before js_engine_deinit(). */
void js_bindings_audio_keep_alive(int on);

/** @return 1 while a track or tone is still queued (polling also refills a
 *  looping track), 0 when nothing is playing or the device is closed. */
int  js_bindings_audio_tick(void);

/** Stop playback and close the device, whatever the keep-alive flag says. */
void js_bindings_audio_halt(void);

/** Mark the current script as the speaker's owner without it having to call
 *  play(): the host uses this when an app is resumed from the background
 *  while its own track is still looping, so hiding it again keeps the audio.
 *  Close to a no-op otherwise. */
void js_bindings_audio_adopt(void);

/** @return 1 when the current script put a sound on the device (or adopted
 *  it), 0 when the speaker merely happens to be busy with somebody else's
 *  loop.  The host records a hidden app as a media owner only when this is
 *  1 *and* the device is still busy. */
int  js_bindings_audio_used(void);

/** Same question asked about @p owner instead of the running script
 *  (js_engine_owner()).  The session arbiter uses it while the frame of a
 *  background application is not the one executing. */
int  js_bindings_audio_used_for(int owner);

/** Forget everything script @p owner did with the speaker.  Called by the
 *  background service when a new application takes an engine slot: the
 *  engine (and its bindings) may be older than the script. */
void js_bindings_audio_app_reset(int owner);

/** @return 1 while @p owner's own sound is still going out: it put a track or
 *  a tone on the device (js_bindings_audio_used_for()) and the queue is still
 *  fed.  Polling here also refills a looping track, so a resident
 *  application's sound keeps going without a script of its own. */
int  js_bindings_audio_sounding_for(int owner);

/** @return the WAV the device is playing right now, or NULL when it holds a
 *  tone / nothing / the queue was suspended.  @p loop (may be NULL) receives
 *  the loop flag it was started with.  The host copies it into the session of
 *  an app that is being hidden, so the track can be started again after
 *  another app had the channel.  The pointer stays valid until the next call
 *  that puts something on the device. */
const char *js_bindings_audio_track(int *loop);

/** Start @p path looping on behalf of a background session (the channel came
 *  back to it).  Opens the device if needed.
 *  @return 1 on success, 0 when the file cannot be played. */
int  js_bindings_audio_play_track(const char *path);

/** Give the channel up: stop and drop the queue but keep the device open.
 *  Used when a foreground app needs the speaker or when another hidden app
 *  takes the channel.  The caller keeps the track path, so the audio can be
 *  put back by js_bindings_audio_play_track(). */
void js_bindings_audio_suspend(void);

/** Register the host's "the app on screen is about to make a sound" hook.
 *
 *  A script's os.audio.play()/tone() calls it *before* the new sound is
 *  queued, and os.video calls it the first time a clip's PCM reaches the
 *  speaker.  The host uses it to take the channel away from the background
 *  sessions right then (sys_sessions_foreground_claim()), so a foreground
 *  app only has to ask for the speaker - it does not have to open with an
 *  empty one.  The background ladder's own playback (play_track()) does not
 *  go through the hook.  NULL removes the hook. */
void js_bindings_audio_set_claim_cb(void (*cb)(int sounding));

/** Ask the channel for the app on screen, exactly as play()/tone() do.
 *  os.video calls it before it retunes the mixer for a clip of the running
 *  script; the background ladder's playback does not use it.
 *
 *  @param sounding  1 when the app's sound is already on the device (a
 *                   play()/tone() that is queuing now), 0 when it is still
 *                   coming (a clip that is about to be decoded).  The host
 *                   keeps the channel reserved for an app that has not
 *                   sounded yet, but lets the background back in as soon as
 *                   a sound it *did* make is over. */
void js_bindings_audio_claim(int sounding);

/** The host saw that the script's own sound is over (a one-shot drained, the
 *  track was stopped, the clip was paused): it no longer holds the speaker.
 *  Clears js_bindings_audio_used(), so a later 隐藏后台 of that app is not
 *  recorded as the owner of whatever the background is playing by then. */
void js_bindings_audio_release(void);

/** The speaker handle `os.audio` uses, opened on demand.
 *
 *  `os.video` needs it: a clip's decoded PCM is written to the same device, so
 *  video sound and os.audio share one mixer instead of fighting over it.
 *  @return the device id, or DEV_OPEN_ID_INVALID when the device is missing. */
DEV_OPEN_ID js_bindings_audio_device(void);

#ifdef __cplusplus
}
#endif

#endif /* JS_BINDINGS_AUDIO_H_ */
