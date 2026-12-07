/**
 * @file js_bindings_audio.c
 * `os.audio` - JavaScript access to the BDD speaker device.
 *
 * A script never sees a device path, an ioctl number or waveOut: this file
 * opens "/vbus/speaker" on first use and maps the object onto bdd_spk_*()
 * (bdd/bdd_speaker/).  A board that implements the same BDD device
 * gets the same JavaScript API without touching this file.
 *
 * Playback is asynchronous - play() returns while the mixer is still busy -
 * so a UI loop calls busy() every frame.  busy() is also what keeps a
 * looping track fed: the driver re-queues the WAV whenever the queue runs
 * low (its "DMA half-empty interrupt").  Without a poller a loop simply
 * finishes and stops.
 */

#include "wsn_config.h"

#if (CONFIG_JS > 0)

#include "js_bindings_audio.h"

#include "bdd_speaker.h"

#include "jerryscript.h"

#include "js_background_service.h"
#include "js_engine.h"

#include "wsn_api.h"

#include "fs.h"

#include <string.h>

#define AUDIO_DEF_VOLUME   60

/* One speaker for the whole VM, opened lazily and kept open until the engine
 * is torn down (scripts start and stop it, they do not own it). */
static DEV_OPEN_ID g_audio_fid = DEV_OPEN_ID_INVALID;
static WSN_U32     g_audio_volume = AUDIO_DEF_VOLUME;

/* One record per script (owner 0 = the system/faces, 1..N = the applications
 * of the background service), see js_engine_owner().
 *
 * used: 1 = this script put a sound on the device (or took it over from a
 * background app when it was resumed).  The host asks before hiding an app:
 * "the speaker is busy" is not the same thing as "this app owns the speaker" -
 * a hidden music app keeps the device busy while the user visits another
 * mini-program, and that one must not be recorded as its owner.
 *
 * keep: 1 = the device outlives this script (the old hide-the-app path).
 * Resident applications never set it: the engine is not torn down while they
 * run, and their frames feed the device themselves. */
#define AUDIO_OWNERS  JS_ENGINE_OWNER_MAX
static int g_audio_used[AUDIO_OWNERS];
static int g_audio_keep[AUDIO_OWNERS];

/* What is on the device right now, so a hidden app's track can be put back
 * after somebody else took the channel: the session layer keeps this path in
 * its record and calls js_bindings_audio_play_track() when the app becomes
 * the top background app again.  A tone or a stop replaces the queue and
 * therefore clears it.  It describes the *device*, not the script, so a new
 * engine does not reset it. */
static char g_audio_track[FS_MAX_PATH];
static int  g_audio_track_loop;

/* The host's channel arbiter (sys_sessions.c), told before a sound of the
 * app on screen is queued: background sessions have to be stopped first, or
 * their track would sit in the mixer behind the new sound (or, worse, keep
 * a video's PCM flowing at the wrong rate).  Host configuration, not script
 * state: it survives engine restarts.  Claimed by play()/tone() and by
 * os.video's first PCM (js_bindings_audio_claim()). */
static void (*g_claim_cb)(int sounding);

/*----------------------------------------------------------------------------
 * Helpers
 *--------------------------------------------------------------------------*/
/* Index of the script the bindings act for right now. */
static int owner_idx(void)
{
    int o = js_engine_owner();

    if (o < 0 || o >= AUDIO_OWNERS)
    {
        o = JS_ENGINE_OWNER_SYSTEM;
    }
    return o;
}

static void track_record(const char *path, int loop)
{
    if (path == NULL || path[0] == '\0')
    {
        g_audio_track[0]   = '\0';
        g_audio_track_loop = 0;
        return;
    }
    strncpy(g_audio_track, path, sizeof(g_audio_track) - 1);
    g_audio_track[sizeof(g_audio_track) - 1] = '\0';
    g_audio_track_loop = loop ? 1 : 0;
}

static int audio_ensure(void)
{
    if (g_audio_fid != DEV_OPEN_ID_INVALID)
    {
        return 1;
    }
    if (bdd_spk_open(&g_audio_fid) != WSN_ERR_NON)
    {
        g_audio_fid = DEV_OPEN_ID_INVALID;
        wsn_printf("[js] os.audio: /vbus/speaker is not available\r\n");
        return 0;
    }
    (void)bdd_spk_set_volume(g_audio_fid, g_audio_volume);
    return 1;
}

