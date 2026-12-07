/**
 * @file sys_sessions.h
 * 后台小程序会话。
 *
 * 用户在小程序里按 返回 时，框架询问是结束应用还是隐藏它。
 * "隐藏后台" 在这里记录一个会话：框架回到主界面，应用的屏幕没了，但
 * 应用在*原生*一侧正在跑的东西继续运行 —— 最明显的是扬声器上循环
 * 播放的曲目，sys_sessions_tick() 会从主循环持续为它供料。
 *
 * JerryScript 每个进程恰好只有一个引擎（一个全局上下文，一个共享堆），
 * 所以两个应用脚本永远不可能同时*执行* —— 但它们可以都活在引擎里，
 * 各自拥有自己的闭包、自己的控件和自己的屏幕
 * （js_background_service.h）。帧驱动的应用被隐藏时仍在运行：它的
 * 会话记录（`resident`）此时只说明它还活着，而它自己的帧维持着声音。
 *
 * 旧式（阻塞）应用则是另一回事：它的脚本独占 UI 任务，所以隐藏它就
 * 意味着停止它。框架转而让*原生*一侧继续运行，应用通过
 * sys.background(state) 发布值得保留的状态，页面把应用带回来时宿主
 * 再通过 sys.resume() 交还。
 *
 * 会话按最近打开顺序保存（下标 0 = 最后打开的应用），这也正是列出
 * 它们的页面想要的顺序。
 *
 * 扬声器只有一个通道，所以同一时刻最多只有一个东西发声。优先级为：
 *
 *   1. 屏幕上的应用 —— 但仅在它确实在发声时。
 *      脚本通过请求来占据通道（os.audio.play()/tone()，
 *      或视频片段的第一个 PCM -> js_bindings_audio_claim() ->
 *      sys_sessions_foreground_claim()）；保持安静的应用（地图、
 *      响铃前的计时器）会让后台继续播放；
 *   2. 有音频的隐藏应用，按被送到后台的顺序（最近的在前）。
 *
 * sys_sessions_tick() 把通道交给赢家：启动赢家的曲目（或恢复它的
 * 片段），冻结/挂起其余应用；当赢家放手时 —— 前台应用安静下来或结束，
 * 或拥有通道的会话被丢弃 —— 队列中的下一个会自动启动。
 */

#ifndef SYS_SESSIONS_H_
#define SYS_SESSIONS_H_

#include "sys_apps.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 忘掉所有会话（并停止任何后台音频）。 */
void sys_sessions_reset(void);

/** @return 会话的下标（0 = 最近），@p path 不在后台时返回 -1。 */
int  sys_sessions_find(const char *path);

/** 为 @p path 保存的恢复负载，没有会话时为 NULL。
 *  指针只在下次编辑该列表的调用之前有效。 */
const char *sys_sessions_state(const char *path);

/** 把 @p app 记录为已隐藏：它被放到列表最前面（同一脚本的第二条记录
 *  会被替换）。
 *
 *  @param state  sys.background() 负载（可为 NULL）。
 *  @param media  1 = 应用有声音在播放，因此它占据通道。
 *  @param video  1 = 仍有片段在视频设备里解码（扬声器忙于处理的就是
 *                它的声音）。该片段是最新的：更旧的会话失去自己的片段
 *                （只有一个视频设备）。
 *  @param track  当前正在播放的 WAV（js_bindings_audio_track()），这样
 *                在另一个应用占用过通道后可以重新启动该曲目。可为 NULL。
 *  @param loop   1 = @p track 循环播放（被截断的一次性播放已结束）。
 *
 *  仍在播放声音的隐藏应用会立即成为通道拥有者 —— 它的音频正是此刻
 *  排队中的内容，重新启动它反而会让曲目从头开始。 */
void sys_sessions_put(const sys_app_t *app, const char *state, int media,
                        int video, const char *track, int loop);

