/**
 * @file win_log.h
 * Windows 模拟器的屏幕日志窗口。
 *
 * wsnOS 的内核/应用程序通过 wsn_printf() -> cpu_printf() 打印。
 * 在 Windows 移植层上，cpu_printf() 被重定向到这里：每个字节仍然写入
 * stdout（这样原有的终端 / test_windows.bat 抓取继续可用），*同时*
 * 带上实时时间戳显示在一个独立的 Win32 窗口中，该窗口由自己的原生线程
 * 提供服务。
 *
 * 该窗口支持：
 *   - 带 [HH:MM:SS.mmm] 时间戳的实时显示
 *   - 暂停 / 继续
 *   - 清空
 *   - 文本查找（下一个 / 上一个、区分大小写开关）
 *   - 过滤模式（只显示匹配的行）
 *   - 自动滚动开关
 *   - 把可见日志保存为 UTF-8 文件
 *
 * 在环境变量中设置 WSN_LOGWIN=0（或 WSN_NO_LOGWIN=1）可将其禁用，
 * 例如用于自动化测试运行。
 */

#ifndef WIN_LOG_H_
#define WIN_LOG_H_

#ifdef __cplusplus
extern "C" {
#endif

/** 把原始字节（与 printf 会输出的内容完全一致）送进日志窗口。
 *  换行符用于切分记录，每条记录都会加上时间戳。可以在任意任务 / 线程中
 *  安全调用。窗口被禁用或已关闭时什么也不做。 */
void win_log_write(const char *data, int len);

/** 兼容 printf 的前端：把格式化后的文本同时输出到 stdout 和日志窗口。
 *  在 Windows 上作为 cpu_printf()/wsn_printf() 使用。 */
int win_log_printf(const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

/** 创建并显示日志窗口。幂等。
 *  @return 窗口线程已启动时返回 0；日志被禁用（由环境变量控制）
 *          或窗口无法创建时返回 -1。 */
int win_log_window_init(void);

/** 请求窗口关闭（投递到窗口的消息队列）。 */
void win_log_window_shutdown(void);

/** 日志窗口已打开并接受输出时返回非 0。 */
int win_log_window_is_open(void);

#ifdef __cplusplus
}
#endif

#endif /* WIN_LOG_H_ */
