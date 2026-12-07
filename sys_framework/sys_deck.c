/**
 * @file sys_deck.c
 * 一级界面链表：表头（主界面）+ 内置 C 应用页 + 已安装的 JS 小程序。
 *
 * 链表与持久化都在这里，页面对象由 sys_ui.c 填进来（本文件只存指针，
 * 不碰 LVGL）。配置沿用 home_cfg：
 *
 *     c:clock                             <- 第 0 行：主界面
 *     js:watch/apps/music/main.js         <- 一级页面，按显示顺序
 *     c:timer
 *
 * 增删调序都立即整份写回，然后通知框架重建分页器。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_deck.h"

#include "sys_apps.h"
#include "sys_framework.h"
#include "sys_home.h"

#include "fs.h"

#include "wsn_api.h"            /* 临时缓冲从堆里借 */

#include <stdio.h>
#include <string.h>

/* 候选应用最多收多少个：与启动器一致（SYS_APP_MAX = 16）。
 * 以前是 32，那份暂存就要 6 KB；启动器本来只列 16 个，多出来的候选
 * 也没法出现在一级界面里，所以按启动器的上限收。 */
#define SYS_DECK_SCAN_MAX  SYS_APP_MAX

/* 链表节点。page 只是框架存进来的分页器页面，本文件不碰它。 */
typedef struct sys_deck_node_s
{
    sys_deck_kind_t          kind;
    char                     key[SYS_DECK_KEY_MAX];
    char                     name[40];
    char                     icon[8];
    uint32_t                 color;
    const sys_deck_app_t    *c;         /* kind == SYS_DECK_C */
    struct _lv_obj_t        *page;      /* 分页器里对应的页   */
    struct sys_deck_node_s  *next;      /* 尾节点必须是 NULL  */
} sys_deck_node_t;

/* 产品注册的内置 C 应用页。 */
static const sys_deck_app_t *g_reg[SYS_DECK_REG_MAX];
static int                   g_reg_count;

/* 节点池：0..g_count-2 依次是链表里表头之后的节点。 */
static sys_deck_node_t       g_pool[SYS_DECK_MAX];
static sys_deck_node_t       g_head;
static int                   g_count = 1;

/* 扫描结果暂存：16 x sys_app_t 约 3 KB。只在扫描 / 列候选时需要，
 * 从堆里借（首次扫描分配，进程内复用），框架的静态 RAM 不背它。 */
static sys_app_t            *g_scan_tmp;
static int                   g_scan_cnt;

/* 整份配置的写入缓冲（主界面一行 + 每个一级页面一行）也是一次性的，
 * 由 sys_deck_save() 现借现还。 */

static void (*g_change_cb)(void);

/* 有界拷贝：截断并且永远以 NUL 结尾。 */
static void copy_str(char *dst, unsigned len, const char *src)
{
    unsigned i;

    if (src == NULL)
    {
        src = "";
    }
    for (i = 0; i + 1 < len && src[i] != '\0'; i++)
    {
        dst[i] = src[i];
    }
    dst[i] = '\0';
}

/*----------------------------------------------------------------------------
 * 身份 key
 *--------------------------------------------------------------------------*/
/* 内置 C 应用页的身份："c:<id>"（id 为空时退回 name）。 */
static int key_of_c_app(const sys_deck_app_t *app, char *buf, unsigned len)
{
    const char *id;
    int         n;

    if (app == NULL)
    {
        return -1;
    }
    id = (app->id != NULL && app->id[0] != '\0') ? app->id : app->name;
    if (id == NULL || id[0] == '\0')
    {
        return -1;
    }
    n = snprintf(buf, len, "c:%s", id);
    return (n > 0 && (unsigned)n < len) ? 0 : -1;
}

/* 注册表里 key 对应的 C 应用。 */
static const sys_deck_app_t *find_reg(const char *key)
{
    char buf[SYS_DECK_KEY_MAX];
    int  i;

    for (i = 0; i < g_reg_count; i++)
    {
        if (key_of_c_app(g_reg[i], buf, sizeof(buf)) == 0 &&
            strcmp(buf, key) == 0)
        {
            return g_reg[i];
        }
    }
    return NULL;
}

