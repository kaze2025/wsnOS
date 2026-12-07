/**
 * @file sys_sessions.c
 * 后台小程序会话 —— 模型见 sys_sessions.h。
 *
 * 三部分状态：
 *
 *   1. 隐藏应用列表，最近打开的排在最前；
 *   2. 其中哪些占用音频通道（`media`），以及此刻谁正持有它
 *      （`playing`，绿点）；
 *   3. 每个应用正在播放的曲目（`track` / `loop`），这样失去通道的曲目
 *      可以在没有脚本的情况下重新启动。
 *
 * 扬声器只有一个通道，本文件的全部意义就是决定谁可以用它：
 *
 *   前台应用  >  隐藏应用，最近进入后台的优先
 *
 * 每当有人问"还忙吗？"，驱动就会为循环 WAV 供料，而通常这个"人"就是
 * 应用自己的 UI 循环。脚本消失之后，sys_sessions_tick() 就成了这个人：
 * 它从主循环轮询扬声器，使曲目不会在队列末尾干涸。
 *
 * 这里不碰 LVGL；框架在任何变化之后让页面从这个列表重绘
 * （sys_ui_bg_refresh()）。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0) && (CONFIG_JS > 0)

#include "sys_sessions.h"

#include "js_background_service.h"
#include "js_bindings_audio.h"
#include "js_bindings_video.h"
#include "js_engine.h"
#include "sys_os_hal.h"

#include <string.h>

static sys_bg_session_t g_bg[SYS_BG_MAX];
static int                g_bg_count;
static int                g_bg_media;   /* 任一会话占用通道 */

/* 扬声器/视频此刻正在为哪个会话播放的路径（"" = 无）。
 * 保存路径而不是下标，因为每次 put 和 remove 列表都会移动。 */
static char               g_owner[128];

/* 1 = 屏幕上的应用在本次运行期间持有通道；后台保持停止，直到它再次
 * 安静下来。从不发声的应用永远不会置位：打开地图或计时器会让音乐
 * 继续播放。 */
static int                g_fg_hold;

/* 1 = 屏幕上的应用在本次运行中曾被听到过（它用 play()/tone()/片段
 * 占用了通道）。因为从后台回来（prepare_open()）而被*交给*通道的应用
 * 以 0 开始：它保留这份预留，直到真正发出声音，这样阶梯就不能让另一个
 * 隐藏应用从脚本启动到第一次 play() 之间的空隙里挤进来。 */
static int                g_fg_sounded;

/* 屏幕上的应用持有通道但未发声时，这是持有到期的时刻（0 = 正在发声）。
 * 片段会交棒给播放列表中的下一个，解码器也会成批地重新填充，所以单次
 * 安静的轮询不等于"应用安静了"：只有静默持续 FG_QUIET_MS 之后才归还
 * 通道。 */
static uint32_t           g_fg_quiet_until;

#define FG_QUIET_MS     1200u

/*----------------------------------------------------------------------------
 * 列表处理
 *--------------------------------------------------------------------------*/
/* 还有会话在解码片段吗？（每次 halt 之前都要问：否则视频设备可能活得
 * 比会话列表还久。） */
static int video_any(void)
{
    int i;

    for (i = 0; i < g_bg_count; i++)
    {
        if (g_bg[i].video)
        {
            return 1;
        }
    }
    return 0;
}

static void media_refresh(void)
{
    int i;

    g_bg_media = 0;
    for (i = 0; i < g_bg_count; i++)
    {
        if (g_bg[i].media)
        {
            g_bg_media = 1;
        }
    }
}

/* 关闭阶梯所管理的每个隐藏应用的绿点。常驻应用自己上报声音
 * （sys_sessions_playing_set()），所以阶梯不碰它。 */
static void playing_clear(void)
{
    int i;

    for (i = 0; i < g_bg_count; i++)
    {
        if (!g_bg[i].resident)
        {
            g_bg[i].playing = 0;
        }
    }
}

/* @p i 处的会话要消失了：把它正在使用的硬件交还。片段只属于它的
 * 会话（只有一个视频设备，最新应用的片段获胜），所以它随会话消失；
 * 扬声器只在这个会话正是持有者时才停止。 */
static void release_device(int i)
{
    int was_owner = (g_owner[0] != '\0') &&
                    (strcmp(g_owner, g_bg[i].path) == 0);

    if (g_bg[i].video)
    {
        js_bindings_video_halt();
    }
    else if (was_owner)
    {
        /* 不会有人再轮询它了：停止它，而不是留下一个无人持有的循环
         * 曲目。回到前台的应用标志已经被清除
         * （sys_sessions_prepare_open()），会继续播放。 */
        js_bindings_audio_halt();
    }
    if (was_owner)
    {
        g_owner[0] = '\0';
    }
}

