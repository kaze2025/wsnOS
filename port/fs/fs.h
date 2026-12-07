/**
 * @file fs.h
 * wsnOS 的小型文件系统抽象。
 *
 * 所有目标平台使用同一套 API，只有后端会变：
 *
 *   port/fs/fs_backend_pc.c             PC 模拟器：用一个宿主目录
 *                                       （默认 "fs_win32"）代表设备的
 *                                       flash / SD 卡
 *   port/fs/fs_backend_fatfs_example.c  基于 FatFs 的 MCU 模板
 *
 * 路径相对于挂载根，并使用 '/' 作为分隔符：
 *
 *   fs_read_file("apps/hello.js", ...)   在 PC 上读取 fs_win32/apps/hello.js
 *
 * 开头的 '/' 会被接受并忽略，因此 "/apps/hello.js" 同样有效。
 * “..” 成分会被拒绝 —— 脚本或应用无法逃出根目录。
 */

#ifndef FS_H_
#define FS_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FS_MAX_PATH   256
#define FS_MAX_NAME   64

typedef struct fs_entry_s
{
    char     name[FS_MAX_NAME];
    uint32_t size;
    uint8_t  is_dir;
} fs_entry_t;

/** 后端函数表（由 fs_backend_*.c 实现）。 */
typedef struct fs_backend_s
{
    const char *(*default_root)(void);
    int  (*mount)(const char *root);
    void (*unmount)(void);
    int  (*exists)(const char *path);
    int  (*read_file)(const char *path, char **buffer, size_t *length);
    int  (*write_file)(const char *path, const void *data, size_t length);
    int  (*list)(const char *dir, fs_entry_t *entries, int max_entries);
    void (*free_buffer)(void *buffer);
} fs_backend_t;

/** 返回所链接的后端。永不为 NULL。 */
const fs_backend_t *fs_backend_get(void);

/** 挂载文件系统。
 *
 *  @param root  与后端相关的根：在 PC 上是 "fs_win32" 这样的宿主目录
 *               （相对路径按当前工作目录解析）。传 NULL 表示挂载后端的
 *               默认根。
 *  @return 成功返回 0；根不存在或已经挂载时返回 -1。
 */
int fs_mount(const char *root);

/** 卸载；在下次 fs_mount() 之前，后续调用都会失败。 */
void fs_unmount(void);

/** 已挂载时返回非 0。 */
int fs_is_mounted(void);

/** 传给 fs_mount() 的根（未挂载时为空字符串）。 */
const char *fs_root(void);

/** 路径存在返回 1，否则返回 0。 */
int fs_exists(const char *path);

/** 把整个文件读入一个以 NUL 结尾的缓冲区。
 *  缓冲区由后端的分配器分配（在 PC 上是 malloc），必须用 fs_free() 释放。
 *
 *  @return 成功返回 0，出错返回 -1。 */
int fs_read_file(const char *path, char **buffer, size_t *length);

/** 写入整个文件（创建或截断）。
 *  @return 成功返回 0，出错返回 -1。 */
int fs_write_file(const char *path, const void *data, size_t length);

/** 列出目录内容，按名称排序。
 *
 *  @param dir           目录路径（"/" 或 "apps"）。
 *  @param entries       输出数组，可以为 NULL，此时只计数。
 *  @param max_entries   @p entries 的容量。
 *  @return 找到的条目数（上限为 max_entries），出错时返回 -1。
 */
int fs_list(const char *dir, fs_entry_t *entries, int max_entries);

/** 释放 fs_read_file() 返回的缓冲区。 */
void fs_free(void *buffer);

#ifdef __cplusplus
}
#endif

#endif /* FS_H_ */