/* 扫描已安装的小程序（结果留在 g_scan_tmp 里）。 */
static void scan_apps(void)
{
    if (g_scan_tmp == NULL)
    {
        g_scan_tmp = (sys_app_t *)wsn_mem_alloc(
            (WSN_U32)(SYS_DECK_SCAN_MAX * sizeof(sys_app_t)));
        if (g_scan_tmp == NULL)
        {
            SYS_HAL->log("[deck] out of memory, no app candidates\r\n");
            g_scan_cnt = 0;
            return;
        }
    }

    g_scan_cnt = sys_apps_scan_dir(sys_apps_dir(), g_scan_tmp,
                                   SYS_DECK_SCAN_MAX);
    if (g_scan_cnt < 0)
    {
        g_scan_cnt = 0;
    }
    if (g_scan_cnt > SYS_DECK_SCAN_MAX)
    {
        g_scan_cnt = SYS_DECK_SCAN_MAX;
    }
}

/* 入口路径对应的已安装小程序。 */
static const sys_app_t *find_installed(const char *path)
{
    int i;

    for (i = 0; i < g_scan_cnt; i++)
    {
        if (strcmp(g_scan_tmp[i].path, path) == 0)
        {
            return &g_scan_tmp[i];
        }
    }
    return NULL;
}

/*----------------------------------------------------------------------------
 * 链表
 *--------------------------------------------------------------------------*/
static sys_deck_node_t *node_at(int idx)
{
    sys_deck_node_t *node;
    int              i = 0;

    if (idx <= 0)
    {
        return NULL;
    }
    for (node = g_head.next; node != NULL; node = node->next, i++)
    {
        if (i == idx - 1)
        {
            return node;
        }
    }
    return NULL;
}

static sys_deck_node_t *find_node(const char *key)
{
    sys_deck_node_t *node;

    for (node = g_head.next; node != NULL; node = node->next)
    {
        if (strcmp(node->key, key) == 0)
        {
            return node;
        }
    }
    return NULL;
}

/* 按 @p order（节点池下标）重排链表：内容搬进池的前 n 格，然后顺序串好，
 * 尾节点以 NULL 收尾。 */
static void apply_order(const int *order, int n)
{
    sys_deck_node_t *tmp;
    int              i;

    if (n <= 0)
    {
        g_head.next = NULL;
        g_count     = 1;
        return;
    }

    /* 重排是"按 order 取旧节点"的置换，需要一个临时副本。它只在这一次
     * 重排里用，从堆里借，用完就还。 */
    tmp = (sys_deck_node_t *)wsn_mem_alloc(
        (WSN_U32)(n * (int)sizeof(sys_deck_node_t)));
    if (tmp == NULL)
    {
        SYS_HAL->log("[deck] out of memory, page order not applied\r\n");
        return;
    }

    for (i = 0; i < n; i++)
    {
        tmp[i] = g_pool[order[i]];
    }
    for (i = 0; i < n; i++)
    {
        g_pool[i] = tmp[i];
        g_pool[i].next = (i + 1 < n) ? &g_pool[i + 1] : NULL;
    }
    wsn_mem_free((WSN_U8 **)&tmp);

    g_head.next = &g_pool[0];
    g_count     = 1 + n;
}

