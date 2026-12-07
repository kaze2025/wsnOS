/**
 * @file js_bindings_video.c
 * `os.video` - video playback for JavaScript mini-programs.
 *
 * The object is a thin wrapper over the BDD video device
 * (bdd/bdd_video/, "/vbus/video").  The device decodes on its own
 * threads and keeps the newest picture in RGB565; this file only
 *
 *   - sizes the picture to the script's lv.canvas() (ioctl BOX before LOAD),
 *   - copies the newest frame straight into the canvas buffer (ioctl GRAB
 *     with the canvas stride) and invalidates the widget,
 *   - pumps the decoded PCM into the speaker device os.audio already owns
 *     (ioctl AUDIO + bdd_spk_write), keeping the queue short so the write
 *     never blocks the UI loop,
 *   - keeps a hidden app's playlist going: at the end of a clip the script
 *     is no longer there to open the next one, so the host's background tick
 *     walks os.video.playlist() itself (js_bindings_video_tick_bg()).
 *
 * Everything is called from the JavaScript task; the device does its work on
 * its decoder threads, so a 30 fps clip costs the UI loop a memcpy per frame.
 */

#include "wsn_config.h"

#if (CONFIG_JS > 0)

#include "js_bindings_video.h"

#include "js_bindings_audio.h"
#include "js_bindings_lvgl.h"

#include "bdd_video.h"
#include "bdd_speaker.h"

#include "jerryscript.h"

#include "js_background_service.h"
#include "js_engine.h"

#include "wsn_api.h"

#include "fs.h"

#include <string.h>

/* What the video device decodes audio to (see bdd_video.h). */
#define VIDEO_PCM_RATE      22050u
#define VIDEO_PCM_CHANNELS  1u
#define VIDEO_PCM_BITS      16u

#define VIDEO_PCM_CHUNK     2048u   /* bytes pulled from the device at once */
#define VIDEO_PCM_QUEUE     8192u   /* keep at most ~186 ms queued          */
#define VIDEO_PCM_ROUNDS    8       /* chunks per tick at most              */

/* One device for the whole VM: scripts open clips, they do not own the
 * hardware.  The speaker belongs to os.audio; we borrow its handle. */
static DEV_OPEN_ID  g_video_fid = DEV_OPEN_ID_INVALID;
static bdd_vid_info_t g_info;
static int          g_loaded;

/* 1 = the clip was frozen by the channel arbiter (a foreground app, or a
 * background session with a higher priority, has the speaker) rather than by
 * the user.  A frozen clip counts as alive for the session layer and is
 * played again when its own session gets the channel back. */
static int          g_bg_frozen;

/* 1 = os.video.open(canvas, path, false)：片段刚打开，但用户要的是暂停的
 * 状态。设备这样才能解出第一帧，所以让它先跑一会儿 —— 期间 PCM 抽掉丢
 * 弃、不占通道、不重调混音器（一个还没出声的片段不该把别人正在放的声音
 * 打断），第一帧拷进画布之后立刻 bdd_vid_pause()（见 video_frame）。 */
static int          g_start_paused;

/* What the device has loaded, for os.video.path() ("". none). */
static char         g_path[FS_MAX_PATH];

/* The playlist the script wants played while it is not running.  A hidden
 * clip stops at its end of stream, and the script that would open the next
 * one has been stopped: the host walks this list instead, so the sound keeps
 * going from clip to clip (see js_bindings_video_tick_bg()). */
#define VIDEO_CHAIN_MAX 8
static char         g_chain[VIDEO_CHAIN_MAX][FS_MAX_PATH];
static int          g_chain_count;
static int          g_chain_idx;        /* the entry g_path came from */

/* Where the picture goes: an lv.canvas() buffer, valid while the widget lives. */
#define VIDEO_OWNERS  JS_ENGINE_OWNER_MAX

/* Per script (owner 0 = system/faces, 1..N = applications, see
 * js_engine_owner()).  "The device has a clip in it" is not the same as "this
 * app started it" - a hidden clip keeps decoding while another app runs - so
 * every application carries its own used/keep flag and its own canvas.
 *
 * used: this script loaded/plays a clip.
 * keep: the device outlives this script (the old hide-the-app path; resident
 *       applications never set it - the engine stays up for them). */
