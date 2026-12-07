/**
 * @file js_bindings_video.h
 * `os.video` - MP4 / MPEG-TS playback into an `lv.canvas()` widget.
 *
 *   os.video.available()              -> Boolean   device can be opened
 *   os.video.open(canvas, path)       -> Boolean   size the picture to the
 *                                                  canvas, load and play
 *   os.video.frame()                  -> Boolean   true when a new picture
 *                                                  was painted into the canvas
 *   os.video.tick()                   -> Boolean   frame() + audio, the call
 *                                                  a player loop makes
 *   os.video.play()/pause()           -> Boolean
 *   os.video.seek(ms)                 -> Boolean   (no-op on live streams)
 *   os.video.stop()                   -> Boolean   stop and rewind
 *   os.video.close()                  -> undefined unload, release the device
 *   os.video.playlist([paths])        -> Boolean   what to keep playing once
 *                                                  the app is hidden (see
 *                                                  below); [] clears it
 *   os.video.path()                   -> String    the clip in the device
 *                                                  ("" when none)
 *   os.video.info()                   -> Object|undefined
 *        { width, height, srcWidth, srcHeight, duration, fps, audio }
 *   os.video.status()                 -> Object|undefined
 *        { position, duration, playing, eos, frames, audioBytes }
 *
 * The picture path is short: the decoder thread in the BDD video device
 * (bdd/bdd_video/) writes RGB565 frames, `frame()` copies the newest
 * one straight into the canvas buffer - there is no intermediate copy and no
 * image decoding in JavaScript.
 *
 * The sound path is the speaker device: the video decoder produces PCM, this
 * file pumps it into the same "/vbus/speaker" os.audio uses (the audio
 * binding hands out its handle), so clips and os.audio.play() share one mixer.
 *
 * Background: when the app is hidden the script is stopped, so the end of a
 * clip would be the end of everything.  os.video.playlist() hands the host
 * the order to continue in: at an end of stream the background tick opens
 * the next entry and plays it, clip after clip, and os.video.path() tells the
 * script which one it found on its way back.
 *
 * Only compiled into the build when CONFIG_JS > 0; on a target without the
 * video device available() simply reports false.
 */

#ifndef JS_BINDINGS_VIDEO_H_
#define JS_BINDINGS_VIDEO_H_

#ifdef __cplusplus
extern "C" {
#endif

/** Register `os.video` on the current realm.
 *  Must be called after jerry_init() and after js_bindings_init() created
 *  `os`.  Nothing is opened until the first open().
 *  @return 0 on success, -1 on failure. */
int js_bindings_video_init(void);

/** Stop playback and give the device back (engine teardown).
 *  A device kept alive by js_bindings_video_keep_alive() survives this call:
 *  the picture buffer is forgotten (the canvas is about to be deleted) but the
 *  clip keeps decoding and its sound keeps playing for the host to pump. */
void js_bindings_video_deinit(void);

/** Keep the video device (and the clip loaded in it) past the engine.
 *  Set before js_engine_deinit() when the app is being hidden: the sound then
 *  continues in the background, fed by js_bindings_video_tick_bg().  The flag
 *  is consumed by the next deinit, like js_bindings_audio_keep_alive(). */
void js_bindings_video_keep_alive(int on);

/** @return 1 when this script loaded a clip of its own.  As with the speaker,
 *  "the device is playing" is not ownership: a hidden clip keeps decoding
 *  while another app runs, and that app must not end up owning it. */
int js_bindings_video_used(void);

/** Same question asked about @p owner (js_engine_owner()) instead of the
 *  script running right now. */
int js_bindings_video_used_for(int owner);

/** Forget everything script @p owner did with the video device: a new
 *  application taking an engine slot starts with no clip and no canvas. */
void js_bindings_video_app_reset(int owner);

/** @return 1 while the clip of @p owner is loaded, playing and not at its end
 *  of stream - asked by owner, not by the script running right now (the
 *  background service and the channel arbiter look at a hidden app). */
int js_bindings_video_sounding_for(int owner);

/** @return 1 while this script's clip is actually producing sound (loaded,
 *  playing, not at its end of stream).  The host uses it to tell "the app on
 *  screen is using the channel" from "it is merely open", so a silent or
 *  paused app does not keep background audio down. */
int js_bindings_video_playing(void);

/** Pump the PCM of a kept clip into the speaker, without touching any canvas.
 *  Called from the host's background tick (sys_sessions_tick()).  Does
 *  nothing when no clip is loaded. */
void js_bindings_video_tick_bg(void);

/** @return 1 while a kept clip is still playing (the device is loaded, not
 *  paused and not at its end).  "The speaker is busy" cannot answer this for a
 *  background clip: its PCM is only queued by the tick itself, so the queue is
 *  empty right after each drain even though the clip is fine. */
int js_bindings_video_bg_alive(void);

/** Give the channel up without losing the clip: freeze the background clip so
 *  its sound stops.  Called by the session layer when a foreground app runs
 *  and when a hidden session with a higher priority takes the speaker.  A
 *  clip a running script owns is left alone. */
void js_bindings_video_suspend_bg(void);

/** Play a clip that js_bindings_video_suspend_bg() froze.  No-op when the
 *  clip was never frozen (it is already playing) or the device is gone.
 *  The speaker is also put back on the decoder's PCM format: the app that
 *  held the channel in the meantime may have left it on a WAV's rate. */
void js_bindings_video_resume_bg(void);

/** Unload the clip and close the device, whoever kept it open. */
void js_bindings_video_halt(void);

#ifdef __cplusplus
}
#endif

#endif /* JS_BINDINGS_VIDEO_H_ */