/* 把身份 key 解析成一个节点；认不出来返回 -1。 */
static int fill_node(sys_deck_node_t *node, const char *key)
{
    memset(node, 0, sizeof(*node));
    copy_str(node->key, sizeof(node->key), key);

    if (strncmp(key, "c:", 2) == 0)
    {
        const sys_deck_app_t *app = find_reg(key);

        if (app == NULL)
        {
            return -1;
        }
        node->kind = SYS_DECK_C;
        node->c    = app;
        copy_str(node->name, sizeof(node->name),
                 (app->name != NULL) ? app->name : key);
        copy_str(node->icon, sizeof(node->icon),
                 (app->icon != NULL) ? app->icon : "");
        node->color = app->color;
        return 0;
    }

#if (CONFIG_JS > 0)
    if (strncmp(key, "js:", 3) == 0)
    {
        const sys_app_t *app = find_installed(key + 3);

        if (app == NULL)
        {
            return -1;
        }
        if (!app->resident)
        {
            /* 阻塞式脚本会冻住框架：它当不了活页。 */
            return -2;
        }
        node->kind = SYS_DECK_JS;
        copy_str(node->name, sizeof(node->name), app->name);
        copy_str(node->icon, sizeof(node->icon), app->icon);
        node->color = app->color;
        return 0;
    }
#else
    if (strncmp(key, "js:", 3) == 0)
    {
        return -3;              /* 这个构建没有 JS：JS 页不存在 */
    }
#endif

    return -1;
}

/* 把一行配置解析成节点挂到表尾；认不出来的行跳过并记日志。 */
static void append_key(const char *key)
{
    sys_deck_node_t *tail;
    sys_deck_node_t *node;
    int              rc;

    if (strcmp(key, SYS_DECK_HOME_KEY) == 0 || find_node(key) != NULL)
    {
        return;
    }
    if (g_count - 1 >= SYS_DECK_MAX)
    {
        SYS_HAL->log("[deck] too many pages, '%s' ignored\r\n", key);
        return;
    }

    node = &g_pool[g_count - 1];
    rc   = fill_node(node, key);
    if (rc != 0)
    {
        SYS_HAL->log("[deck] '%s' is %s, ignored\r\n", key,
                     (rc == -2) ? "not frame driven"
                     : (rc == -3) ? "a JS page in a build without JS"
                                  : "not installed");
        return;
    }

    node->next = NULL;
    if (g_head.next == NULL)
    {
        g_head.next = node;
    }
    else
    {
        for (tail = &g_head; tail->next != NULL; tail = tail->next)
        {
            /* 走到尾节点 */
        }
        tail->next = node;
    }
    g_count++;
}

/* 读 home_cfg 第 1..N 行（第 0 行是主界面，归 sys_home.c）。 */
static void load_cfg(void)
{
    char  *data = NULL;
    size_t n    = 0;
    size_t i    = 0;
    int    line = 0;

    if (!fs_is_mounted() && fs_mount(NULL) != 0)
    {
        return;
    }
    if (fs_read_file(sys_home_cfg(), &data, &n) != 0 || data == NULL)
    {
        return;
    }

    while (i < n)
    {
        size_t start = i;
        size_t end;

        while (i < n && data[i] != '\n')
        {
            i++;
        }
        end = i;
        if (i < n)
        {
            i++;
        }
        while (end > start && (data[end - 1] == '\r' ||
                               data[end - 1] == ' ' ||
                               data[end - 1] == '\t'))
        {
            end--;
        }

        if (line > 0 && end > start)
        {
            char   buf[SYS_DECK_KEY_MAX];
            size_t len = end - start;

            if (len >= sizeof(buf))
            {
                len = sizeof(buf) - 1;
            }
            memcpy(buf, data + start, len);
            buf[len] = '\0';
            append_key(buf);
        }
        line++;
    }
    fs_free(data);
}

void sys_deck_reload(void)
{
    memset(&g_head, 0, sizeof(g_head));
    g_head.kind = SYS_DECK_HOME;
    copy_str(g_head.key, sizeof(g_head.key), SYS_DECK_HOME_KEY);
    g_count = 1;

    scan_apps();
    load_cfg();

    SYS_HAL->log("[deck] %d page(s), %d candidate(s)\r\n", g_count - 1,
                 sys_deck_candidates(NULL, 0));
}

/*----------------------------------------------------------------------------
 * 持久化
 *--------------------------------------------------------------------------*/