typedef struct
{
    int      used;
    int      keep;
    int      canvas;
    WSN_U8  *canvas_px;
    int      canvas_w;
    int      canvas_h;
    int      canvas_stride;
    WSN_U32  shown_seq;
} vid_own_t;

static vid_own_t  g_vown[VIDEO_OWNERS];

/** 1 while the clip's PCM is actually going to the speaker.  A clip keeps
 *  decoding in the background even when another application has the channel,
 *  in which case its samples are drained and dropped (video_pump_audio()) -
 *  that clip is running, but it is not sounding, and code that arbitrates
 *  the channel (the host's may_sound(), the control centre's green dots)
 *  must not count it as holding it. */
static int          g_vid_audible;

static WSN_U8       g_pcm[VIDEO_PCM_CHUNK];

/* Record of the script the bindings act for right now. */
static vid_own_t *own(void)
{
    int o = js_engine_owner();

    if (o < 0 || o >= VIDEO_OWNERS)
    {
        o = JS_ENGINE_OWNER_SYSTEM;
    }
    return &g_vown[o];
}

/*----------------------------------------------------------------------------
 * Helpers
 *--------------------------------------------------------------------------*/
static int arg_int(const jerry_value_t args[], jerry_length_t count,
                   jerry_length_t index, int fallback)
{
    if (index >= count || !jerry_value_is_number(args[index]))
    {
        return fallback;
    }
    return (int)jerry_value_as_number(args[index]);
}

/* Copy args[index] into `out' when it is a string; reject over-long paths. */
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

static int video_ensure(void)
{
    if (g_video_fid != DEV_OPEN_ID_INVALID)
    {
        return 1;
    }
    if (bdd_vid_open(&g_video_fid) != WSN_ERR_NON)
    {
        g_video_fid = DEV_OPEN_ID_INVALID;
        wsn_printf("[js] os.video: /vbus/video is not available\r\n");
        return 0;
    }
    g_loaded = 0;
    return 1;
}

static void video_forget_canvas(void)
{
    own()->canvas        = 0;
    own()->canvas_px     = NULL;
    own()->canvas_w      = 0;
    own()->canvas_h      = 0;
    own()->canvas_stride = 0;
    own()->shown_seq     = 0;
}

/* The speaker is one mixer with one format at a time, and os.audio() points it
 * at the WAV it plays (the music app's is 16 kHz mono).  That outlives the
 * WAV: a clip frozen while another app held the channel, or one taken over
 * after the music player, finds the mixer still on the other app's rate, and
 * 22050 Hz PCM written into it comes out slowed down until something reloads
 * the clip (a full os.video.open(canvas, path) did that, an adopt did not).
 * Put the decoder's layout back before every write.  The driver returns at
 * once when the format already matches, so this is cheap on the normal path
 * and only drops stale queued samples when it really has to change. */
static void video_use_audio_format(void)
{
    DEV_OPEN_ID spk;

    if (!g_loaded || g_info.audio_rate == 0)
    {
        return;
    }
    /* Only the application that has the channel may retune the mixer: the
     * call drops whatever is queued in it, so a clip decoding in the
     * background (its PCM is drained anyway, see js_bindings_video_audio_*)
     * must leave the speaker on the audible app's layout - including when its
     * playlist steps to the next clip.  When the channel comes back the pump
     * retunes right before the first sample it actually writes. */
    if (!js_bg_focus())
    {
        return;
    }
    spk = js_bindings_audio_device();
    if (spk != DEV_OPEN_ID_INVALID)
    {
        (void)bdd_spk_set_format(spk, VIDEO_PCM_RATE, VIDEO_PCM_CHANNELS,
                                 VIDEO_PCM_BITS);
    }
}

/* 设备里这一段此刻在放吗？（不看是谁驱动的：帧泵用它决定要不要往喇叭里
 * 写声音，后台阶梯泵用它判断片段是否还活着。） */
static int video_device_playing(void)
{
    bdd_vid_status_t st;

    if (!g_loaded || g_video_fid == DEV_OPEN_ID_INVALID)
    {
        return 0;
    }
    if (bdd_vid_status(g_video_fid, &st) != WSN_ERR_NON)
    {
        return 0;
    }
    return (st.playing && !st.eos) ? 1 : 0;
}