void sys_sessions_reset(void)
{
    if (g_bg_media)
    {
        js_bindings_audio_halt();
    }
    if (video_any())
    {
        js_bindings_video_halt();
    }
    memset(g_bg, 0, sizeof(g_bg));
    g_bg_count = 0;
    g_bg_media = 0;
    g_owner[0] = '\0';
    g_fg_hold          = 0;
    g_fg_sounded       = 0;
    g_fg_quiet_until   = 0;
}

int sys_sessions_count(void)
{
    return g_bg_count;
}

const sys_bg_session_t *sys_sessions_at(int mru)
{
    if (mru < 0 || mru >= g_bg_count)
    {
        return NULL;
    }
    return &g_bg[mru];
}

int sys_sessions_find(const char *path)
{
    int i;

    if (path == NULL)
    {
        return -1;
    }
    for (i = 0; i < g_bg_count; i++)
    {
        if (strcmp(g_bg[i].path, path) == 0)
        {
            return i;
        }
    }
    return -1;
}

const char *sys_sessions_state(const char *path)
{
    int i = sys_sessions_find(path);

    return (i < 0) ? NULL : g_bg[i].state;
}

void sys_sessions_remove(const char *path)
{
    int i = sys_sessions_find(path);
    int n;

    if (i < 0)
    {
        return;
    }
    release_device(i);
    for (n = i; n + 1 < g_bg_count; n++)
    {
        g_bg[n] = g_bg[n + 1];
    }
    g_bg_count--;
    memset(&g_bg[g_bg_count], 0, sizeof(g_bg[0]));
    media_refresh();
}

void sys_sessions_put(const sys_app_t *app, const char *state, int media,
                        int video, const char *track, int loop)
{
    sys_bg_session_t entry;
    int                i;

    if (app == NULL)
    {
        return;
    }

    /* 先构建条目，这样拷贝不会受下面下标运算（数组移动）的影响。 */
    memset(&entry, 0, sizeof(entry));
    strncpy(entry.path, app->path, sizeof(entry.path) - 1);
    strncpy(entry.name, app->name, sizeof(entry.name) - 1);
    strncpy(entry.icon, app->icon, sizeof(entry.icon) - 1);
    entry.color = app->color;
    entry.media = media ? 1 : 0;
    entry.video = video ? 1 : 0;
    if (track != NULL && track[0] != '\0')
    {
        strncpy(entry.track, track, sizeof(entry.track) - 1);
        entry.loop = loop ? 1 : 0;
    }
    if (state != NULL)
    {
        strncpy(entry.state, state, SYS_BG_STATE_MAX - 1);
    }

    /* 已经隐藏：先丢弃旧记录，下面会被替换。 */
    sys_sessions_remove(app->path);

    if (video)
    {
        /* 只有一个视频设备：里面的片段现在属于这个应用，所以更旧会话
         * 对它的占用作废（它正在显示的画面也被替换了）。 */
        for (i = 0; i < g_bg_count; i++)
        {
            if (g_bg[i].video)
            {
                g_bg[i].video   = 0;
                g_bg[i].media   = 0;
                g_bg[i].playing = 0;
                if (strcmp(g_owner, g_bg[i].path) == 0)
                {
                    g_owner[0] = '\0';
                }
            }
        }
    }

    if (g_bg_count == SYS_BG_MAX)
    {
        /* 最旧的那个腾出位置。 */
        release_device(SYS_BG_MAX - 1);
        g_bg_count--;
    }

    /* 在最前面开一个槽位并把新记录放进去：下标 0 是"最近打开的"，
     * 也就是该行显示的顺序。 */
    for (i = g_bg_count; i > 0; i--)
    {
        g_bg[i] = g_bg[i - 1];
    }
    g_bg[0] = entry;
    g_bg_count++;

    if (media)
    {
        /* 设备此刻播放的正是它的声音（应用在曲目中途被隐藏），所以从
         * 此刻起它持有通道：tick 只需持续供料，而不是重新启动曲目。 */
        strncpy(g_owner, g_bg[0].path, sizeof(g_owner) - 1);
        g_owner[sizeof(g_owner) - 1] = '\0';
        g_bg[0].playing = 1;
        for (i = 1; i < g_bg_count; i++)
        {
            g_bg[i].playing = 0;
        }
        g_fg_hold        = 0;
        g_fg_sounded     = 0;
        g_fg_quiet_until = 0;
    }
    media_refresh();
}