int sys_deck_save(void)
{
    const sys_home_t *home = sys_home_first();
    sys_deck_node_t  *node;
    char              key[SYS_HOME_KEY_MAX];
    char             *buf;
    size_t            used = 0;
    const size_t      cap = (size_t)(SYS_HOME_KEY_MAX + 2) *
                            (size_t)(SYS_DECK_MAX + 1) + 8u;
    int               n;

    /* 整份 home.cfg 的写回缓冲：一页一行，只在这次写入里用，从堆里借。 */
    buf = (char *)wsn_mem_alloc((WSN_U32)cap);
    if (buf == NULL)
    {
        SYS_HAL->log("[deck] out of memory, pages not saved\r\n");
        return -1;
    }

    key[0] = '\0';
    if (home != NULL)
    {
        (void)sys_home_key(home, key, sizeof(key));
    }

    if (key[0] != '\0')
    {
        n = snprintf(buf, cap, "%s\n", key);
        used = (n > 0) ? (size_t)n : 0;
    }

    for (node = g_head.next; node != NULL; node = node->next)
    {
        if (used + strlen(node->key) + 2 > cap)
        {
            break;
        }
        n = snprintf(buf + used, cap - used, "%s\n", node->key);
        if (n <= 0)
        {
            break;
        }
        used += (size_t)n;
    }

    if (used == 0)
    {
        wsn_mem_free((WSN_U8 **)&buf);
        return -1;
    }
    if (!fs_is_mounted() && fs_mount(NULL) != 0)
    {
        SYS_HAL->log("[deck] no filesystem, pages not saved\r\n");
        wsn_mem_free((WSN_U8 **)&buf);
        return -1;
    }
    if (fs_write_file(sys_home_cfg(), buf, used) != 0)
    {
        SYS_HAL->log("[deck] %s not writable, pages not saved\r\n",
                     sys_home_cfg());
        wsn_mem_free((WSN_U8 **)&buf);
        return -1;
    }
    wsn_mem_free((WSN_U8 **)&buf);
    return 0;
}

/* 链表变了：先落盘，再让框架重建分页器。 */
static void did_change(void)
{
    (void)sys_deck_save();
    if (g_change_cb != NULL)
    {
        g_change_cb();
    }
}

void sys_deck_set_change_cb(void (*cb)(void))
{
    g_change_cb = cb;
}

/*----------------------------------------------------------------------------
 * 查询
 *--------------------------------------------------------------------------*/
int sys_deck_count(void)
{
    return g_count;
}

const char *sys_deck_name(int idx)
{
    sys_deck_node_t  *node;
    const sys_home_t *home;

    if (idx == 0)
    {
        home = sys_home_first();
        return (home != NULL && home->name != NULL) ? home->name : "主界面";
    }
    node = node_at(idx);
    return (node != NULL) ? node->name : NULL;
}

const char *sys_deck_key(int idx, char *buf, unsigned len)
{
    sys_deck_node_t *node;

    if (buf == NULL || len == 0)
    {
        return NULL;
    }
    if (idx == 0)
    {
        copy_str(buf, len, SYS_DECK_HOME_KEY);
        return buf;
    }
    node = node_at(idx);
    if (node == NULL)
    {
        return NULL;
    }
    copy_str(buf, len, node->key);
    return buf;
}

int sys_deck_index(const char *key)
{
    int i;

    if (key == NULL)
    {
        return -1;
    }
    if (strcmp(key, SYS_DECK_HOME_KEY) == 0)
    {
        return 0;
    }
    for (i = 1; i < g_count; i++)
    {
        sys_deck_node_t *node = node_at(i);

        if (node != NULL && strcmp(node->key, key) == 0)
        {
            return i;
        }
    }
    return -1;
}

void sys_deck_set_page(int idx, struct _lv_obj_t *page)
{
    sys_deck_node_t *node = node_at(idx);

    if (node != NULL)
    {
        node->page = page;
    }
}

struct _lv_obj_t *sys_deck_page_at(int idx)
{
    sys_deck_node_t *node = node_at(idx);

    return (node != NULL) ? node->page : NULL;
}

const sys_deck_app_t *sys_deck_app_at(int idx)
{
    sys_deck_node_t *node = node_at(idx);

    return (node != NULL && node->kind == SYS_DECK_C) ? node->c : NULL;
}