/* Move whatever the device has decoded into the speaker, but only while the
 * queue is short: a producer faster than real time then never blocks.
 *
 * While another application owns the speaker (a backgrounded clip, or a
 * resident one that lost the channel to the app on screen) the PCM is still
 * collected - a decoder whose audio nobody drains stalls the picture too -
 * but dropped instead of written. */
static void video_pump_audio(void)
{
    DEV_OPEN_ID spk;
    WSN_U32     queued = 0;
    int         rounds;

    if (!g_loaded || g_info.audio_rate == 0)
    {
        return;
    }
    spk = js_bindings_audio_device();
    if (spk == DEV_OPEN_ID_INVALID)
    {
        return;
    }
    /* 首帧还没到（打开即暂停），或者脚本自己把片段暂停了：和"通道不在手上"
     * 一样把 PCM 抽掉，只是这里连占用与重调都不做 —— 一个暂停着的片段不该
     * 出声。暂停发生在第一帧拷进画布之后，设备队列里可能还留着几百毫秒的
     * PCM，只有脚本驱动的片段才这样判断（后台阶梯泵自己管状态，own() 不是
     * 前台脚本）。 */
    if (g_start_paused || (own()->used && !video_device_playing()) ||
        !js_bg_focus())
    {
        g_vid_audible = 0;
        for (rounds = 0; rounds < VIDEO_PCM_ROUNDS; rounds++)
        {
            bdd_vid_audio_t pcm;

            pcm.dst = g_pcm;
            pcm.len = (WSN_U32)sizeof(g_pcm);
            pcm.got = 0;
            if (bdd_vid_audio(g_video_fid, &pcm) != WSN_ERR_NON || pcm.got == 0)
            {
                break;
            }
        }
        return;
    }
    if (bdd_spk_queue(spk, &queued) != WSN_ERR_NON)
    {
        return;
    }
    for (rounds = 0; rounds < VIDEO_PCM_ROUNDS && queued < VIDEO_PCM_QUEUE; rounds++)
    {
        bdd_vid_audio_t pcm;

        pcm.dst = g_pcm;
        pcm.len = (WSN_U32)sizeof(g_pcm);
        pcm.got = 0;
        if (bdd_vid_audio(g_video_fid, &pcm) != WSN_ERR_NON || pcm.got == 0)
        {
            break;
        }
        if (rounds == 0)
        {
            /* About to write PCM, so the mixer must be on the decoder's
             * layout - and retuning it drops whatever was queued in it.  The
             * app on screen therefore takes the channel *before* the switch,
             * or the background track vanishes with nobody recorded as having
             * asked for it and the ladder later calls it "ended (queue
             * empty)".  Only a clip that actually delivers samples gets here:
             * a paused or drained one holds nothing.  The background ladder
             * pumps with own()->used == 0 and claims nothing - it *is* the
             * background. */
            if (own()->used)
            {
                js_bindings_audio_claim(js_bindings_video_playing() ? 1 : 0);
            }
            video_use_audio_format();
        }
        if (bdd_spk_write(spk, g_pcm, pcm.got) != WSN_ERR_NON)
        {
            break;
        }
        g_vid_audible = 1;
        queued += pcm.got;
    }
}

/*----------------------------------------------------------------------------
 * os.video.available()
 *--------------------------------------------------------------------------*/
static jerry_value_t video_available(const jerry_call_info_t *ci,
                                     const jerry_value_t args[],
                                     const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;
    return jerry_boolean(video_ensure() != 0);
}

/*----------------------------------------------------------------------------
 * os.video.open(canvas[, path]) -> Boolean
 *--------------------------------------------------------------------------*/