/** 记录一个进入后台的帧驱动应用。与 sys_sessions_put() 不同，应用仍在
 *  运行：它保留自己的控件、定时器和声音，所以这条记录不占用通道
 *  （media/video 保持 0），sys_sessions_tick() 也从不碰它 —— 它只是
 *  告诉页面该应用还活着。它的绿点跟随 sys_sessions_playing_set()。 */
void sys_sessions_put_resident(const sys_app_t *app);

/** 设置 @p path 的绿点（常驻应用上报自己的声音）。 */
void sys_sessions_playing_set(const char *path, int on);

/** 把 @p path 从列表里删除（应用结束，或回到前台）。 */
void sys_sessions_remove(const char *path);

/** 从主循环以及运行中脚本的每次 os.sleep() 调用：
 *  把音频通道交给赢家（发声时的屏幕应用，然后按最近使用轮到隐藏
 *  应用），为这一个持续供料，并在赢家放手或它自己的曲目结束时启动
 *  下一个。 */
void sys_sessions_tick(void);

/** 屏幕上的应用请求扬声器（os.audio.play()/tone()，或它正在播放的
 *  视频片段的第一个 PCM）。作为 JS 绑定的占用钩子注册，所以它在新声音
 *  到达设备*之前*被调用：后台在这里被停止，它的占用被保留。没有应用
 *  在运行时（是后台自己在调用），或后台已经静音时，什么也不做。
 *
 *  @param sounding  1 表示应用的声音已经在送往设备（正在排队的
 *                   play()/tone()），0 表示它还在解码（一个片段）。
 *                   在它真正发声之前，通道为这个应用保留 —— 后台不能
 *                   通过"片段已打开"和"它的第一个采样"之间的空隙
 *                   溜回来。 */
void sys_sessions_foreground_claim(int sounding);

/** @return 仍有隐藏应用占用音频通道时为 1。正因为如此，即使正在拆除的
 *  应用从未碰过音频，宿主也会在 js_engine_deinit() 之后继续打开
 *  扬声器。 */
int  sys_sessions_media_active(void);

/** @p owner 的应用现在可以把声音送到设备上吗？
 *  只有一个扬声器：屏幕上的应用一发声就占据通道，后台应用只在屏幕上
 *  没有东西想要它时才保留通道（这才让地图能在后台音乐之上运行）。
 *  屏幕上什么都没有时，常驻应用之间由后台服务仲裁 —— 已经在发声的
 *  保留通道，安静的应用不能抢走（js_bg_other_sounding()）—— 所以这里
 *  只需要在隐藏的旧式会话拥有设备时投否决票。注册为后台服务的
 *  `may_sound` 钩子 —— 常驻应用保留自己的帧，但上报 0 期间它的
 *  os.audio.play()/os.video PCM 会被拒绝。
 *
 *  @param owner  JS_ENGINE_OWNER_SYSTEM（框架/主界面 —— 始终为 1）或
 *                某个应用的 owner。 */
int  sys_sessions_may_sound(int owner);

/** @return 仍有隐藏应用的片段在视频设备里解码时为 1。正因为如此，
 *  拆除另一个应用（主界面脚本）的引擎时也会让它保持打开，与
 *  sys_sessions_media_active() 完全一样。 */
int  sys_sessions_video_active(void);

/** 一个新应用即将运行。
 *
 *  - 当 @p keep_path 是持有通道的会话时，设备移交给它：脚本继承扬声器
 *    （返回 1，调用方调用 js_bindings_audio_adopt()），或已加载的片段
 *    被恢复。
 *  - 其他任何应用在这里什么都得不到：后台继续播放，直到新脚本真正
 *    发声，然后 sys_sessions_foreground_claim() 从隐藏应用手里拿走
 *    通道（它们的占用被保留）。
 *
 *  @return 扬声器被交给正在打开的应用时为 1，否则为 0。 */
int  sys_sessions_prepare_open(const char *keep_path);

#ifdef __cplusplus
}
#endif

#endif /* SYS_SESSIONS_H_ */