void sys_sessions_put_resident(const sys_app_t *app)
{
    sys_bg_session_t entry;
    int                i;

    if (app == NULL)
    {
        return;
    }

    memset(&entry, 0, sizeof(entry));
    strncpy(entry.path, app->path, sizeof(entry.path) - 1);
    strncpy(entry.name, app->name, sizeof(entry.name) - 1);
    strncpy(entry.icon, app->icon, sizeof(entry.icon) - 1);
    entry.color    = app->color;
    entry.resident = 1;
    /* 不占用通道：应用自己的帧把它的声音送上设备，也自己拿下。 */

    sys_sessions_remove(app->path);

    if (g_bg_count == SYS_BG_MAX)
    {
        release_device(SYS_BG_MAX - 1);
        g_bg_count--;
    }
    for (i = g_bg_count; i > 0; i--)
    {
        g_bg[i] = g_bg[i - 1];
    }
    g_bg[0] = entry;
    g_bg_count++;
    media_refresh();
}

void sys_sessions_playing_set(const char *path, int on)
{
    int i;

    if (path == NULL)
    {
        return;
    }
    for (i = 0; i < g_bg_count; i++)
    {
        if (strcmp(g_bg[i].path, path) == 0)
        {
            g_bg[i].playing = on ? 1 : 0;
            return;
        }
    }
}

/*----------------------------------------------------------------------------
 * 音频通道仲裁
 *--------------------------------------------------------------------------*/
int sys_sessions_media_active(void)
{
    return g_bg_media;
}

int sys_sessions_video_active(void)
{
    return video_any();
}

/* 屏幕上的应用此刻在发声吗？从未调用 play()/tone() 的脚本，或一次性
 * 播放已耗尽、片段已暂停的脚本，并没有在使用通道 —— 这时隐藏应用可以
 * 保留它。
 *
 * 按 *owner* 询问：这段从 tick 运行，可能在任何地方 —— 主界面的
 * os.sleep() 里、另一个应用的帧里 —— 所以"此刻运行的脚本"并不是屏幕上
 * 的应用。 */
static int fg_sounding(void)
{
    int owner = js_bg_owner_foreground();

    if (js_bindings_video_sounding_for(owner))
    {
        return 1;
    }
    return js_bindings_audio_sounding_for(owner);
}

/* 正在请求扬声器的脚本是屏幕上的那个吗？常驻应用在后台时保留自己的
 * 曲目，但它从不压过用户正在看的应用。旧式应用没有槽位，所以
 * -1 == -1。 */
int sys_sessions_may_sound(int owner)
{
    int fg = js_bg_owner_foreground();

    if (fg <= JS_ENGINE_OWNER_SYSTEM)
    {
        /* 屏幕上什么都没有。哪个*常驻*应用拥有扬声器由服务按实际发声
         * 情况决定：正在播放的那个保留它，安静的那个（地图、响铃前的
         * 计时器）不能从它手里抢走（js_bg_other_sounding()）。这里只有
         * 隐藏的旧式会话仍能否决 —— 它的曲目已排队在设备上，绝不能在其
         * 底下重调。 */
        return (g_owner[0] == '\0') ? 1 : 0;
    }
    if (owner == fg)
    {
        return 1;
    }
    /* 屏幕上另一个应用。它从第一次发声起拥有通道；在那之前后台继续
     * 播放（安静的应用 —— 地图、计时器 —— 不打扰音乐）。
     *
     * 由 hold 决定，而不是瞬时 busy 轮询：循环曲目在驱动重新填充时每隔
     * 几秒会有一次轮询处于静默，轻信这个空隙的后台片段会重调扬声器
     * （用它自己的格式）并毁掉它本来只是等待的曲目。hold 在最后一次声音
     * 之后 FG_QUIET_MS 释放。 */
    return (g_fg_hold || fg_sounding()) ? 0 : 1;
}

static int claim_from_foreground(void)
{
    int fg   = js_bg_foreground();
    int slot = js_bg_current();
    int owner;

    if (fg < 0)
    {
        return 1;
    }
    if (slot < 0)
    {
        owner = js_engine_owner();
        slot  = (owner > 0) ? owner - 1 : JS_BG_SLOT_NONE;
    }
    return slot == fg;
}