static jerry_value_t video_open(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    char  path[FS_MAX_PATH];
    void *px;
    int   w = 0, h = 0, stride = 0;

    (void)ci;

    if (count < 1 || !jerry_value_is_number(args[0]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "os.video.open(canvas[, path]): canvas handle expected");
    }
    own()->canvas = (int)jerry_value_as_number(args[0]);
    px = js_bindings_lvgl_canvas_data(own()->canvas, &w, &h, &stride);
    if (px == NULL)
    {
        video_forget_canvas();
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "os.video.open(): the handle is not an lv.canvas()");
    }
    own()->canvas_px     = (WSN_U8 *)px;
    own()->canvas_w      = w;
    own()->canvas_h      = h;
    own()->canvas_stride = stride;
    own()->shown_seq     = 0;

    if (!video_ensure())
    {
        return jerry_boolean(false);
    }
    /* The device fits the picture into this box and never changes it, so the
     * canvas size is exactly what a frame costs. */
    if (bdd_vid_box(g_video_fid, (WSN_U32)w, (WSN_U32)h) != WSN_ERR_NON)
    {
        return jerry_boolean(false);
    }

    if (count < 2 || !jerry_value_is_string(args[1]))
    {
        /* Canvas only.  A clip may already be in the device - one a hidden
         * app left playing: the script takes it over rather than reloading,
         * so it belongs to this run from now on. */
        if (g_loaded)
        {
            own()->used = 1;
            own()->keep = 0;
            g_bg_frozen  = 0;          /* the script drives it from now on */
            /* It is the app on screen's clip now: its sound outranks the
             * background sessions that may have been playing meanwhile - but
             * only when it is actually playing.  A paused clip is not
             * sounding and has no business taking the channel (or retuning
             * the mixer, which drops whatever the background queued). */
            if (g_info.audio_rate != 0 && js_bindings_video_playing())
            {
                js_bindings_audio_claim(0);
                video_use_audio_format();
            }
        }
        return jerry_boolean(true);            /* canvas prepared, no clip */
    }
    if (!arg_path(args, count, 1, path, sizeof(path)))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "os.video.open(): path is too long");
    }
    g_loaded  = 0;
    g_path[0] = '\0';              /* LOAD unloads the old clip either way */
    if (bdd_vid_load(g_video_fid, path) != WSN_ERR_NON)
    {
        wsn_printf("[js] os.video: cannot play '%s'\r\n", path);
        return jerry_boolean(false);
    }
    if (bdd_vid_info(g_video_fid, &g_info) != WSN_ERR_NON)
    {
        return jerry_boolean(false);
    }
    g_loaded     = 1;
    own()->used = 1;
    /* On screen, the script owns the device: hide it and the host says
     * otherwise before teardown. */
    own()->keep = 0;
    g_bg_frozen  = 0;
    strncpy(g_path, path, sizeof(g_path) - 1);
    g_path[sizeof(g_path) - 1] = '\0';
    /* Keep the background playlist in step with what the script plays: the
     * next hidden clip is the one after this entry. */
    {
        int i;

        for (i = 0; i < g_chain_count; i++)
        {
            if (strcmp(g_chain[i], g_path) == 0)
            {
                g_chain_idx = i;
                break;
            }
        }
    }

    /* 第三段参数可选：false = 打开但不播放（首次打开默认暂停）。这时先不
     * 碰通道 —— 占用与重调都是"要出声"的动作，而一个暂停的片段还在等用户
     * 按播放。设备照样开跑（否则解不出第一帧），第一帧进画布后由
     * video_frame() 按下暂停。 */
    {
        int autoplay = 1;

        if (count >= 3 && jerry_value_is_boolean(args[2]))
        {
            autoplay = jerry_value_is_true(args[2]) ? 1 : 0;
        }
        g_start_paused = autoplay ? 0 : 1;
    }

    /* A clip with sound takes the audible channel from the background - tell
     * the host before the mixer is retuned, since the retune drops whatever
     * the background had queued anyway. */
    if (!g_start_paused && g_info.audio_rate != 0)
    {
        js_bindings_audio_claim(0);     /* reserved until its PCM arrives */
    }
    /* A fresh clip may have a different audio layout, and the speaker may have
     * been left on another app's WAV rate: tune it before the first sample. */
    if (!g_start_paused)
    {
        video_use_audio_format();
    }
    if (bdd_vid_play(g_video_fid) != WSN_ERR_NON)
    {
        g_start_paused = 0;
        return jerry_boolean(false);
    }
    return jerry_boolean(true);
}

/*----------------------------------------------------------------------------
 * os.video.frame() -> Boolean
 *--------------------------------------------------------------------------*/
