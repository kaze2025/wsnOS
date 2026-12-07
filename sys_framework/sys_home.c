/**
 * @file sys_home.c
 * 主界面注册表：链表、重载与记住的选择。
 *
 * 框架不扫描任何目录直到产品给出索引路径（sys_home_index_dir()），也不
 * 认识任何具体的主界面：内置节点由产品注册，JS 节点从索引目录里扫描。
 * 链表每次重载都按「内置（注册顺序）→ 扫描」重建，最后一个节点的 next
 * 置 NULL；随后把 home_cfg 里记住的节点摘到表头 —— 框架永远显示表头。
 *
 * 脚本本身不在这里运行：JS 主界面由 sys_ui.c 在 UI 任务里启动和停止
 * （它替换了框架的整个一级界面，必须随导航同步）。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_home.h"

#include "sys_apps.h"
#include "sys_deck.h"
#include "sys_framework.h"

#include "fs.h"

#include "wsn_api.h"            /* 临时缓冲从堆里借 */

#include <stdio.h>
#include <string.h>

/* 产品注册的节点：只保存指针，产品保证结构生命周期。 */
static sys_home_node_t g_builtin[SYS_HOME_BUILTIN_MAX];
static int             g_builtin_count;

/* 扫描出来的 JS 节点：结构体与字符串都放在这里，重载时整体重建。
 * 没有 JS 引擎时这些槽位永远不会被填，直接不分配（16 x 228 字节）。 */
#if (CONFIG_JS > 0)
static struct
{
    sys_home_t home;
    char       name[40];
    char       icon[8];
    char       script[128];
} g_scan[SYS_HOME_SCAN_MAX];
static sys_home_node_t g_scan_node[SYS_HOME_SCAN_MAX];
static int             g_scan_count;
#endif

static sys_home_node_t *g_head;

static char g_index_dir[128];

/* 有界拷贝：截断并且永远以 NUL 结尾。扫描来的长度编译期未知，用 strncpy
 * 会触发 -Wstringop-truncation（它的语义本来就容易漏掉终止符）。 */
static void copy_str(char *dst, unsigned len, const char *src)
{
    unsigned i;

    for (i = 0; i + 1 < len && src[i] != '\0'; i++)
    {
        dst[i] = src[i];
    }
    dst[i] = '\0';
}

/*----------------------------------------------------------------------------
 * 身份 key
 *--------------------------------------------------------------------------*/
int sys_home_key(const sys_home_t *home, char *buf, unsigned len)
{
    const char *id;
    int         n;

    if (home == NULL || buf == NULL || len == 0)
    {
        return -1;
    }

    if (home->kind == SYS_HOME_C)
    {
        id = (home->id != NULL && home->id[0] != '\0') ? home->id : home->name;
        if (id == NULL)
        {
            return -1;
        }
        n = snprintf(buf, len, "c:%s", id);
    }
    else
    {
        if (home->script == NULL)
        {
            return -1;
        }
        n = snprintf(buf, len, "js:%s", home->script);
    }

    return (n > 0 && (unsigned)n < len) ? 0 : -1;
}

/* 读 home_cfg 的第一行身份；没有、读不出或格式不认识时返回 -1。 */
static int stored_key(char *buf, unsigned len)
{
    char  *data = NULL;
    size_t n    = 0;
    size_t i;

    if (!fs_is_mounted() && fs_mount(NULL) != 0)
    {
        return -1;
    }
    if (fs_read_file(sys_home_cfg(), &data, &n) != 0 || data == NULL)
    {
        return -1;
    }

    if (n >= len)
    {
        n = len - 1;
    }
    for (i = 0; i < n; i++)
    {
        if (data[i] == '\r' || data[i] == '\n')
        {
            break;
        }
        buf[i] = data[i];
    }
    buf[i] = '\0';
    fs_free(data);

    if (buf[0] == '\0' ||
        (strncmp(buf, "c:", 2) != 0 && strncmp(buf, "js:", 3) != 0))
    {
        SYS_HAL->log("[home] saved selection '%s' is not a key, ignoring\r\n",
                     buf);
        return -1;
    }
    return 0;
}