/* Copy args[index] into `out' when it is a string.  Paths longer than the
 * device filesystem limit are rejected rather than truncated. */
static int arg_path(const jerry_value_t args[], jerry_length_t count,
                    jerry_length_t index, char *out, size_t size)
{
    jerry_value_t s;
    jerry_size_t   len;

    if (index >= count || !jerry_value_is_string(args[index]))
    {
        return 0;
    }
    s = jerry_value_to_string(args[index]);
    len = jerry_string_size(s, JERRY_ENCODING_UTF8);
    if ((size_t)len + 1 > size)
    {
        jerry_value_free(s);
        return 0;
    }
    if (len > 0)
    {
        jerry_string_to_buffer(s, JERRY_ENCODING_UTF8, (jerry_char_t *)out, len);
    }
    out[len] = '\0';
    jerry_value_free(s);
    return 1;
}

static double arg_number(const jerry_value_t args[], jerry_length_t count,
                         jerry_length_t index, double fallback)
{
    if (index >= count || !jerry_value_is_number(args[index]))
    {
        return fallback;
    }
    return jerry_value_as_number(args[index]);
}

/*----------------------------------------------------------------------------
 * os.audio.available()
 *--------------------------------------------------------------------------*/
static jerry_value_t audio_available(const jerry_call_info_t *ci,
                                     const jerry_value_t args[],
                                     const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;
    return jerry_boolean(audio_ensure() != 0);
}

/*----------------------------------------------------------------------------
 * os.audio.seek(ms) -> Boolean
 *
 * 把正在循环播放的曲目挪到第 ms 毫秒。进度条这类控件用它跟手；下一轮
 * 循环仍从曲目开头开始。只在 os.audio.play(path, true) 之后有效。
 *--------------------------------------------------------------------------*/
static jerry_value_t audio_seek(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    double ms = 0;

    (void)ci;

    if (g_audio_fid == DEV_OPEN_ID_INVALID || count < 1 ||
        !jerry_value_is_number(args[0]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "os.audio.seek(ms): number expected");
    }
    ms = jerry_value_as_number(args[0]);
    if (ms < 0)
    {
        ms = 0;
    }
    return jerry_boolean(bdd_spk_seek(g_audio_fid, (WSN_U32)ms) == WSN_ERR_NON);
}

/*----------------------------------------------------------------------------
 * os.audio.play(path[, loop]) -> Boolean
 *--------------------------------------------------------------------------*/
static jerry_value_t audio_play(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    char path[FS_MAX_PATH];
    int  loop = 0;
    int  ok;

    (void)ci;

    if (!arg_path(args, count, 0, path, sizeof(path)))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "os.audio.play(path[, loop]): string expected");
    }
    if (count >= 2 && jerry_value_is_boolean(args[1]))
    {
        loop = jerry_value_is_true(args[1]) ? 1 : 0;
    }
    if (!js_bg_focus())
    {
        /* A background application whose channel the one on screen took: its
         * frames keep running, its sound waits (sys.audioFocus() tells the
         * script).  Reporting "no" also stops a retry loop from fighting. */
        return jerry_boolean(false);
    }
    if (!audio_ensure())
    {
        return jerry_boolean(false);
    }
    /* The app on screen takes the channel: a hidden app's track (or a frozen
     * clip) is stopped before this one is queued. */
    js_bindings_audio_claim(1);

    ok = loop ? bdd_spk_play_loop(g_audio_fid, path)
              : bdd_spk_play(g_audio_fid, path);
    if (ok == WSN_ERR_NON)
    {
        g_audio_used[owner_idx()] = 1;
        /* Remembered even for a one-shot: if the app is hidden while it is
         * still sounding, the host records the track and keeps feeding it. */
        track_record(path, loop);
    }
    return jerry_boolean(ok == WSN_ERR_NON);
}

/*----------------------------------------------------------------------------
 * os.audio.stop()
 *--------------------------------------------------------------------------*/
static jerry_value_t audio_stop(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;

    /* A background application that lost the channel must not stop the
     * device: what is on it belongs to the app in front now.  It only
     * forgets its own track. */
    if (js_bg_focus() && g_audio_fid != DEV_OPEN_ID_INVALID)
    {
        (void)bdd_spk_stop(g_audio_fid);
    }
    g_audio_used[owner_idx()] = 0;
    track_record(NULL, 0);
    return jerry_undefined();
}