const char *sys_deck_path_at(int idx)
{
    sys_deck_node_t *node = node_at(idx);

    if (node == NULL || node->kind != SYS_DECK_JS)
    {
        return NULL;
    }
    return node->key + 3;
}

int sys_deck_index_of_path(const char *path)
{
    int i;

    if (path == NULL || path[0] == '\0')
    {
        return -1;
    }
    for (i = 1; i < g_count; i++)
    {
        const char *p = sys_deck_path_at(i);

        if (p != NULL && strcmp(p, path) == 0)
        {
            return i;
        }
    }
    return -1;
}

/*----------------------------------------------------------------------------
 * 增删调序
 *--------------------------------------------------------------------------*/
int sys_deck_add(const char *key)
{
    sys_deck_node_t *tail;
    sys_deck_node_t *node;
    int              rc;

    if (key == NULL || key[0] == '\0' ||
        strcmp(key, SYS_DECK_HOME_KEY) == 0)
    {
        return -1;
    }
    if (find_node(key) != NULL)
    {
        return -1;              /* 已经在一级页面里 */
    }
    if (g_count - 1 >= SYS_DECK_MAX)
    {
        SYS_HAL->log("[deck] no room for '%s'\r\n", key);
        return -1;
    }

    node = &g_pool[g_count - 1];
    rc   = fill_node(node, key);
    if (rc != 0)
    {
        SYS_HAL->log("[deck] cannot add '%s' (rc %d)\r\n", key, rc);
        return -1;
    }

    node->next = NULL;
    if (g_head.next == NULL)
    {
        g_head.next = node;
    }
    else
    {
        for (tail = &g_head; tail->next != NULL; tail = tail->next)
        {
            /* 走到尾节点 */
        }
        tail->next = node;
    }
    g_count++;

    did_change();
    return g_count - 1;
}

int sys_deck_del(const char *key)
{
    int              order[SYS_DECK_MAX];
    sys_deck_node_t *node;
    int              n      = 0;
    int              found  = -1;
    int              i;

    if (key == NULL || strcmp(key, SYS_DECK_HOME_KEY) == 0)
    {
        return -1;              /* 主界面固化在第一页，不可删 */
    }
    for (node = g_head.next, i = 0; node != NULL; node = node->next, i++)
    {
        if (strcmp(node->key, key) == 0)
        {
            found = i;
        }
        else
        {
            order[n++] = (int)(node - g_pool);
        }
    }
    if (found < 0)
    {
        return -1;
    }

    apply_order(order, n);
    did_change();
    return 0;
}

int sys_deck_move(int from, int to)
{
    int order[SYS_DECK_MAX];
    sys_deck_node_t *node;
    int i;

    if (from < 1 || to < 1 || from >= g_count || to >= g_count ||
        from == to)
    {
        return -1;              /* 第一个应用页之前总是主界面 */
    }
    for (node = g_head.next, i = 0; node != NULL; node = node->next, i++)
    {
        order[i] = (int)(node - g_pool);
    }
    {
        int v = order[from - 1];

        if (to > from)
        {
            memmove(&order[from - 1], &order[from],
                    (size_t)(to - from) * sizeof(int));
        }
        else
        {
            memmove(&order[to], &order[to - 1],
                    (size_t)(from - to) * sizeof(int));
        }
        order[to - 1] = v;
    }

    apply_order(order, g_count - 1);
    did_change();
    return 0;
}

/*----------------------------------------------------------------------------
 * 候选（设置界面用）
 *--------------------------------------------------------------------------*/
