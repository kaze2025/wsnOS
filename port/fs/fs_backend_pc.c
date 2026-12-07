/**
 * @file fs_backend_pc.c
 * PC（Windows/Linux）后端：设备文件系统就是一个宿主目录。
 *
 * 默认挂载根是相对于进程工作目录的 "fs_win32"，也就是项目的 fs_win32/
 * 文件夹。把 .js 文件放进 fs_win32/apps/，就相当于在模拟器里把它拷到
 * 目标的 flash 上：下次运行 `wsnOS.exe js`（或 `jsui`）时就会通过
 * fs_*() 加载它。
 *
 * 这是 wsnOS 文件系统的*移植后端*：在 FS/JS/LVGL 集成层中，只有这里
 * 允许做宿主文件 I/O，别处一律不允许。它只使用 MinGW-w64 和 glibc 都
 * 提供的 stdio/POSIX 调用，因此同一个文件也能服务于模拟器的 Linux 构建。
 * MCU 上的实现参见 fs_backend_fatfs_example.c。
 */

#include "fs.h"
#include "wsn_api.h"
#include "wsn_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if WSN_PLATFORM_WINDOWS
#  include <direct.h>
#else
#  include <unistd.h>
#endif

#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>

#define PC_FS_DEFAULT_ROOT  "fs_win32"

static char g_root[FS_MAX_PATH];
static int  g_mounted;

/*----------------------------------------------------------------------------
 * 路径辅助函数
 *--------------------------------------------------------------------------*/
static const char *skip_slashes(const char *p)
{
    while (*p == '/' || *p == '\\')
    {
        p++;
    }
    return p;
}

/* root + '/' + rel -> out。rel 可以为空（"/" 表示列出根目录本身）。 */
static int build_path(char *out, size_t out_size, const char *rel)
{
    size_t len;

    if (!g_mounted)
    {
        return -1;
    }
    rel = skip_slashes(rel);
    if (*rel == '\0')
    {
        if (strlen(g_root) >= out_size)
        {
            return -1;
        }
        strcpy(out, g_root);
        return 0;
    }

    len = strlen(g_root);
    if (len + 1 + strlen(rel) >= out_size)
    {
        return -1;
    }
    strcpy(out, g_root);
    out[len] = '/';
    strcpy(out + len + 1, rel);
    return 0;
}

/*----------------------------------------------------------------------------
 * 后端操作
 *--------------------------------------------------------------------------*/
static const char *pc_default_root(void)
{
    return PC_FS_DEFAULT_ROOT;
}

static int pc_mount(const char *root)
{
    struct stat st;

    if (root == NULL || root[0] == '\0')
    {
        root = PC_FS_DEFAULT_ROOT;
    }
    if (strlen(root) >= sizeof(g_root))
    {
        return -1;
    }
    strcpy(g_root, root);

    if (stat(g_root, &st) != 0 || !S_ISDIR(st.st_mode))
    {
        g_root[0] = '\0';
        return -1;
    }
    g_mounted = 1;
    return 0;
}

static void pc_unmount(void)
{
    g_mounted = 0;
    g_root[0] = '\0';
}

static int pc_exists(const char *path)
{
    char full[FS_MAX_PATH * 2];
    struct stat st;

    if (build_path(full, sizeof(full), path) != 0)
    {
        return 0;
    }
    return stat(full, &st) == 0;
}

static int pc_read_file(const char *path, char **buffer, size_t *length)
{
    char  full[FS_MAX_PATH * 2];
    FILE *f;
    long  size;
    char *buf;

    if (build_path(full, sizeof(full), path) != 0)
    {
        return -1;
    }

    f = fopen(full, "rb");
    if (f == NULL)
    {
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0)
    {
        fclose(f);
        return -1;
    }
    size = ftell(f);
    if (size < 0 || size > (8 * 1024 * 1024L))
    {
        fclose(f);   /* 拒绝荒谬的大小（坏脚本 / 失控的写入） */
        return -1;
    }
    rewind(f);

    /* 与系统其他部分使用同一个堆（CONFIG_MEM_SIZE）：fs_read_file()
     * 的缓冲区用 fs_free() 释放，也就是 wsn_mem_free()。 */
    if ((size_t)size + 1u > (size_t)0x7FFFFFF0u)
    {
        fclose(f);
        return -1;
    }
    buf = (char *)wsn_mem_alloc((WSN_U32)size + 1u);
    if (buf == NULL)
    {
        fclose(f);
        return -1;
    }
    if (size > 0 && fread(buf, 1, (size_t)size, f) != (size_t)size)
    {
        WSN_U8 *p = (WSN_U8 *)buf;

        wsn_mem_free(&p);
        fclose(f);
        return -1;
    }
    buf[size] = '\0';
    fclose(f);

    *buffer = buf;
    *length = (size_t)size;
    return 0;
}

static int pc_write_file(const char *path, const void *data, size_t length)
{
    char  full[FS_MAX_PATH * 2];
    FILE *f;
    int   ok;

    if (build_path(full, sizeof(full), path) != 0)
    {
        return -1;
    }
    f = fopen(full, "wb");
    if (f == NULL)
    {
        return -1;
    }
    ok = (length == 0) || (fwrite(data, 1, length, f) == length);
    fclose(f);
    return ok ? 0 : -1;
}

static int cmp_entry(const void *a, const void *b)
{
    return strcmp(((const fs_entry_t *)a)->name, ((const fs_entry_t *)b)->name);
}

static int pc_list(const char *dir, fs_entry_t *entries, int max_entries)
{
    char            full[FS_MAX_PATH * 2];
    DIR            *d;
    struct dirent  *de;
    int             count = 0;

    if (build_path(full, sizeof(full), dir) != 0)
    {
        return -1;
    }
    d = opendir(full);
    if (d == NULL)
    {
        return -1;
    }

    while ((de = readdir(d)) != NULL)
    {
        size_t name_len;

        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
        {
            continue;
        }
        name_len = strlen(de->d_name);
        if (name_len >= FS_MAX_NAME)
        {
            continue;   /* 对条目结构体来说太长 */
        }

        if (entries != NULL && count < max_entries)
        {
            char        child[FS_MAX_PATH * 2];
            struct stat st;
            size_t      base_len = strlen(full);

            entries[count].name[0] = '\0';
            strcpy(entries[count].name, de->d_name);

            /* 为 stat 调用拼出 root/dir/name。 */
            if (base_len + 1 + name_len < sizeof(child))
            {
                memcpy(child, full, base_len);
                child[base_len] = '/';
                memcpy(child + base_len + 1, de->d_name, name_len + 1);
                if (stat(child, &st) == 0)
                {
                    entries[count].is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
                    entries[count].size   = (uint32_t)st.st_size;
                }
            }
        }
        count++;
    }
    closedir(d);

    if (entries != NULL && count > max_entries)
    {
        count = max_entries;
    }
    if (entries != NULL && count > 1)
    {
        qsort(entries, (size_t)count, sizeof(entries[0]), cmp_entry);
    }
    return count;
}

static void pc_free_buffer(void *buffer)
{
    WSN_U8 *p = (WSN_U8 *)buffer;

    if (p == NULL)
    {
        return;
    }
    wsn_mem_free(&p);
}

static const fs_backend_t g_pc_backend =
{
    pc_default_root,
    pc_mount,
    pc_unmount,
    pc_exists,
    pc_read_file,
    pc_write_file,
    pc_list,
    pc_free_buffer
};

const fs_backend_t *fs_backend_get(void)
{
    return &g_pc_backend;
}