/*----------------------------------------------------------------------------
 * os.audio.tone(hz[, ms]) -> Boolean
 *--------------------------------------------------------------------------*/
static jerry_value_t audio_tone(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    double hz;
    double ms;

    (void)ci;

    if (count < 1 || !jerry_value_is_number(args[0]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "os.audio.tone(hz[, ms]): number expected");
    }
    hz = jerry_value_as_number(args[0]);
    ms = arg_number(args, count, 1, 150.0);
    if (!(hz > 0.0) || !(ms > 0.0))
    {
        return jerry_boolean(false);
    }
    if (!js_bg_focus())
    {
        return jerry_boolean(false);    /* muted in the background, see play() */
    }
    if (!audio_ensure())
    {
        return jerry_boolean(false);
    }
    js_bindings_audio_claim(1);     /* same rule as play(): the beep wins */
    {
        WSN_ERR_NO err = bdd_spk_tone(g_audio_fid, (WSN_U32)hz, (WSN_U32)ms);

        if (err == WSN_ERR_NON)
        {
            g_audio_used[owner_idx()] = 1;
            /* A beep replaces whatever track was queued (and cannot be
             * resumed - there is nothing to start it from again). */
            track_record(NULL, 0);
        }
        return jerry_boolean(err == WSN_ERR_NON);
    }
}

/*----------------------------------------------------------------------------
 * os.audio.busy() -> Boolean
 *--------------------------------------------------------------------------*/
static jerry_value_t audio_busy(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;

    if (g_audio_fid == DEV_OPEN_ID_INVALID)
    {
        return jerry_boolean(false);
    }
    /* Also the call that refills a looping track (see the driver). */
    return jerry_boolean(bdd_spk_busy(g_audio_fid) != 0);
}

/*----------------------------------------------------------------------------
 * os.audio.volume([percent]) -> Number
 *--------------------------------------------------------------------------*/
static jerry_value_t audio_volume(const jerry_call_info_t *ci,
                                  const jerry_value_t args[],
                                  const jerry_length_t count)
{
    (void)ci;

    if (count >= 1 && jerry_value_is_number(args[0]))
    {
        double v = jerry_value_as_number(args[0]);

        if (v < 0.0)   v = 0.0;
        if (v > 100.0) v = 100.0;
        g_audio_volume = (WSN_U32)v;
        if (g_audio_fid != DEV_OPEN_ID_INVALID)
        {
            (void)bdd_spk_set_volume(g_audio_fid, g_audio_volume);
        }
    }
    return jerry_number((double)g_audio_volume);
}

/*----------------------------------------------------------------------------
 * Registration
 *--------------------------------------------------------------------------*/
static int set_fn(jerry_value_t obj, const char *name,
                  jerry_external_handler_t handler)
{
    jerry_value_t fn = jerry_function_external(handler);
    jerry_value_t rc = jerry_object_set_sz(obj, name, fn);
    int ok = jerry_value_is_exception(rc) ? 0 : 1;

    jerry_value_free(rc);
    jerry_value_free(fn);
    return ok;
}

int js_bindings_audio_init(void)
{
    jerry_value_t global;
    jerry_value_t os_obj;
    jerry_value_t audio;
    int ok = 1;

    /* A new script has not touched the speaker yet, and it owns it: unless
     * the host keeps it alive on the way out (background track), teardown
     * stops and closes it.  Clearing the flag matters - the previous engine
     * may have left it set when its app was hidden, and a later app that is
     * *ended* must not inherit that and leave a track looping with nobody
     * to feed it. */
    g_audio_used[owner_idx()] = 0;
    g_audio_keep[owner_idx()] = 0;
    /* g_audio_track is *not* cleared: it describes the device, and a track a
     * hidden app left looping is still there (the session layer may restart
     * it the moment this script goes away again). */

    global = jerry_current_realm();
    os_obj = jerry_object_get_sz(global, "os");   /* created by js_bindings_init() */
    audio  = jerry_object();

    ok = set_fn(audio, "available", audio_available) && ok;
    ok = set_fn(audio, "play",      audio_play)      && ok;
    ok = set_fn(audio, "stop",      audio_stop)      && ok;
    ok = set_fn(audio, "seek",      audio_seek)      && ok;
    ok = set_fn(audio, "tone",      audio_tone)      && ok;
    ok = set_fn(audio, "busy",      audio_busy)      && ok;
    ok = set_fn(audio, "volume",    audio_volume)    && ok;

    if (ok)
    {
        jerry_value_t rc = jerry_object_set_sz(os_obj, "audio", audio);
        ok = jerry_value_is_exception(rc) ? 0 : 1;
        jerry_value_free(rc);
    }

    jerry_value_free(audio);
    jerry_value_free(os_obj);
    jerry_value_free(global);
    return ok ? 0 : -1;
}