static jerry_value_t video_frame(const jerry_call_info_t *ci,
                                 const jerry_value_t args[],
                                 const jerry_length_t count)
{
    bdd_vid_grab_t g;

    (void)ci; (void)args; (void)count;

    if (!g_loaded || own()->canvas_px == NULL)
    {
        return jerry_boolean(false);
    }
    g.dst     = own()->canvas_px;
    g.dst_len = (WSN_U32)(own()->canvas_stride * (own()->canvas_h - 1) + own()->canvas_w * 2);
    g.stride  = (WSN_U32)own()->canvas_stride;
    g.seq     = own()->shown_seq;
    g.copied  = 0;
    if (bdd_vid_grab(g_video_fid, &g) != WSN_ERR_NON || g.copied == 0)
    {
        return jerry_boolean(false);
    }
    own()->shown_seq = g.seq;
    js_bindings_lvgl_canvas_refresh(own()->canvas);
    if (g_start_paused)
    {
        /* 第一帧已经在画布上了：这就是"打开即暂停"要停住的那一帧。 */
        g_start_paused = 0;
        (void)bdd_vid_pause(g_video_fid);
    }
    return jerry_boolean(true);
}

/*----------------------------------------------------------------------------
 * os.video.tick() -> Boolean
 *--------------------------------------------------------------------------*/
static jerry_value_t video_tick(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    jerry_value_t painted = video_frame(ci, args, count);

    (void)ci;
    video_pump_audio();
    return painted;
}

/*----------------------------------------------------------------------------
 * os.video.play() / pause() / stop() / seek(ms) / close()
 *--------------------------------------------------------------------------*/
static jerry_value_t video_play(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;

    if (!g_loaded)
    {
        return jerry_boolean(false);
    }
    g_bg_frozen    = 0;
    g_start_paused = 0;                 /* the user asked for sound */
    if (g_info.audio_rate != 0)
    {
        js_bindings_audio_claim(0);     /* pressing play is taking the channel */
    }
    return jerry_boolean(bdd_vid_play(g_video_fid) == WSN_ERR_NON);
}

static jerry_value_t video_pause(const jerry_call_info_t *ci,
                                 const jerry_value_t args[],
                                 const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;

    if (!g_loaded)
    {
        return jerry_boolean(false);
    }
    g_start_paused = 0;                 /* already happening, or moot */
    (void)bdd_vid_pause(g_video_fid);
    return jerry_boolean(true);
}

static jerry_value_t video_stop(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;

    if (!g_loaded)
    {
        return jerry_boolean(false);
    }
    own()->shown_seq = 0;
    g_start_paused  = 0;
    return jerry_boolean(bdd_vid_stop(g_video_fid) == WSN_ERR_NON);
}

static jerry_value_t video_seek(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    int ms = arg_int(args, count, 0, -1);

    (void)ci;

    if (!g_loaded || ms < 0)
    {
        return jerry_boolean(false);
    }
    return jerry_boolean(bdd_vid_seek(g_video_fid, (WSN_U32)ms) == WSN_ERR_NON);
}

static jerry_value_t video_close(const jerry_call_info_t *ci,
                                 const jerry_value_t args[],
                                 const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;

    js_bindings_video_halt();
    return jerry_undefined();
}

/*----------------------------------------------------------------------------
 * os.video.playlist([paths]) -> Boolean
 *
 * The order to keep playing in while the app is hidden.  The script is
 * stopped when it goes to the background, so it cannot open the next clip
 * itself at the end of one; the host walks this list instead.
 *--------------------------------------------------------------------------*/
static int chain_put(int slot, jerry_value_t value)
{
    jerry_value_t s;
    jerry_size_t   len;

    if (!jerry_value_is_string(value))
    {
        return 0;
    }
    s = jerry_value_to_string(value);
    len = jerry_string_size(s, JERRY_ENCODING_UTF8);
    if ((size_t)len + 1 > sizeof(g_chain[slot]))
    {
        jerry_value_free(s);
        return 0;
    }
    if (len > 0)
    {
        jerry_string_to_buffer(s, JERRY_ENCODING_UTF8,
                               (jerry_char_t *)g_chain[slot], len);
    }
    g_chain[slot][len] = '\0';
    jerry_value_free(s);
    return 1;
}

