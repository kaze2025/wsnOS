/**
 * @file sys_apps.h
 * 小程序宿主：产品指定的挂载文件系统目录（sys_apps_dir()，主界面示例里
 * 是 "watch/apps"）里的一切都是可安装应用。
 *
 * 在 Windows 模拟器上，文件系统根目录就是项目的 fs_win32/ 目录，所以
 * 安装应用实际上就是把一个文件夹放进去
 *
 *     fs_win32/watch/apps/<name>/main.js      <- 应用本体
 *     fs_win32/watch/apps/<name>/res/logo.png <- 应用图标（必须有）
 *     fs_win32/watch/apps/<name>/res/...      <- 其余用到的图片
 *
 * 图片一律放应用目录下的 res/，脚本里按设备路径引用它，例如
 * lv.image('watch/apps/<name>/res/cover.png', ...)。音频、视频这类流素材各自
 * 成目录（audio/、clips/），只有图片用 res/。
 *
 * res/logo.png 是这个应用的图标：启动器网格、主界面上的应用入口都用它。
 * 缺失时退回头部注释里的 // @icon 字形 + @color 底色（扁平的单文件应用没有
 * 自己的目录，永远走退路）。sys_apps_logo() 负责把入口路径换成图标路径。
 *
 * 然后重启主界面示例 —— 无需重新编译，也无需烧写固件。直接放在
 * watch/apps/ 下的单个 "<name>.js" 对不需要自己资源的脚本仍然有效。
 * 在板子上，同样的代码通过 port/fs 从 flash/SD 读取同样的路径。
 *
 * 每个应用都是 JerryScript 程序，用 `lv` 对象绘图，通过 `sys` 对象读取
 * 传感器（见 sys_bindings.c）。一个小头部注释提供启动器元数据：
 *
 *     // @name  微信
 *     // @color 0x07c160
 *     // @icon  微
 *     // @resident 1        帧驱动，在后台继续运行
 *
 * 缺失的指令回退到入口的名字（文件夹名，或去掉 ".js" 的文件名）和
 * 默认颜色。
 *
 * 执行模型 —— 两种，由清单选择：
 *
 *  - `@resident 1`（新式）：应用在顶层构建 UI，然后用
 *    sys.frame(fn, periodMs) 注册帧回调。后台服务
 *    （js_background_service.h）在前台*和*后台都调用这个帧，所以隐藏
 *    应用只是拿走它的屏幕：它的逻辑、定时器、数据和音频继续运行。
 *    脚本永不阻塞，所以框架一直掌握 UI 任务。
 *
 *  - 旧式（无该指令）：应用脚本运行时独占 UI 任务，与
 *    app/js_ui_demo.c 完全相同。它在 SYS_APP_BODY_Y 以下绘制（宿主在
 *    该线之上绘制带返回按钮的标题栏），并这样循环
 *
 *        while (!sys.exited()) { ...; lv.update(); os.sleep(50); }
 *
 * 返回按钮调用 sys_apps_request_exit()，它先询问脚本的 sys.onBack()，
 * 然后在屏幕上放置 结束应用 / 隐藏后台 对话框。
 * 结束应用会停止它；隐藏旧式应用也会停止脚本（宿主记录一个后台会话，
 * 见 sys_sessions.h，只保留它的原生音频/视频继续运行），而常驻应用
 * 只是继续运行。
 */

#ifndef SYS_APPS_H_
#define SYS_APPS_H_

#include "sys_interface.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SYS_APP_BODY_Y    56          /* 应用在这条 y 线以下绘制 */
#define SYS_APP_TIMEOUT   15000u      /* 让出 CPU 时的看门狗窗口 */

/** 与 sys_apps_scan() 相同的入口规则，适用于任何存放同类应用的目录
 *  （产品给出的 JS 主界面索引目录也用它）。入口要么是内含 "main.js"
 *  的子目录，要么是扁平的 "<name>.js"；目录里其他东西被忽略。
 *
 *  @param dir   相对于文件系统根目录的目录。
 *  @param apps  输出数组（可为 NULL，此时只计数）。
 *  @param max   @p apps 的容量。
 *  @return 找到的入口数量。 */