DEV_OPEN_ID js_bindings_audio_device(void)
{
    if (!audio_ensure())
    {
        return DEV_OPEN_ID_INVALID;
    }
    return g_audio_fid;
}

void js_bindings_audio_keep_alive(int on)
{
    g_audio_keep[owner_idx()] = on ? 1 : 0;
}

void js_bindings_audio_adopt(void)
{
    g_audio_used[owner_idx()] = 1;
}

int js_bindings_audio_used(void)
{
    return g_audio_used[owner_idx()];
}

int js_bindings_audio_used_for(int owner)
{
    if (owner < 0 || owner >= AUDIO_OWNERS)
    {
        return 0;
    }
    return g_audio_used[owner];
}

void js_bindings_audio_app_reset(int owner)
{
    if (owner < 0 || owner >= AUDIO_OWNERS)
    {
        return;
    }
    g_audio_used[owner] = 0;
    g_audio_keep[owner] = 0;
}

int js_bindings_audio_sounding_for(int owner)
{
    if (owner < 0 || owner >= AUDIO_OWNERS || !g_audio_used[owner])
    {
        return 0;
    }
    return js_bindings_audio_tick();
}

const char *js_bindings_audio_track(int *loop)
{
    if (loop != NULL)
    {
        *loop = g_audio_track_loop;
    }
    return (g_audio_track[0] != '\0') ? g_audio_track : NULL;
}

int js_bindings_audio_play_track(const char *path)
{
    if (path == NULL || path[0] == '\0' || !audio_ensure())
    {
        return 0;
    }
    if (bdd_spk_play_loop(g_audio_fid, path) != WSN_ERR_NON)
    {
        track_record(NULL, 0);
        return 0;
    }
    track_record(path, 1);
    return 1;
}

void js_bindings_audio_set_claim_cb(void (*cb)(int sounding))
{
    g_claim_cb = cb;
}

void js_bindings_audio_claim(int sounding)
{
    if (g_claim_cb != NULL)
    {
        g_claim_cb(sounding);
    }
}

void js_bindings_audio_release(void)
{
    /* The sound this script put on the device is over.  The device is silent
     * at this moment (that is how the host noticed), so the track record goes
     * with it: the next thing played - a background track the ladder puts
     * back - records itself. */
    g_audio_used[owner_idx()] = 0;
    track_record(NULL, 0);
}

void js_bindings_audio_suspend(void)
{
    /* The device stays open (a foreground app or the next background owner is
     * about to use it); only what is queued goes.  This is the channel being
     * yielded, not the app being closed: the session keeps its claim and the
     * track path, and the ladder puts it back later. */
    if (g_audio_fid != DEV_OPEN_ID_INVALID)
    {
        (void)bdd_spk_stop(g_audio_fid);
    }
    track_record(NULL, 0);
}

int js_bindings_audio_tick(void)
{
    if (g_audio_fid == DEV_OPEN_ID_INVALID)
    {
        return 0;
    }
    /* busy() is also the refill call (see the file comment): asking from the
     * main loop is what keeps a looping track alive without a script. */
    return (bdd_spk_busy(g_audio_fid) != 0) ? 1 : 0;
}

void js_bindings_audio_halt(void)
{
    g_audio_keep[owner_idx()] = 0;
    g_audio_used[owner_idx()] = 0;
    if (g_audio_fid != DEV_OPEN_ID_INVALID)
    {
        (void)bdd_spk_stop(g_audio_fid);
        (void)bdd_spk_close(g_audio_fid);
        g_audio_fid = DEV_OPEN_ID_INVALID;
    }
    track_record(NULL, 0);
    g_audio_volume = AUDIO_DEF_VOLUME;
}

void js_bindings_audio_deinit(void)
{
    if (g_audio_keep[owner_idx()])
    {
        /* Hidden app with audio still playing: the device stays open and the
         * session layer owns the poll from here on. */
        g_audio_keep[owner_idx()] = 0;
        return;
    }
    js_bindings_audio_halt();
}

#endif /* CONFIG_JS */