static jerry_value_t video_playlist(const jerry_call_info_t *ci,
                                    const jerry_value_t args[],
                                    const jerry_length_t count)
{
    jerry_length_t len;
    int            i;

    (void)ci;

    g_chain_count = 0;
    g_chain_idx   = 0;

    if (count < 1 || jerry_value_is_undefined(args[0]) ||
        jerry_value_is_null(args[0]))
    {
        return jerry_boolean(true);             /* cleared */
    }
    if (!jerry_value_is_array(args[0]))
    {
        return jerry_throw_sz(JERRY_ERROR_TYPE,
                              "os.video.playlist(): an array of paths expected");
    }
    len = jerry_array_length(args[0]);
    if (len > VIDEO_CHAIN_MAX)
    {
        return jerry_throw_sz(JERRY_ERROR_RANGE,
                              "os.video.playlist(): at most 8 clips");
    }
    for (i = 0; i < (int)len; i++)
    {
        jerry_value_t v  = jerry_object_get_index(args[0], (jerry_length_t)i);
        int            ok = chain_put(g_chain_count, v);

        jerry_value_free(v);
        if (!ok)
        {
            g_chain_count = 0;
            return jerry_throw_sz(JERRY_ERROR_TYPE,
                                  "os.video.playlist(): every entry must be a "
                                  "path that fits FS_MAX_PATH");
        }
        g_chain_count++;
    }

    /* The clip already in the device may be one of them: the walk starts
     * after it. */
    if (g_loaded)
    {
        for (i = 0; i < g_chain_count; i++)
        {
            if (strcmp(g_chain[i], g_path) == 0)
            {
                g_chain_idx = i;
                break;
            }
        }
    }
    return jerry_boolean(true);
}

/*----------------------------------------------------------------------------
 * os.video.path() -> String
 *
 * What the device has loaded right now ("" when nothing).  A script that
 * comes back from the background uses it to find out which clip the host has
 * been playing for it - the playlist may have moved on.
 *--------------------------------------------------------------------------*/
static jerry_value_t video_path(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    (void)ci; (void)args; (void)count;

    return jerry_string_sz(g_loaded ? g_path : "");
}

/*----------------------------------------------------------------------------
 * os.video.info() / status()
 *--------------------------------------------------------------------------*/
static int put_num(jerry_value_t obj, const char *name, double value)
{
    jerry_value_t v = jerry_number(value);
    jerry_value_t rc = jerry_object_set_sz(obj, name, v);

    jerry_value_free(v);
    if (jerry_value_is_exception(rc))
    {
        jerry_value_free(rc);
        return 0;
    }
    jerry_value_free(rc);
    return 1;
}

static jerry_value_t video_info(const jerry_call_info_t *ci,
                                const jerry_value_t args[],
                                const jerry_length_t count)
{
    jerry_value_t obj;

    (void)ci; (void)args; (void)count;

    if (!g_loaded)
    {
        return jerry_undefined();
    }
    /* Ask the device rather than trusting the snapshot taken at LOAD: the
     * decoder only knows the real frame size (and thus the fitted picture
     * size) once the first sample has been demuxed, which can be slightly
     * different from the estimate behind the load-time snapshot.  A canvas
     * a few rows too small then refuses every frame.  A failed query keeps
     * the snapshot, which is still a usable answer. */
    (void)bdd_vid_info(g_video_fid, &g_info);   /* stale is still usable */
    obj = jerry_object();
    (void)put_num(obj, "width",     (double)g_info.width);
    (void)put_num(obj, "height",    (double)g_info.height);
    (void)put_num(obj, "srcWidth",  (double)g_info.src_width);
    (void)put_num(obj, "srcHeight", (double)g_info.src_height);
    (void)put_num(obj, "duration",  (double)g_info.duration_ms);
    (void)put_num(obj, "fps",       (double)g_info.fps);
    (void)put_num(obj, "audio",     (double)g_info.audio_rate);
    return obj;
}