int sys_deck_candidates(sys_deck_cand_t *out, int max)
{
    int  n = 0;
    int  i;
    char key[SYS_DECK_KEY_MAX];

    if (out == NULL)
    {
        scan_apps();            /* 只问总数（框架启动时打日志用） */
        return g_reg_count + g_scan_cnt;
    }
    if (max <= 0)
    {
        return 0;
    }

    /* 内置 C 应用页：产品注册的都在这里。 */
    for (i = 0; i < g_reg_count && n < max; i++)
    {
        sys_deck_cand_t *c = &out[n];

        if (key_of_c_app(g_reg[i], key, sizeof(key)) != 0)
        {
            continue;
        }
        memset(c, 0, sizeof(*c));
        copy_str(c->key, sizeof(c->key), key);
        copy_str(c->name, sizeof(c->name),
                 (g_reg[i]->name != NULL) ? g_reg[i]->name : key);
        copy_str(c->icon, sizeof(c->icon),
                 (g_reg[i]->icon != NULL) ? g_reg[i]->icon : "");
        c->color    = g_reg[i]->color;
        c->resident = 1;
        n++;
    }

    /* 已安装的小程序。 */
    scan_apps();
    for (i = 0; i < g_scan_cnt && n < max; i++)
    {
        sys_deck_cand_t *c = &out[n];

        snprintf(key, sizeof(key), "js:%s", g_scan_tmp[i].path);
        memset(c, 0, sizeof(*c));
        copy_str(c->key, sizeof(c->key), key);
        copy_str(c->name, sizeof(c->name), g_scan_tmp[i].name);
        copy_str(c->icon, sizeof(c->icon), g_scan_tmp[i].icon);
        c->color    = g_scan_tmp[i].color;
        c->resident = g_scan_tmp[i].resident;
        n++;
    }

    for (i = 0; i < n; i++)
    {
        int idx = sys_deck_index(out[i].key);

        out[i].in_deck    = (idx > 0);
        out[i].deck_index = idx;
    }
    return n;
}

/*----------------------------------------------------------------------------
 * 注册
 *--------------------------------------------------------------------------*/
int sys_deck_register(const sys_deck_app_t *app)
{
    char key[SYS_DECK_KEY_MAX];
    int  i;

    if (app == NULL || key_of_c_app(app, key, sizeof(key)) != 0)
    {
        return -1;
    }
    if (g_reg_count >= SYS_DECK_REG_MAX)
    {
        SYS_HAL->log("[deck] register table full\r\n");
        return -1;
    }
    for (i = 0; i < g_reg_count; i++)
    {
        char other[SYS_DECK_KEY_MAX];

        if (key_of_c_app(g_reg[i], other, sizeof(other)) == 0 &&
            strcmp(other, key) == 0)
        {
            SYS_HAL->log("[deck] duplicate page %s\r\n", key);
            return -1;
        }
    }

    g_reg[g_reg_count++] = app;
    return 0;
}

#else /* !(CONFIG_LVGL && CONFIG_JS) */

#include "sys_deck.h"

void sys_deck_reload(void) {}
int  sys_deck_save(void) { return -1; }
void sys_deck_set_change_cb(void (*cb)(void)) { (void)cb; }
void sys_deck_set_page(int idx, struct _lv_obj_t *page)
{
    (void)idx; (void)page;
}
struct _lv_obj_t *sys_deck_page_at(int idx) { (void)idx; return NULL; }
const sys_deck_app_t *sys_deck_app_at(int idx) { (void)idx; return NULL; }
const char *sys_deck_path_at(int idx) { (void)idx; return NULL; }
int  sys_deck_index_of_path(const char *path) { (void)path; return -1; }

int  sys_deck_register(const sys_deck_app_t *app) { (void)app; return -1; }
int  sys_deck_count(void) { return 1; }
const char *sys_deck_name(int idx) { (void)idx; return NULL; }
const char *sys_deck_key(int idx, char *buf, unsigned len)
{
    (void)idx; (void)buf; (void)len;
    return NULL;
}
int  sys_deck_index(const char *key) { (void)key; return -1; }
int  sys_deck_add(const char *key) { (void)key; return -1; }
int  sys_deck_del(const char *key) { (void)key; return -1; }
int  sys_deck_move(int from, int to) { (void)from; (void)to; return -1; }
int  sys_deck_candidates(sys_deck_cand_t *out, int max)
{
    (void)out; (void)max;
    return 0;
}

#endif /* CONFIG_LVGL && CONFIG_JS */