/* 选择变了：让 sys_deck.c 整份重写配置（第 0 行主界面 + 第 1..N 行一级
 * 页面）。只写一行的时代结束了 —— 那样会把一级页面冲掉。 */
static void write_key(const char *key)
{
    (void)key;                  /* 表头已经换好了，sys_deck_save() 自己取 */
    (void)sys_deck_save();
}

/*----------------------------------------------------------------------------
 * 链表
 *--------------------------------------------------------------------------*/
/* 把 @p node 从它所在的位置摘下来插到表头。尾节点仍然以 NULL 收尾：
 * 摘链时 @p prev->next 接上 @p node->next（可能正是 NULL）。 */
static void link_to_front(sys_home_node_t *prev, sys_home_node_t *node)
{
    if (prev == NULL)
    {
        return;                 /* 已经在表头 */
    }
    prev->next = node->next;
    node->next = g_head;
    g_head     = node;
}

static void append_node(sys_home_node_t *node, sys_home_node_t **tail)
{
    node->next = NULL;
    if (*tail == NULL)
    {
        g_head = node;
    }
    else
    {
        (*tail)->next = node;
    }
    *tail = node;
}

/* 按 key 找到节点并把它移到表头；找不到时链表保持原样。 */
static void restore_head(const char *key)
{
    sys_home_node_t *prev = NULL;
    sys_home_node_t *node;
    char             buf[SYS_HOME_KEY_MAX];

    for (node = g_head; node != NULL; prev = node, node = node->next)
    {
        if (sys_home_key(node->home, buf, sizeof(buf)) == 0 &&
            strcmp(buf, key) == 0)
        {
            link_to_front(prev, node);
            return;
        }
    }
    SYS_HAL->log("[home] saved '%s' is not installed, showing the first\r\n",
                 key);
}

void sys_home_reload(void)
{
    sys_home_node_t *tail = NULL;
    int              i;

    g_head = NULL;
#if (CONFIG_JS > 0)
    g_scan_count = 0;
#endif

    /* 1. 内置节点，按注册顺序。 */
    for (i = 0; i < g_builtin_count; i++)
    {
        append_node(&g_builtin[i], &tail);
    }

    /* 2. 索引目录里的 JS 主界面。扫描结果（16 x sys_app_t 约 3 KB）只在
     *    这一轮重载里用：从堆里借，用完就还，框架的静态 RAM 不背它。 */
#if (CONFIG_JS > 0)
    if (g_index_dir[0] != '\0')
    {
        int        n;
        sys_app_t *scan = (sys_app_t *)wsn_mem_alloc(
            (WSN_U32)(SYS_HOME_SCAN_MAX * sizeof(sys_app_t)));

        if (scan == NULL)
        {
            SYS_HAL->log("[home] out of memory, JS faces skipped\r\n");
        }
        else
        {
            n = sys_apps_scan_dir(g_index_dir, scan, SYS_HOME_SCAN_MAX);
            if (n > SYS_HOME_SCAN_MAX)
            {
                n = SYS_HOME_SCAN_MAX;
            }

            for (i = 0; i < n; i++)
            {
                int         s = g_scan_count;
                sys_home_t *h = &g_scan[s].home;

                memset(h, 0, sizeof(*h));
                copy_str(g_scan[s].name, sizeof(g_scan[s].name), scan[i].name);
                copy_str(g_scan[s].icon, sizeof(g_scan[s].icon), scan[i].icon);
                copy_str(g_scan[s].script, sizeof(g_scan[s].script),
                         scan[i].path);

                h->kind   = SYS_HOME_JS;
                h->id     = g_scan[s].name;
                h->name   = g_scan[s].name;
                h->icon   = g_scan[s].icon;
                h->color  = scan[i].color;
                h->script = g_scan[s].script;

                g_scan_node[s].home = h;
                append_node(&g_scan_node[s], &tail);
                g_scan_count++;
            }
            wsn_mem_free((WSN_U8 **)&scan);
        }
    }
#endif /* CONFIG_JS */

    /* 3. 恢复记住的选择：摘链插到表头（尾节点仍以 NULL 收尾）。 */
    if (g_head != NULL)
    {
        char key[SYS_HOME_KEY_MAX];

        if (stored_key(key, sizeof(key)) == 0)
        {
            restore_head(key);
        }
    }

    {
        char key[SYS_HOME_KEY_MAX] = "";

        if (g_head != NULL)
        {
            (void)sys_home_key(g_head->home, key, sizeof(key));
        }
        SYS_HAL->log("[home] %d node(s), head=%s\r\n", sys_home_count(),
                     (key[0] != '\0') ? key : "(none)");
    }
}