static jerry_value_t video_status(const jerry_call_info_t *ci,
                                  const jerry_value_t args[],
                                  const jerry_length_t count)
{
    bdd_vid_status_t st;
    jerry_value_t    obj;

    (void)ci; (void)args; (void)count;

    if (!g_loaded || bdd_vid_status(g_video_fid, &st) != WSN_ERR_NON)
    {
        return jerry_undefined();
    }
    obj = jerry_object();
    (void)put_num(obj, "position", (double)st.position_ms);
    (void)put_num(obj, "duration", (double)g_info.duration_ms);
    (void)put_num(obj, "playing",  (double)st.playing);
    (void)put_num(obj, "eos",      (double)st.eos);
    (void)put_num(obj, "frames",   (double)st.frames);
    (void)put_num(obj, "audioBytes", (double)st.audio_bytes);
    return obj;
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

int js_bindings_video_init(void)
{
    jerry_value_t global;
    jerry_value_t os_obj;
    jerry_value_t video;
    int ok = 1;

    /* The canvas of the previous engine is gone whatever the device is doing,
     * and the new script has not loaded anything yet.  The device itself (and
     * a clip a hidden app left playing in it) is left alone. */
    video_forget_canvas();
    own()->used = 0;
    own()->keep = 0;

    global = jerry_current_realm();
    os_obj = jerry_object_get_sz(global, "os");   /* created by js_bindings_init() */
    video  = jerry_object();

    ok = set_fn(video, "available", video_available) && ok;
    ok = set_fn(video, "open",      video_open)      && ok;
    ok = set_fn(video, "frame",     video_frame)     && ok;
    ok = set_fn(video, "tick",      video_tick)      && ok;
    ok = set_fn(video, "play",      video_play)      && ok;
    ok = set_fn(video, "pause",     video_pause)     && ok;
    ok = set_fn(video, "seek",      video_seek)      && ok;
    ok = set_fn(video, "stop",      video_stop)      && ok;
    ok = set_fn(video, "close",     video_close)     && ok;
    ok = set_fn(video, "playlist",  video_playlist)  && ok;
    ok = set_fn(video, "path",      video_path)      && ok;
    ok = set_fn(video, "info",      video_info)      && ok;
    ok = set_fn(video, "status",    video_status)    && ok;

    if (ok)
    {
        jerry_value_t rc = jerry_object_set_sz(os_obj, "video", video);
        ok = jerry_value_is_exception(rc) ? 0 : 1;
        jerry_value_free(rc);
    }

    jerry_value_free(video);
    jerry_value_free(os_obj);
    jerry_value_free(global);
    return ok ? 0 : -1;
}

void js_bindings_video_keep_alive(int on)
{
    own()->keep = on ? 1 : 0;
}

int js_bindings_video_used(void)
{
    return own()->used;
}

int js_bindings_video_used_for(int owner)
{
    if (owner < 0 || owner >= VIDEO_OWNERS)
    {
        return 0;
    }
    return g_vown[owner].used;
}

void js_bindings_video_app_reset(int owner)
{
    if (owner < 0 || owner >= VIDEO_OWNERS)
    {
        return;
    }
    g_vown[owner].used          = 0;
    g_vown[owner].keep          = 0;
    g_vown[owner].canvas        = 0;
    g_vown[owner].canvas_px     = NULL;
    g_vown[owner].canvas_w      = 0;
    g_vown[owner].canvas_h      = 0;
    g_vown[owner].canvas_stride = 0;
    g_vown[owner].shown_seq     = 0;
}

int js_bindings_video_sounding_for(int owner)
{
    bdd_vid_status_t st;

    if (!g_loaded || g_video_fid == DEV_OPEN_ID_INVALID ||
        owner < 0 || owner >= VIDEO_OWNERS || !g_vown[owner].used)
    {
        return 0;
    }
    /* A clip whose PCM is being drained (another app has the speaker) is
     * running but silent: it must not count as holding the channel. */
    if (!g_vid_audible)
    {
        return 0;
    }
    if (bdd_vid_status(g_video_fid, &st) != WSN_ERR_NON)
    {
        return 0;
    }
    return (st.playing && !st.eos) ? 1 : 0;
}

int js_bindings_video_playing(void)
{
    bdd_vid_status_t st;

    if (!g_loaded || !own()->used || g_video_fid == DEV_OPEN_ID_INVALID)
    {
        return 0;
    }
    if (bdd_vid_status(g_video_fid, &st) != WSN_ERR_NON)
    {
        return 0;
    }
    return (st.playing && !st.eos) ? 1 : 0;
}

/* The clip in the device has ended and the app is hidden: open the next one
 * from the playlist itself.  A single-entry list loops that clip; a list
 * whose every entry fails leaves nothing loaded, which ends the session (the
 * caller sees bg_alive() turn false and releases the device). */
static void video_chain_next(void)
{
    int i;

    g_loaded    = 0;
    g_vid_audible = 0;
    g_path[0]   = '\0';

    for (i = 0; i < g_chain_count; i++)
    {
        g_chain_idx = (g_chain_idx + 1) % g_chain_count;

        if (bdd_vid_load(g_video_fid, g_chain[g_chain_idx]) != WSN_ERR_NON)
        {
            continue;
        }
        if (bdd_vid_info(g_video_fid, &g_info) != WSN_ERR_NON ||
            bdd_vid_play(g_video_fid) != WSN_ERR_NON)
        {
            (void)bdd_vid_unload(g_video_fid);
            continue;
        }
        strncpy(g_path, g_chain[g_chain_idx], sizeof(g_path) - 1);
        g_path[sizeof(g_path) - 1] = '\0';
        g_loaded = 1;
        /* The next clip need not share the previous one's audio layout, and
         * the mixer may not even be on ours any more. */
        video_use_audio_format();
        return;
    }
}

void js_bindings_video_tick_bg(void)
{
    bdd_vid_status_t st;

    if (!g_loaded || g_video_fid == DEV_OPEN_ID_INVALID)
    {
        return;
    }
    /* The script that would open the next clip has been stopped: play the
     * list in its place.  Only at a real end of stream - a clip the user
     * paused must stay paused. */
    if (g_chain_count > 0 &&
        bdd_vid_status(g_video_fid, &st) == WSN_ERR_NON && st.eos)
    {
        video_chain_next();
    }
    if (!g_loaded)
    {
        return;
    }
    /* Sound only: there is no canvas while the app is hidden, and the frames
     * the decoder produces in the meantime are simply never collected. */
    video_pump_audio();
}

int js_bindings_video_bg_alive(void)
{
    bdd_vid_status_t st;

    if (!g_loaded || g_video_fid == DEV_OPEN_ID_INVALID)
    {
        return 0;
    }
    if (bdd_vid_status(g_video_fid, &st) != WSN_ERR_NON)
    {
        return 0;
    }
    return (st.eos || !st.playing) ? 0 : 1;
}

void js_bindings_video_suspend_bg(void)
{
    bdd_vid_status_t st;

    /* A script that owns the clip is driving it, not the backgrounds. */
    if (!g_loaded || g_video_fid == DEV_OPEN_ID_INVALID || own()->used)
    {
        return;
    }
    if (bdd_vid_status(g_video_fid, &st) != WSN_ERR_NON)
    {
        return;
    }
    if (st.playing && !st.eos)
    {
        (void)bdd_vid_pause(g_video_fid);
        g_bg_frozen = 1;
    }
}

void js_bindings_video_resume_bg(void)
{
    if (!g_bg_frozen)
    {
        return;
    }
    g_bg_frozen = 0;
    if (g_loaded && g_video_fid != DEV_OPEN_ID_INVALID)
    {
        /* The app that held the speaker in the meantime may have left it on
         * its own WAV rate: tune it before the clip's PCM goes out again. */
        video_use_audio_format();
        (void)bdd_vid_play(g_video_fid);
    }
}

void js_bindings_video_halt(void)
{
    video_forget_canvas();
    if (g_video_fid != DEV_OPEN_ID_INVALID)
    {
        if (g_loaded)
        {
            (void)bdd_vid_unload(g_video_fid);
        }
        (void)bdd_vid_close(g_video_fid);
        g_video_fid = DEV_OPEN_ID_INVALID;
    }
    g_loaded       = 0;
    g_vid_audible  = 0;
    g_start_paused = 0;
    own()->used = 0;
    own()->keep = 0;
    g_bg_frozen  = 0;
    g_path[0]    = '\0';
    g_chain_count = 0;
    g_chain_idx   = 0;
    memset(&g_info, 0, sizeof(g_info));
}

void js_bindings_video_deinit(void)
{
    /* The canvas buffer is about to be freed, so it is forgotten either way;
     * a hidden app's clip stays loaded and keeps playing, fed from the host's
     * background tick. */
    video_forget_canvas();
    if (own()->keep)
    {
        own()->keep = 0;
        return;
    }
    js_bindings_video_halt();
}

#endif /* CONFIG_JS */