void sys_sessions_foreground_claim(int sounding)
{
    /* 只有屏幕上的应用能占用通道：后台阶梯通过不调用这里的路径把声音
     * 送上设备。 */
    if (!sys_apps_active() || !claim_from_foreground())
    {
        return;
    }
    if (sounding)
    {
        /* 它的声音（将要）在设备上，所以从现在起，那段声音结束一段时间
         * 之后 hold 才结束。 */
        g_fg_sounded     = 1;
        g_fg_quiet_until = 0;
    }
    if (g_fg_hold)
    {
        return;                     /* 没有需要接管的东西 */
    }
    g_fg_hold = 1;
    if (g_owner[0] == '\0')
    {
        return;                     /* 后台是静默的：没有可接管的 */
    }

    /* 在新声音排队之前停掉后台正在播放的东西。占用和曲目路径保留，
     * 所以屏幕上的应用一消失（或变安静，见 sys_sessions_tick），赢家
     * 就会重新开始。 */
    {
        const sys_app_t *app = sys_apps_current();

        SYS_HAL->log("[sys] bg audio: stopped (%s takes the channel)\r\n",
                     (app != NULL) ? app->name : "the app on screen");
    }
    playing_clear();
    g_owner[0] = '\0';
    if (video_any())
    {
        js_bindings_video_suspend_bg();
    }
    js_bindings_audio_suspend();
}

void sys_sessions_tick(void)
{
    int i;

    if (sys_apps_active())
    {
        if (g_fg_hold)
        {
            uint32_t now;

            if (fg_sounding())
            {
                g_fg_quiet_until = 0;
                return;             /* 屏幕上的应用拥有通道 */
            }
            if (!g_fg_sounded)
            {
                /* 通道由 sys_sessions_prepare_open() 交给它，尚未播放
                 * 任何东西：保留预留，后台不能在它第一次发声前溜进来。 */
                return;
            }
            /* 它的声音似乎结束了 —— 但片段会把扬声器交给播放列表中的
             * 下一个，解码器也可能卡住一次轮询，所以在相信之前给它
             * FG_QUIET_MS。 */
            now = (uint32_t)SYS_HAL->now_ms();
            if (g_fg_quiet_until == 0)
            {
                g_fg_quiet_until = now + FG_QUIET_MS;
                return;
            }
            if ((int32_t)(now - g_fg_quiet_until) < 0)
            {
                return;             /* 安静，但时间还不够长 */
            }
            /* 一次性播放耗尽、曲目被停止、片段被暂停并保持暂停。它不再
             * 持有通道：把阶梯交回去，让第一个隐藏占用恢复。 */
            g_fg_hold        = 0;
            g_fg_sounded     = 0;
            g_fg_quiet_until = 0;
            js_bindings_audio_release();
        }
    }
    else
    {
        g_fg_hold        = 0;
        g_fg_sounded     = 0;
        g_fg_quiet_until = 0;
    }

    for (;;)
    {
        int want = -1;
        int old;

        /* 占用按最近使用顺序排列，所以第一个就是优先级最高的后台
         * 应用。 */
        for (i = 0; i < g_bg_count; i++)
        {
            if (g_bg[i].media)
            {
                want = i;
                break;
            }
        }
        if (want < 0)
        {
            if (g_owner[0] != '\0')
            {
                g_owner[0] = '\0';
                playing_clear();
            }
            return;
        }

        if (g_owner[0] != '\0' && strcmp(g_owner, g_bg[want].path) == 0)
        {
            /* 它持有通道：持续供料。 */
            if (g_bg[want].video)
            {
                /* 隐藏的视频没有脚本可调 os.video.tick()，所以它的 PCM
                 * 在这里被拉取；播放列表推进也发生在同一个调用里。 */
                js_bindings_video_tick_bg();
                if (!js_bindings_video_bg_alive())
                {
                    /* 片段及其播放列表结束：占用用完了，队列中的下一个
                     * 应用获得通道。 */
                    js_bindings_video_halt();
                    SYS_HAL->log("[sys] bg audio: %s ended (playlist)\r\n",
                                 g_bg[want].name);
                    g_bg[want].video   = 0;
                    g_bg[want].media   = 0;
                    g_bg[want].playing = 0;
                    g_owner[0] = '\0';
                    media_refresh();
                    continue;
                }
            }
            else if (!js_bindings_audio_tick())
            {
                /* 最后一个采样刚送出的一次性播放，或驱动无法重新填充的
                 * 循环。 */
                SYS_HAL->log("[sys] bg audio: %s ended (queue empty)\r\n",
                             g_bg[want].name);
                g_bg[want].media   = 0;
                g_bg[want].playing = 0;
                g_owner[0] = '\0';
                media_refresh();
                continue;
            }
            for (i = 0; i < g_bg_count; i++)
            {
                if (!g_bg[i].resident)
                {
                    g_bg[i].playing = (i == want) ? 1 : 0;
                }
            }
            return;
        }

        /* 把通道交给 `want`。先让持有的那个静音。 */
        old = (g_owner[0] != '\0') ? sys_sessions_find(g_owner) : -1;
        if (old >= 0 && g_bg[old].video)
        {
            js_bindings_video_suspend_bg();
        }
        js_bindings_audio_suspend();
        playing_clear();

        if (g_bg[want].video)
        {
            /* 已经在播放，或已被之前的一次交接冻结。 */
            js_bindings_video_resume_bg();
        }
        else if (!g_bg[want].loop ||
                 !js_bindings_audio_play_track(g_bg[want].track))
        {
            /* 没有可放回去的：被截断的一次性播放已结束（能恢复的只有
             * 循环曲目这种情况）。 */
            g_bg[want].media = 0;
            media_refresh();
            continue;
        }

        strncpy(g_owner, g_bg[want].path, sizeof(g_owner) - 1);
        g_owner[sizeof(g_owner) - 1] = '\0';
        g_bg[want].playing = 1;
        SYS_HAL->log("[sys] bg audio -> %s (%s)\r\n", g_bg[want].name,
                     g_bg[want].video ? "clip" : "track");
        media_refresh();
        return;
    }
}