int sys_home_count(void)
{
    const sys_home_node_t *node;
    int                    count = 0;

    for (node = g_head; node != NULL; node = node->next)
    {
        count++;
    }
    return count;
}

const sys_home_t *sys_home_at(int idx)
{
    const sys_home_node_t *node;
    int                    i = 0;

    if (idx < 0)
    {
        return NULL;
    }
    for (node = g_head; node != NULL; node = node->next, i++)
    {
        if (i == idx)
        {
            return node->home;
        }
    }
    return NULL;
}

int sys_home_select(const sys_home_t *home)
{
    sys_home_node_t *prev = NULL;
    sys_home_node_t *node;
    char             key[SYS_HOME_KEY_MAX];

    if (home == NULL)
    {
        return -1;
    }

    /* 只接受当前链表里的节点：重载可能让旧指针失效。 */
    for (node = g_head; node != NULL; prev = node, node = node->next)
    {
        if (node->home == home)
        {
            break;
        }
    }
    if (node == NULL)
    {
        return -1;
    }

    link_to_front(prev, node);

    if (sys_home_key(home, key, sizeof(key)) == 0)
    {
        write_key(key);
        SYS_HAL->log("[home] head is now %s\r\n", key);
    }
    return 0;
}

const char *sys_home_dir(void)
{
    return g_index_dir;
}

/*----------------------------------------------------------------------------
 * 产品注册
 *--------------------------------------------------------------------------*/
int sys_home_register(const sys_home_t *home)
{
    char key[SYS_HOME_KEY_MAX];
    int  i;

    if (home == NULL)
    {
        return -1;
    }
    if (g_builtin_count >= SYS_HOME_BUILTIN_MAX)
    {
        SYS_HAL->log("[home] registration refused: table is full\r\n");
        return -1;
    }
    if (sys_home_key(home, key, sizeof(key)) != 0)
    {
        SYS_HAL->log("[home] registration refused: no id/script\r\n");
        return -1;
    }
    for (i = 0; i < g_builtin_count; i++)
    {
        char other[SYS_HOME_KEY_MAX];

        if (sys_home_key(g_builtin[i].home, other, sizeof(other)) == 0 &&
            strcmp(other, key) == 0)
        {
            SYS_HAL->log("[home] registration refused: duplicate %s\r\n", key);
            return -1;
        }
    }

    g_builtin[g_builtin_count].home = home;
    g_builtin[g_builtin_count].next = NULL;
    g_builtin_count++;

    SYS_HAL->log("[home] %s registered (%s)\r\n",
                 (home->name != NULL) ? home->name : "?",
                 (home->kind == SYS_HOME_C) ? "built-in C" : "script");
    return 0;
}

void sys_home_index_dir(const char *dir)
{
    if (dir == NULL)
    {
        g_index_dir[0] = '\0';
        return;
    }
    copy_str(g_index_dir, sizeof(g_index_dir), dir);
}

const sys_home_t *sys_home_first(void)
{
    return (g_head != NULL) ? g_head->home : NULL;
}

#else /* !(CONFIG_LVGL && CONFIG_JS) */

#include "sys_home.h"

int  sys_home_register(const sys_home_t *home) { (void)home; return -1; }
void sys_home_index_dir(const char *dir) { (void)dir; }
const sys_home_t *sys_home_first(void) { return NULL; }

void sys_home_reload(void) { }
int  sys_home_count(void) { return 0; }
const sys_home_t *sys_home_at(int idx) { (void)idx; return NULL; }
int  sys_home_select(const sys_home_t *home) { (void)home; return -1; }
const char *sys_home_dir(void) { return ""; }
int  sys_home_key(const sys_home_t *home, char *buf, unsigned len)
{
    (void)home; (void)buf; (void)len; return -1;
}

#endif /* CONFIG_LVGL && CONFIG_JS */
