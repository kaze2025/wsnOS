/**
 * @file fs.c
 * 文件系统分发层：挂载记录、路径校验，以及向所链接后端的转发
 * （参见 fs_backend_pc.c）。
 *
 * 把检查集中在这里，可以让每个后端的行为保持一致：不允许 “..” 穿越、
 * 不允许宿主绝对路径、同一时刻只允许一个挂载点。
 */

#include "fs.h"

#include <string.h>

static char g_root[FS_MAX_PATH];
static int  g_mounted;

/* 拒绝空路径、过长路径以及任何 “..” 成分。 */
static int path_valid(const char *path)
{
    const char *p;

    if (path == NULL || path[0] == '\0')
    {
        return 0;
    }
    if (strlen(path) >= FS_MAX_PATH)
    {
        return 0;
    }
    for (p = path; *p != '\0'; p++)
    {
        if (p[0] == '.' && p[1] == '.' &&
            (p[2] == '\0' || p[2] == '/' || p[2] == '\\'))
        {
            return 0;
        }
    }
    return 1;
}

const fs_backend_t *fs_backend_get(void);

int fs_mount(const char *root)
{
    const fs_backend_t *b = fs_backend_get();

    if (g_mounted)
    {
        return -1;
    }
    if (root == NULL)
    {
        root = b->default_root();
    }
    if (root == NULL || strlen(root) >= sizeof(g_root))
    {
        return -1;
    }
    if (b->mount(root) != 0)
    {
        return -1;
    }

    strcpy(g_root, root);
    g_mounted = 1;
    return 0;
}

void fs_unmount(void)
{
    if (g_mounted)
    {
        fs_backend_get()->unmount();
        g_mounted = 0;
        g_root[0] = '\0';
    }
}

int fs_is_mounted(void)
{
    return g_mounted;
}

const char *fs_root(void)
{
    return g_root;
}

int fs_exists(const char *path)
{
    if (!g_mounted || !path_valid(path))
    {
        return 0;
    }
    return fs_backend_get()->exists(path);
}

int fs_read_file(const char *path, char **buffer, size_t *length)
{
    if (!g_mounted || !path_valid(path) || buffer == NULL || length == NULL)
    {
        return -1;
    }
    return fs_backend_get()->read_file(path, buffer, length);
}

int fs_write_file(const char *path, const void *data, size_t length)
{
    if (!g_mounted || !path_valid(path) || data == NULL)
    {
        return -1;
    }
    return fs_backend_get()->write_file(path, data, length);
}

int fs_list(const char *dir, fs_entry_t *entries, int max_entries)
{
    if (!g_mounted)
    {
        return -1;
    }
    if (dir == NULL || dir[0] == '\0')
    {
        dir = "/";
    }
    if (strcmp(dir, "/") != 0 && !path_valid(dir))
    {
        return -1;
    }
    return fs_backend_get()->list(dir, entries, max_entries);
}

void fs_free(void *buffer)
{
    if (buffer != NULL)
    {
        fs_backend_get()->free_buffer(buffer);
    }
}