int sys_sessions_prepare_open(const char *keep_path)
{
    int i = sys_sessions_find(keep_path);
    int adopt = 0;
    int j;

    if (i < 0 || !(g_bg[i].media || g_bg[i].video))
    {
        /* 应用没有自己的占用：只有当它发声时才取得通道
         * （sys_sessions_foreground_claim()）。在那之前后台继续播放 ——
         * 打开地图或计时器不能把音乐静音。 */
        return 0;
    }

    {
        int held = (g_owner[0] != '\0') && (strcmp(g_owner, g_bg[i].path) == 0);

        /* 应用正回到前台：从现在起它压过所有后台占用，并继承设备仍然
         * 持有的东西。 */
        if (g_bg[i].video)
        {
            if (!held)
            {
                js_bindings_audio_suspend();    /* 别人的曲目出去 */
            }
            js_bindings_video_resume_bg();      /* 冻住了？再播一次 */
        }
        else if (!held)
        {
            /* 排队的不是它的曲目：停掉另一个，让脚本自己的 busy() 检查
             * 看到一个干净的扬声器。 */
            js_bindings_audio_suspend();
        }
        else
        {
            /* 扬声器已经在放这个应用的曲目：脚本继承它
             * （js_bindings_audio_adopt()），而不是重新开始。 */
            adopt = 1;
        }
        g_bg[i].media   = 0;
        g_bg[i].video   = 0;
        g_owner[0] = '\0';
        for (j = 0; j < g_bg_count; j++)
        {
            if (!g_bg[j].resident)
            {
                g_bg[j].playing = 0;
            }
        }
        media_refresh();
        /* 通道在整个运行期间都属于这个应用（上面已移交）。在脚本真正
         * 播放之前 `sounded` 保持 0：在那之前预留是无条件的，别的隐藏
         * 应用不能先抢到扬声器。 */
        g_fg_hold        = 1;
        g_fg_sounded     = 0;
        g_fg_quiet_until = 0;
        return adopt;
    }
}

#else /* !(CONFIG_LVGL && CONFIG_JS) */

#include "sys_sessions.h"

void sys_sessions_reset(void) { }
int  sys_sessions_count(void) { return 0; }
const sys_bg_session_t *sys_sessions_at(int mru) { (void)mru; return NULL; }
int  sys_sessions_find(const char *p) { (void)p; return -1; }
const char *sys_sessions_state(const char *p) { (void)p; return NULL; }
void sys_sessions_put(const sys_app_t *a, const char *s, int m, int v,
                        const char *t, int l)
{ (void)a; (void)s; (void)m; (void)v; (void)t; (void)l; }
void sys_sessions_remove(const char *p) { (void)p; }
void sys_sessions_tick(void) { }
void sys_sessions_foreground_claim(int s) { (void)s; }
int  sys_sessions_prepare_open(const char *p) { (void)p; return 0; }
int  sys_sessions_media_active(void) { return 0; }
int  sys_sessions_video_active(void) { return 0; }

#endif /* CONFIG_LVGL && CONFIG_JS */
