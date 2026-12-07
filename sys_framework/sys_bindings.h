/**
 * @file sys_bindings.h
 * 交给小程序和主界面的 `sys` 对象。
 *
 * 它是唯一一个属于本框架的宿主对象：`lv` 和 `os` 属于通用移植层
 * （third_party/os_port/js/），`sys` 在这里注册，因为它暴露框架的
 * 界面和小程序生命周期。
 *
 * 框架是 UI 和交互框架，所以只提供这二者需要的东西；属于产品的值由
 * 产品通过 sys_bindings_add_number() 注册，并在这里以普通 getter 的
 * 形式出现（sys.hr()、sys.battery()，……产品有什么就是什么）。
 *
 *   sys.time()            "09:41"
 *   sys.date()            "11月11日 星期三"
 *   sys.notify(text)      在应用之上显示一个 toast
 *   sys.onBack(fn)        用户按标题栏的返回按钮时运行 fn()；返回 true
 *                           让应用继续运行（例如弹掉一个详情视图之后），
 *                           返回 false / 没注册 → 宿主结束应用（默认）
 *   sys.askBack()         在 onBack 里调它，请框架弹「结束应用 / 隐藏后台」
 *                           询问框；调用后应返回 true。不调它就没有询问框
 *   sys.exit()            离开应用（循环应检查 sys.exited()）
 *   sys.exited()          用户按下返回按钮或脚本调用了 sys.exit() 之后
 *                           为 true
 *   sys.background(state) 记住一个短字符串（<= 63 字节），供应用下次
 *                           运行时使用。只要值得保留的状态发生变化就调用它
 *                           （音轨下标、播放位置……）：被隐藏的旧式应用是
 *                           被停止而不是挂起，所以这就是它能拿回的全部
 *   sys.resume()          -> String：应用被隐藏时上一次运行的负载
 *                           （全新启动时为 ""）
 *
 * 常驻小程序（`// @resident 1`）还会得到帧模型：
 *
 *   sys.frame(fn[, ms])   应用的帧：fn(elapsedMs) 按宿主时钟每隔 ms
 *                           毫秒（默认 33，最小 16）在前台*和*后台运行。
 *                           UI 只构建一次，状态放在闭包里，活都在这里干 ——
 *                           框架永不阻塞，隐藏后台 只是拿走屏幕
 *   sys.onShow(fn)        回到屏幕：重绘后台帧不被允许绘制的部分
 *   sys.onHide(fn)        进入后台（屏幕还在，从此 lv.* 的写入被丢弃）
 *
 * 常驻应用从不需要 sys.background()/sys.resume()：它一直在运行，所以
 * 它的状态就是闭包里存着的那些。
 *
 * 时钟来自 sys_time.h。产品值是产品自己拥有的函数：脚本每次询问时框架
 * 都会调用它，所以它可以读取 BDD 设备、缓存的快照或任何其他东西。
 *
 * 注册必须发生在 js_engine_init()（它创建 realm）之后、js_engine_run()
 * 之前；`sys` 对象本身由框架构建。
 */

#ifndef SYS_BINDINGS_H_
#define SYS_BINDINGS_H_

#include "sys_interface.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 在当前 JerryScript realm 上注册 `sys`。
 *  @return 成功 0，失败 -1。 */
int sys_bindings_init(void);

/** 释放绑定持有的 JS 值（onBack 处理器）。
 *  在 js_engine_deinit() 之前调用；引擎拥有这些值。 */
void sys_bindings_deinit(void);

/** 忘掉 @p owner 注册的处理器，同时保持对象可用：
 *  后台服务在某个槽位里开始运行新脚本、替换掉旧应用时调用它。 */
void sys_bindings_ctx_reset(int owner);

/** 同上，但槽位整个消失：@p owner 的 sys.onBack() 不再响应。 */
void sys_bindings_deinit_app(int owner);

/** 给 owner @p owner 的 sys.onBack() 处理器一个消费返回键按下的机会。
 *  处理器以该脚本的身份运行，所以即使屏幕上另一个应用，它的 lv.*
 *  调用也能操作到自己的控件。
 *  @return 处理器返回 true（按键被消费）时为 1，否则为 0。 */
int sys_bindings_handle_back(int owner);
/** 这次返回里脚本调过 sys.askBack() 吗（见 sys_apps_request_exit）。 */
int  sys_bindings_back_asked(int owner);

#ifdef __cplusplus
}
#endif

#endif /* SYS_BINDINGS_H_ */