int sys_apps_scan_dir(const char *dir, sys_app_t *apps, int max);

/** 按入口路径启动（或唤起）一个应用，以"一级页面里的那种"形态出现：控件树
 *  长在分页器第 i 页里，没有标题栏。它是同一个应用 —— 之后从应用网格打开
 *  会切到整屏视图，状态连续。
 *  @return 成功 0；路径对应的应用没安装或启动失败 -1。 */
int sys_apps_run_path_as_page(const char *path);

/** 预加载：以一级页面的形态启动，但只跑界面 —— 脚本的顶层照常把控件树
 *  建到这一页里，然后就被挂起：不泵帧、不给扬声器、不挤掉屏幕上正在跑的
 *  应用。页面露出一部分时由 js_bg_resume_path() 唤醒，数据与逻辑从那时
 *  才开始。已经驻留的应用不会被唤起，也不受影响。
 *  @return 成功 0；没安装、启动失败或本来就在跑 -1。 */
int sys_apps_run_path_as_page_paused(const char *path);

/** 请求结束所有以一级页面页面为宿主的应用（重建分页器之前必须调用，
 *  否则它们的控件会跟着页面一起被删掉）。只是请求：调用方随后 pump。 */
void sys_apps_deck_stop_all(void);

/** 同上，但带有显式的恢复负载（NULL = 使用会话现有的负载）。
 *  框架从页面把后台应用带回来时使用：
 *  常驻应用只是被带到前台（它的状态从未离开），
 *  负载则是旧式应用通过 sys.background(state) 发布的那个。 */
int sys_apps_run_resumed(const sys_app_t *app, const char *state);

/** 返回键语义：先给运行中脚本的 sys.onBack() 处理器机会消费这次按下
 *  （例如弹掉详情视图）。它返回 true 时应用继续运行；否则框架询问用户
 *  是结束应用还是隐藏它。 */
void sys_apps_request_exit(void);
/** 标准返回询问框：「结束应用 / 隐藏后台」（JS 的 sys.askBack()）。 */
void sys_apps_ask_exit(void);

/** 无条件结束运行中的应用（sys.exit()、结束应用）。 */
void sys_apps_force_exit(void);

/** 把运行中的应用送到后台（隐藏后台）。常驻应用只是被移出屏幕：服务
 *  继续调用它的帧，所以它原本在跑的一切都还在跑。旧式应用的脚本会被
 *  中止并记录会话 —— 脚本是被停止（而不是请求退出），所以它自己的清理
 *  （"停止音乐"）不会执行。 */
void sys_apps_request_background(void);

/** 对运行中的应用调用过 sys_apps_request_exit()/force_exit() 之后为
 *  非零。这就是 `sys.exited()` 报告的值。 */
int sys_apps_exit_requested(void);

/** @return 屏幕上有小程序时为 1（常驻或旧式：它的屏幕已加载，就是
 *  用户正在看的东西）。
 *  会话层用它作为音频优先级的顶端：屏幕上的应用优先于所有隐藏的应用
 *  —— 但仅在它确实在发声时（sys_sessions_foreground_claim()）；
 *  保持安静的工具应用会让后台继续播放。主界面自己的脚本引擎不算 ——
 *  它是主屏幕。 */
int sys_apps_active(void);

/** @return 脚本正在运行的应用，没有则为 NULL。仅在 sys_apps_active()
 *  为 1 时有效；会话层用它来在日志里写明应用名
 *  （"bg audio: stopped (... takes the channel)"）。 */
const sys_app_t *sys_apps_current(void);

/** 启动应用前清除退出标志。 */
void sys_apps_reset_exit(void);

/** 保存脚本用 sys.background(state) 发布的恢复负载。
 *  @p state 为 NULL/"" 时清除。应用被隐藏时它被写入会话，下次启动时由
 *  sys.resume() 读回。 */
void sys_apps_set_state(const char *state);

/** @return 运行中的应用应从中恢复的负载：上次被隐藏时保存的状态，
 *  全新启动时为 ""。 */
const char *sys_apps_resume_state(void);

#ifdef __cplusplus
}
#endif

#endif /* SYS_APPS_H_ */
