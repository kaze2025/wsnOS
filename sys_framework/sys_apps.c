/**
 * @file sys_apps.c
 * 从设备文件系统发现并运行可安装的小程序。
 *
 * 宿主做四件事：
 *
 *   1. 通过 wsnOS 的 fs_*() API（PC 上是 fs_win32/）扫描产品的应用目录
 *      （sys_apps_dir()）。
 *      一个入口要么是存放 "main.js" 及该应用自身资源的文件夹，
 *      要么是单独的 "<name>.js"；
 *   2. 读取每个入口脚本的 "// @name / @color / @icon" 头部，并保留给
 *      启动器网格；
 *   3. 绘制应用外框（标题栏 + 返回按钮），并在 UI 任务里用 JerryScript
 *      引擎运行脚本；
 *   4. 拆除应用的控件和引擎，把屏幕交还。
 *
 * 脚本运行时是唯一接触 LVGL 的东西（与 app/js_ui_demo.c 相同的约定），
 * 所以任何地方都不需要加锁。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0) && (CONFIG_JS > 0)

#include "sys_apps.h"

#include "sys_bindings.h"
#include "sys_fonts.h"
#include "sys_sessions.h"
#include "sys_deck.h"
#include "sys_framework.h"
#include "sys_ui_internal.h"

#include "fs.h"
#include "js_app.h"
#include "js_background_service.h"
#include "js_bindings_audio.h"
#include "js_bindings_video.h"
#include "js_bindings_lvgl.h"
#include "js_engine.h"
#include "sys_os_hal.h"

#include <stdio.h>
#include <string.h>

#define SYS_APPS_SCAN_MAX   32
#define SYS_APP_DEF_COLOR   0x3d8bfdU
#define SYS_APP_ENTRY       "main.js"
/* 为常驻应用保留的启动器元数据（服务只知道它们的路径和名字；列出它们
 * 的页面还需要图标和强调色）。 */
#define SYS_APPS_META_MAX   8

static int  g_exit_req;                  /* sys.exited() */
static int  g_bg_req;                    /* 本次运行选择了 隐藏后台 */
static int  g_running;                   /* 旧式小程序在屏幕上 */
/* 具体是哪一个：从脚本启动前一刻一直有效到它停止，供任何需要指出屏幕上
 * 应用名的地方使用（通道仲裁者的日志）。 */
static const sys_app_t *g_current;
static char g_run_state[SYS_BG_STATE_MAX];    /* sys.background() 写入 */
static char g_resume_state[SYS_BG_STATE_MAX]; /* 交给 sys.resume() */

/* 常驻应用的元数据，按入口路径索引。 */
static sys_app_t g_meta[SYS_APPS_META_MAX];
static int         g_meta_used[SYS_APPS_META_MAX];

/* 页面托管（sys_page.h）：一个在边缘页面里而不是共享应用屏幕上运行的
 * 小程序。页面没有自己的屏幕 —— 脚本绘制进的是框架的容器 —— 所以下面
 * 的服务钩子交出那个容器，并绝不让应用留下后台会话（没有记录、没有
 * 状态：关闭页面就结束它）。 */
static struct _lv_obj_t *g_page_screen;     /* 该应用的容器 */
static int               g_page_launch;     /* 下一个 screen_begin() 就是它 */
static char              g_page_app[128];   /* 它的入口路径，无则为 ""  */

/* 一级页面（sys_deck.h）里的应用：启动它的那一次要不要以"页里的那种"形态
 * 出现。g_deck_req_path 在 screen_begin() 里被消费掉。 */
static char g_deck_req_path[128];
static int  g_deck_req_as_page;

/* 这一次启动只跑界面（预加载相邻页）：顶层建完控件树就挂起。 */
static int  g_deck_req_paused;

/* 用脚本可见的名字注册生成的汉字子集字体，这样小程序除了 LVGL 的数字
 * Montserrat 字号外，还可以用 lv.set_font(h, "cjk16" / "cjk22") 选择
 * 它们。一次就够：表在 js_bindings_lvgl.c 里，字体是静态数据。 */
static void register_script_fonts(void)
{
    static int done;

    if (done)
    {
        return;
    }
    (void)js_bindings_lvgl_register_font("cjk16", &lv_font_sys_16);
    (void)js_bindings_lvgl_register_font("cjk22", &lv_font_sys_22);
    done = 1;
}

/*----------------------------------------------------------------------------
 * 清单解析
 *--------------------------------------------------------------------------*/
static int ends_with_js(const char *name)
{
    size_t len = strlen(name);

    return len > 3 && strcmp(name + len - 3, ".js") == 0;
}

static int utf8_glyph_len(const char *s, size_t room)
{
    unsigned char c;

    if (room == 0)
    {
        return 0;
    }
    c = (unsigned char)s[0];
    if (c < 0x80u)            return 1;
    if ((c & 0xE0u) == 0xC0u) return (room >= 2) ? 2 : 0;
    if ((c & 0xF0u) == 0xE0u) return (room >= 3) ? 3 : 0;
    if ((c & 0xF8u) == 0xF0u) return (room >= 4) ? 4 : 0;
    return 0;
}

static void set_icon(sys_app_t *app, const char *text, size_t len)
{
    int n = utf8_glyph_len(text, len);

    if (n <= 0 || (size_t)n >= sizeof(app->icon))
    {
        return;
    }
    memcpy(app->icon, text, (size_t)n);
    app->icon[n] = '\0';
}

static void set_name(sys_app_t *app, const char *text, size_t len)
{
    if (len >= sizeof(app->name))
    {
        len = sizeof(app->name) - 1;
    }
    memcpy(app->name, text, len);
    app->name[len] = '\0';
    set_icon(app, app->name, len);
}

static void set_color(sys_app_t *app, const char *text, size_t len)
{
    uint32_t value = 0;
    size_t   i = 0;

    if (len > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
    {
        i = 2;
    }
    else if (len > 1 && text[0] == '#')
    {
        i = 1;
    }
    for (; i < len; i++)
    {
        char c = text[i];
        uint32_t digit;

        if (c >= '0' && c <= '9')       digit = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')  digit = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')  digit = (uint32_t)(c - 'A' + 10);
        else                             break;

        value = (value << 4) | digit;
    }
    app->color = value & 0xFFFFFFu;
}

static void apply_directive(sys_app_t *app, const char *key, size_t key_len,
                            const char *val, size_t val_len)
{
    if (key_len == 4 && strncmp(key, "name", 4) == 0)
    {
        set_name(app, val, val_len);
    }
    else if (key_len == 5 && strncmp(key, "color", 5) == 0)
    {
        set_color(app, val, val_len);
    }
    else if (key_len == 4 && strncmp(key, "icon", 4) == 0)
    {
        set_icon(app, val, val_len);
    }
    else if (key_len == 8 && strncmp(key, "resident", 8) == 0)
    {
        /* "1" / "true" / "yes"：帧驱动，在后台继续运行
         * （js_background_service.h）。缺省 = 旧模型的阻塞式小程序。 */
        app->resident = (val_len > 0) &&
                        (val[0] == '1' || val[0] == 't' || val[0] == 'T' ||
                         val[0] == 'y' || val[0] == 'Y');
    }
}

/* 读取开头的注释块："// @key value" 行。 */
static void parse_manifest(sys_app_t *app, const char *src, size_t len)
{
    size_t pos = 0;

    while (pos < len)
    {
        const char *line = src + pos;
        const char *end  = memchr(line, '\n', len - pos);
        size_t      line_len = end ? (size_t)(end - line) : (len - pos);
        size_t      i = 0;

        pos += line_len + (end ? 1u : 0u);

        while (i < line_len && (line[i] == ' ' || line[i] == '\t' ||
                                line[i] == '\r'))
        {
            i++;
        }
        if (i >= line_len || line[i] == '\r')
        {
            continue;                   /* 空行 */
        }
        if (i + 2 < line_len && line[i] == '/' && line[i + 1] == '/')
        {
            size_t k = i + 2;
            size_t key_start;
            size_t key_len;
            size_t val_start;
            size_t val_len;

            while (k < line_len && (line[k] == ' ' || line[k] == '\t'))
            {
                k++;
            }
            if (k >= line_len || line[k] != '@')
            {
                continue;               /* 普通注释 */
            }
            key_start = ++k;
            while (k < line_len && line[k] != ' ' && line[k] != '\t' &&
                   line[k] != '\r')
            {
                k++;
            }
            key_len = k - key_start;
            val_start = k;
            while (val_start < line_len && (line[val_start] == ' ' ||
                                            line[val_start] == '\t'))
            {
                val_start++;
            }
            val_len = line_len - val_start;
            while (val_len > 0 && (line[val_start + val_len - 1] == '\r' ||
                                   line[val_start + val_len - 1] == ' ' ||
                                   line[val_start + val_len - 1] == '\t'))
            {
                val_len--;
            }
            apply_directive(app, line + key_start, key_len,
                            line + val_start, val_len);
            continue;
        }
        break;                          /* 第一行真正的代码 */
    }
}

/* 一个入口的默认值：@p path 是要加载的脚本，@p caption 是脚本没有
 * @name 时对它的称呼。标题由调用方传入而不是取 basename，因为文件夹
 * 应用的脚本是 "main.js" —— 用户所说的名字是文件夹的名字。 */
static void defaults_from_path(const char *path, const char *caption,
                               sys_app_t *app)
{
    size_t len = strlen(caption);

    strncpy(app->path, path, sizeof(app->path) - 1);
    app->path[sizeof(app->path) - 1] = '\0';
    app->color    = SYS_APP_DEF_COLOR;
    app->resident = 0;

    if (len >= sizeof(app->name))
    {
        len = sizeof(app->name) - 1;
    }
    memcpy(app->name, caption, len);
    app->name[len] = '\0';
    set_icon(app, app->name, len);
}

/* "<dir>/<name>" —— 两部分都不为空，且都不以 '/' 结尾。 */
static int join_path(char *out, size_t out_size, const char *dir,
                     const char *name)
{
    size_t dir_len  = strlen(dir);
    size_t name_len = strlen(name);

    if (dir_len + 1 + name_len >= out_size)
    {
        return -1;
    }
    memcpy(out, dir, dir_len);
    out[dir_len] = '/';
    memcpy(out + dir_len + 1, name, name_len + 1);
    return 0;
}

/* "<dir>/<name>/main.js" —— 文件夹应用的入口脚本。 */
static int folder_entry_path(char *out, size_t out_size, const char *dir,
                             const char *name)
{
    size_t len;

    if (join_path(out, out_size, dir, name) != 0)
    {
        return -1;
    }
    len = strlen(out);
    if (len + 1 + sizeof(SYS_APP_ENTRY) > out_size)
    {
        return -1;
    }
    out[len] = '/';
    memcpy(out + len + 1, SYS_APP_ENTRY, sizeof(SYS_APP_ENTRY));
    return 0;
}

static void load_manifest(sys_app_t *app)
{
    char  *data = NULL;
    size_t len  = 0;

    if (fs_read_file(app->path, &data, &len) == 0)
    {
        parse_manifest(app, data, len);
        fs_free(data);
    }
}

/*----------------------------------------------------------------------------
 * 公共 API
 *--------------------------------------------------------------------------*/
int sys_apps_scan_dir(const char *dir, sys_app_t *apps, int max)
{
    fs_entry_t entries[SYS_APPS_SCAN_MAX];
    int        count;
    int        i;
    int        found = 0;

    if (dir == NULL)
    {
        return 0;
    }
    if (apps == NULL)
    {
        max = SYS_APP_MAX;    /* 只计数 */
    }

    if (!fs_is_mounted())
    {
        (void)fs_mount(NULL);
    }
    if (!fs_is_mounted())
    {
        return 0;
    }

    count = fs_list(dir, entries, SYS_APPS_SCAN_MAX);
    if (count <= 0)
    {
        return 0;
    }

    for (i = 0; i < count && found < max; i++)
    {
        char        path[FS_MAX_PATH];
        char        caption[FS_MAX_NAME + 1];
        size_t      name_len = strlen(entries[i].name);

        if (entries[i].is_dir)
        {
            /* 文件夹应用："<dir>/<name>/main.js"，应用需要的一切都放在
             * 它旁边（图片在 "res/"、音频 "audio/"、视频 "clips/"……）。
             * 没有 main.js 的文件夹只是资源目录，不是应用。 */
            if (folder_entry_path(path, sizeof(path), dir,
                                  entries[i].name) != 0 ||
                !fs_exists(path))
            {
                continue;
            }
            memcpy(caption, entries[i].name, name_len);
            caption[name_len] = '\0';
        }
        else if (ends_with_js(entries[i].name))
        {
            /* 单文件应用："<dir>/<file>.js"。 */
            if (join_path(path, sizeof(path), dir, entries[i].name) != 0)
            {
                continue;
            }
            name_len -= 3;                      /* 去掉 ".js" */
            memcpy(caption, entries[i].name, name_len);
            caption[name_len] = '\0';
        }
        else
        {
            continue;
        }

        if (apps != NULL)
        {
            defaults_from_path(path, caption, &apps[found]);
            load_manifest(&apps[found]);
        }
        found++;
    }
    return found;
}

int sys_apps_scan(sys_app_t *apps, int max)
{
    return sys_apps_scan_dir(sys_apps_dir(), apps, max);
}

/* 应用入口 → 它的图标文件。目录应用是 "<dir>/main.js"，图标固定叫
 * "<dir>/res/logo.png"；扁平应用没有自己的目录，也就没有图标。 */
static const char K_MAIN[] = "main.js";
static const char K_LOGO[] = "res/logo.png";

int sys_apps_logo(const char *entry, char *buf, unsigned len)
{
    size_t   n;
    unsigned dir_len;

    if (entry == NULL || buf == NULL || len == 0)
    {
        return 0;
    }

    n = strlen(entry);
    if (n <= sizeof(K_MAIN) - 1 ||
        strcmp(entry + n - (sizeof(K_MAIN) - 1), K_MAIN) != 0)
    {
        return 0;                   /* 扁平 "<name>.js"：没有图标 */
    }

    dir_len = (unsigned)(n - (sizeof(K_MAIN) - 1));   /* "…/" 的长度 */
    if (dir_len < 1 || entry[dir_len - 1] != '/' ||
        (size_t)dir_len + sizeof(K_LOGO) > len)
    {
        return 0;
    }

    memcpy(buf, entry, dir_len);
    memcpy(buf + dir_len, K_LOGO, sizeof(K_LOGO));
    return fs_exists(buf) ? 1 : 0;
}

/*----------------------------------------------------------------------------
 * 常驻应用的启动器元数据
 *--------------------------------------------------------------------------*/
static sys_app_t *meta_find(const char *path)
{
    int i;

    if (path == NULL)
    {
        return NULL;
    }
    for (i = 0; i < SYS_APPS_META_MAX; i++)
    {
        if (g_meta_used[i] && strcmp(g_meta[i].path, path) == 0)
        {
            return &g_meta[i];
        }
    }
    return NULL;
}

static void meta_put(const sys_app_t *app)
{
    int free_i = -1;
    int i;

    for (i = 0; i < SYS_APPS_META_MAX; i++)
    {
        if (g_meta_used[i] && strcmp(g_meta[i].path, app->path) == 0)
        {
            g_meta[i] = *app;
            return;
        }
        if (!g_meta_used[i] && free_i < 0)
        {
            free_i = i;
        }
    }
    if (free_i >= 0)
    {
        g_meta[free_i] = *app;
        g_meta_used[free_i] = 1;
    }
}

static void meta_remove(const char *path)
{
    sys_app_t *m = meta_find(path);

    if (m != NULL)
    {
        g_meta_used[m - g_meta] = 0;
    }
}

/* @p path 的元数据，或由 @p name 构建的最小记录：列出后台应用的页面
 * 对于已经不在启动器列表里的应用（运行时被卸载了）仍然有东西可显示。 */
static const sys_app_t *meta_for(const char *path, const char *name)
{
    static sys_app_t fallback;
    const sys_app_t *m = meta_find(path);

    if (m != NULL)
    {
        return m;
    }
    memset(&fallback, 0, sizeof(fallback));
    if (path != NULL)
    {
        strncpy(fallback.path, path, sizeof(fallback.path) - 1);
    }
    if (name != NULL)
    {
        strncpy(fallback.name, name, sizeof(fallback.name) - 1);
    }
    set_icon(&fallback, fallback.name, strlen(fallback.name));
    fallback.color = SYS_APP_DEF_COLOR;
    return &fallback;
}

/*----------------------------------------------------------------------------
 * 后台服务的宿主接口
 *
 * 服务驱动脚本、屏幕和音频/视频设备；一切框架特有的东西 —— 外框、
 * 应用周围绘制的控件、`sys` 对象 —— 都经由这里访问，因此
 * third_party/os_port/js 保持不依赖 sys_framework。
 *--------------------------------------------------------------------------*/
static void *bg_screen_begin(const char *name)
{
    /* 页面托管的应用绘制进框架为该页面创建的容器 —— 没有外框，
     * 也没有自己的屏幕。 */
    if (g_page_launch && g_page_screen != NULL)
    {
        return g_page_screen;
    }

    /* 一级页面里的应用：控件树长在框架给这一页造的 body 里，按启动它的
     * 意图决定先出现成"页里的那种"还是整屏。 */
    if (g_deck_req_path[0] != '\0')
    {
        struct _lv_obj_t *body =
            sys_ui_deck_js_begin(g_deck_req_path, name, g_deck_req_as_page);

        g_deck_req_path[0] = '\0';
        g_deck_req_as_page = 0;
        if (body != NULL)
        {
            return body;
        }
        /* 不是一级页面（或页面还没建好）：退回普通应用屏幕。 */
    }
    return sys_ui_app_screen_begin(name);
}

static void bg_screen_show(void *screen, const char *name)
{
    struct _lv_obj_t *obj = (struct _lv_obj_t *)screen;

    if (screen != NULL && obj == g_page_screen)
    {
        return;     /* 页面从未离开屏幕 */
    }
    {
        const char *path = sys_ui_deck_body_path(obj);

        if (path != NULL)
        {
            /* 已经活着的一级页面：按它此刻的视图显示（全屏就加载它的
             * 屏幕，页里就滑到那一页）。 */
            sys_ui_deck_js_show(path, name);
            return;
        }
    }
    sys_ui_app_screen_show(obj, name);
}

static void bg_screen_hide(void *screen)
{
    const char *path;

    if (screen != NULL && (struct _lv_obj_t *)screen == g_page_screen)
    {
        return;     /* 被收回的是页面，不是应用：关闭它才是
                     * 结束它（sys_apps_page_end()） */
    }
    path = sys_ui_deck_body_path((struct _lv_obj_t *)screen);
    if (path != NULL)
    {
        sys_ui_deck_js_hidden(path);
        return;
    }
    sys_ui_app_screen_hide((struct _lv_obj_t *)screen);
}

static void bg_screen_delete(void *screen)
{
    const char *path;

    if (screen != NULL && (struct _lv_obj_t *)screen == g_page_screen)
    {
        /* 应用结束了：清掉它绘制的内容，页面本身保留。 */
        sys_ui_container_clear((struct _lv_obj_t *)screen);
        g_page_screen = NULL;
        return;
    }
    path = sys_ui_deck_body_path((struct _lv_obj_t *)screen);
    if (path != NULL)
    {
        sys_ui_deck_js_delete(path);
        return;
    }
    sys_ui_app_screen_delete((struct _lv_obj_t *)screen);
}

static void bg_resident_hidden(const char *path)
{
    if (g_page_screen != NULL)
    {
        return;     /* 页面内容永远不是后台会话 */
    }
    /* 常驻应用离开了屏幕但仍在运行：它像被隐藏的旧式应用一样得到一条
     * 会话记录，而它自己的帧维持着它播放的任何东西。 */
    sys_sessions_put_resident(meta_for(path, NULL));
    sys_ui_bg_refresh();
}

static void bg_resident_sound(const char *path, int sounding)
{
    sys_sessions_playing_set(path, sounding != 0);
}

static void bg_app_gone(const char *path)
{
    if (path != NULL && strcmp(path, g_page_app) == 0)
    {
        g_page_app[0] = '\0';       /* 页面不再托管任何应用 */
    }
    sys_sessions_remove(path);
    meta_remove(path);
    sys_ui_bg_refresh();
}

static void bg_script_begin(int owner, int fresh)
{
    if (fresh)
    {
        /* 新 realm：注册宿主的 `sys` 对象。 */
        (void)sys_bindings_init();
    }
    else
    {
        /* 该槽位原来放着另一个脚本：忘掉它拥有的值。 */
        sys_bindings_ctx_reset(owner);
    }
}

static void bg_script_end(int owner)
{
    sys_bindings_deinit_app(owner);
}

static int bg_may_sound(int slot)
{
    /* 只有一个扬声器。屏幕上的应用从它第一次发声起拥有它；后台应用只在
     * 屏幕上没有东西在播放时拥有它。屏幕上什么都没有时，常驻应用按实际
     * 是否发声彼此仲裁：正在播放的那个保留通道，安静的那个（地图、响铃
     * 前的计时器）不能抢走 —— 否则每个后台应用都会乐于在音乐底下随意
     * 重调混音器。 */
    if (js_bg_foreground() == JS_BG_SLOT_NONE && slot >= 0)
    {
        if (js_bg_slot_sounding(slot))
        {
            return 1;
        }
        if (js_bg_other_sounding(slot))
        {
            return 0;
        }
    }
    return sys_sessions_may_sound((slot >= 0) ? JS_BG_OWNER_OF(slot)
                                                : JS_ENGINE_OWNER_SYSTEM);
}

static const js_bg_host_t g_bg_host =
{
    bg_screen_begin,
    bg_screen_show,
    bg_screen_hide,
    bg_screen_delete,
    bg_resident_hidden,
    bg_app_gone,
    bg_resident_sound,
    bg_script_begin,
    bg_script_end,
    bg_may_sound
};

static void ensure_host(void)
{
    static int done;

    if (!done)
    {
        done = 1;
        js_bg_set_host(&g_bg_host);
    }
}

/*----------------------------------------------------------------------------
 * 常驻路径
 *--------------------------------------------------------------------------*/
static int run_resident(const sys_app_t *app, const char *resume, int paused)
{
    if (app == NULL)
    {
        return -1;
    }
    ensure_host();

    if (js_bindings_lvgl_setup() != 0)
    {
        SYS_HAL->log("[sys] display not available\r\n");
        return -1;
    }
    register_script_fonts();

    /* 新应用接管面板之前，屏幕上的东西先退下。这在主循环里运行
     * （绝不在 LVGL 回调内），所以 pump 可以立刻执行该请求，而不是把
     * 旧屏幕留在新屏幕下面继续加载。
     *
     * 预加载起来的页面应用不算"接管面板"：它只是把界面先画在屏幕外面
     * 的那一页里，屏幕上正在跑的应用必须照常跑下去。 */
    if (!paused && js_bg_foreground() >= 0)
    {
        js_bg_hide();
        js_bg_pump((uint32_t)SYS_HAL->now_ms());
    }

    meta_put(app);
    if (paused)
    {
        js_bg_launch_paused();
    }
    if (js_bg_launch(app->path, app->name, resume) != 0)
    {
        meta_remove(app->path);
        sys_ui_toast("小程序启动失败");
        return -1;
    }
    return 0;
}

/*----------------------------------------------------------------------------
 * 公共 API
 *--------------------------------------------------------------------------*/
void sys_apps_request_exit(void)
{
    int slot = js_bg_current();
    int owner;

    if (slot < 0)
    {
        slot = js_bg_foreground();
    }
    /* 每个应用都在自己的上下文里响应返回键：常驻应用是槽位 n
     * （owner n + 1），旧式应用是系统上下文。 */
    owner = (slot >= 0) ? JS_BG_OWNER_OF(slot) : JS_ENGINE_OWNER_SYSTEM;

    /* 脚本可能想自己消费这次按下（例如微信：聊天 -> 列表）。
     * 它通过从 sys.onBack() 返回 true 来报告"已消费"。 */
    if (sys_bindings_handle_back(owner))
    {
        return;
    }
    /* 脚本没有接管，但请了框架弹框（sys.askBack()）：等用户选。 */
    if (sys_bindings_back_asked(owner))
    {
        return;
    }
    /* 标准：返回键归应用决定。应用既没接管、也没请框架询问 —— 默认结束。 */
    sys_apps_force_exit();
}

/* 标准的返回询问框：「结束应用 / 隐藏后台」。JS 用 sys.askBack() 调到这里；
 * C 应用要自定义动作时用 sys_ui_app_ask_background()。两个答案都是请求，
 * 服务在它的下一次 pump 里执行（隐藏应用从不销毁它）。 */
void sys_apps_ask_exit(void)
{
    sys_ui_app_ask_background(sys_apps_force_exit,
                              sys_apps_request_background);
}

void sys_apps_force_exit(void)
{
    int slot = js_bg_current();

    if (slot < 0)
    {
        slot = js_bg_foreground();
    }
    if (slot >= 0)
    {
        /* 常驻应用：置一个标志，而不是中止 —— 脚本由 pump 拆除，
         * 那时 LVGL 空闲、没有任何东西在执行。 */
        js_bg_request_exit();
        return;
    }
    g_exit_req = 1;
    js_engine_request_stop();
}

void sys_apps_request_background(void)
{
    if (js_bg_foreground() >= 0)
    {
        /* 常驻应用：由 pump 移出屏幕。它的脚本、状态和帧都保留。 */
        js_bg_hide();
        return;
    }

    /* 刻意不设 g_exit_req：脚本会在下一次让出时被中止，所以它主循环
     * 之后的清理（"audioStop()"）永远不会运行，扬声器继续播放 ——
     * 这正是 隐藏后台 的意义。 */
    g_bg_req = 1;
    js_engine_request_stop();
}

int sys_apps_exit_requested(void)
{
    int slot = js_bg_current();

    if (slot < 0 && js_engine_owner() > 0)
    {
        slot = js_engine_owner() - 1;
    }
    if (slot >= 0)
    {
        return js_bg_exit_requested();
    }
    return g_exit_req;
}

int sys_apps_active(void)
{
    if (js_bg_foreground() >= 0)
    {
        return 1;
    }
    return g_running;
}

const sys_app_t *sys_apps_current(void)
{
    int slot = js_bg_foreground();

    if (slot >= 0)
    {
        return meta_for(js_bg_foreground_path(), js_bg_foreground_name());
    }
    return g_current;
}

void sys_apps_reset_exit(void)
{
    g_exit_req = 0;
}

void sys_apps_set_state(const char *state)
{
    if (js_bg_current() >= 0 || js_engine_owner() > 0)
    {
        (void)js_bg_set_state(state);
        return;
    }
    if (state == NULL)
    {
        g_run_state[0] = '\0';
        return;
    }
    strncpy(g_run_state, state, sizeof(g_run_state) - 1);
    g_run_state[sizeof(g_run_state) - 1] = '\0';
}

const char *sys_apps_resume_state(void)
{
    if (js_bg_current() >= 0 || js_engine_owner() > 0)
    {
        return js_bg_resume();
    }
    return g_resume_state;
}

static void set_resume(const char *state)
{
    if (state == NULL)
    {
        g_resume_state[0] = '\0';
        return;
    }
    strncpy(g_resume_state, state, sizeof(g_resume_state) - 1);
    g_resume_state[sizeof(g_resume_state) - 1] = '\0';
}

/* 两个入口共享的主体。@p resume 是脚本从 sys.resume() 得到的负载：
 * 显式给出的那个，或应用被隐藏前发布的状态（NULL = 没有会话，
 * 全新启动）。 */
static int run_internal(const sys_app_t *app, const char *resume)
{
    js_app_t js;
    int      rc;
    int      media;
    int      video_bg;
    int      adopts_audio;
    int      fresh;
    const char *track = NULL;
    int      track_loop = 0;

    if (app == NULL)
    {
        return -1;
    }

    sys_apps_reset_exit();
    g_bg_req      = 0;
    g_run_state[0] = '\0';

    if (resume != NULL)
    {
        set_resume(resume);
    }
    else
    {
        /* 现在就复制：下面会编辑列表，使 sys_sessions_state() 交出的
         * 指针失效。 */
        set_resume(sys_sessions_state(app->path));
    }

    if (js_bindings_lvgl_setup() != 0)
    {
        SYS_HAL->log("[sys] display not available\r\n");
        return -1;
    }
    register_script_fonts();

    if (js_app_load(&js, app->path, app->path, NULL) != 0)
    {
        SYS_HAL->log("[sys] cannot read %s\r\n", app->path);
        sys_ui_toast("小程序文件读取失败");
        return -1;
    }

    /* 应用已经起来，而且既然它已在屏幕上，它就不再是后台会话。如果它
     * 正是拥有后台曲目的那个，脚本继承扬声器：它在自己的循环里轮询
     * busy()，再次隐藏它时音频得以保留（因为没有任何东西被停止，它的
     * 脚本跳过了"启动曲目"的调用）。 */
    adopts_audio = sys_sessions_prepare_open(app->path);
    sys_sessions_remove(app->path);

    SYS_HAL->log("[sys] launching %s (%u bytes)\r\n",
                 js.path, (unsigned)js.length);

    sys_ui_app_begin(app->name, sys_apps_request_exit);

    /* 引擎是引用计数的：后面的常驻应用运行时它已经启动，此时只需清掉
     * 本脚本的残留 —— 再次注册 `sys` 会把它们的值忘掉。 */
    fresh = !js_engine_up();
    if (js_engine_init() != 0)
    {
        SYS_HAL->log("[sys] engine init failed\r\n");
        js_app_free(&js);
        sys_ui_app_end();
        return -1;
    }

    if (fresh)
    {
        (void)sys_bindings_init();
    }
    else
    {
        sys_bindings_ctx_reset(JS_ENGINE_OWNER_SYSTEM);
    }

    /* 在绑定之后，而不是之前：引擎起来时
     * js_bindings_audio_init() 会重置每脚本的所有权标志。 */
    if (adopts_audio)
    {
        js_bindings_audio_adopt();
    }

    /* 从这里到脚本停止，这个应用就是前台：它一发声就占据音频通道
     * （sys_sessions_tick()）。从不发声的应用会让后台继续播放。 */
    g_running = 1;
    g_current = app;
    rc = js_engine_run(js.data, js.length, SYS_APP_TIMEOUT);
    g_current = NULL;
    g_running = 0;
    if (rc == 0)
    {
        SYS_HAL->log("[sys] %s exited normally\r\n", app->name);
    }
    else if (rc == 1)
    {
        SYS_HAL->log("[sys] %s stopped\r\n", app->name);
    }

    /* 趁引擎还活着释放 sys 绑定拥有的 JS 值，然后拆除引擎。 */
    sys_bindings_deinit_app(JS_ENGINE_OWNER_SYSTEM);

    /* 隐藏后台：脚本是被中止而不是被请求离开，所以它自己的清理
     * （"audioStop()"）没有运行，曲目仍在排队。在引擎消失前询问
     * 扬声器：如果它忙碌*并且*声音属于这个应用自己，设备会活过引擎，
     * 由会话层持续供料。
     *
     * 仅仅"忙碌"不等于所有权：一个隐藏的音乐应用在用户运行别的东西时
     * 让设备继续工作，而那个别的东西既不能被记录为拥有者，也不能把
     * 曲目一起带走。 */
    media    = 0;
    video_bg = 0;
    if (g_bg_req && js_bindings_video_used())
    {
        /* 播放片段时选择 隐藏后台：画面无处可去，但解码器仍被供料，
         * 它的 PCM 让扬声器保持忙碌。视频设备也被移交（在下面，
         * js_engine_deinit() 之前）。 */
        video_bg = 1;
        media    = 1;
    }
    else if (g_bg_req && js_bindings_audio_used())
    {
        media = js_bindings_audio_tick();
        if (media)
        {
            /* 会话在重新拿回通道时必须放回去的曲目（另一个应用 ——
             * 或者此刻在用户面前的那个 —— 从后台应用手里拿走了
             * 扬声器）。 */
            track = js_bindings_audio_track(&track_loop);
        }
    }
    else if (js_bindings_audio_used())
    {
        /* 自己的声音还在播放时就结束了：声音随应用一起消失，后台曲目
         * （如果有）已经从设备上移走。 */
        js_bindings_audio_halt();
    }
    /* 否则：应用从未发出声音。后台正在播放的东西在本应用取得前台时
     * 就被停止了；这个应用一消失，主循环就会开始队列中的下一个。 */
    /* 如果这个应用此刻拥有设备，或仍有隐藏应用拥有它，就让设备保持
     * 打开 —— 拆除一个无关的应用不能把后台音乐静音。 */
    js_bindings_audio_keep_alive(media || sys_sessions_media_active());
    /* 视频设备同理：隐藏的片段活过引擎，会话层从主循环拉取它的 PCM
     * —— 包括跨过这个应用，而这个应用可能在它运行的整个期间冻住该
     * 片段。加载了自己片段的脚本替换了隐藏的那个（LOAD 会卸载它），
     * 所以旧会话的占用不再描述该设备，片段随应用一起消失。 */
    js_bindings_video_keep_alive(video_bg ||
                                 (!js_bindings_video_used() &&
                                  sys_sessions_video_active()));

    js_engine_deinit();
    js_app_free(&js);

    /* 在下面删除控件本身之前，先忘掉这个脚本拥有的控件句柄。只忘它
     * 自己的：它后面的常驻应用保留它们的句柄（以及它们的引擎引用）。 */
    js_bindings_lvgl_forget_app(JS_ENGINE_OWNER_SYSTEM);

    if (g_bg_req)
    {
        /* 让应用在原生一侧继续存活，并把屏幕交还主界面；页面可以显示
         * 它仍在运行。 */
        SYS_HAL->log("[sys] %s -> background (media %d, video %d)\r\n",
                     app->name, media, video_bg);
        sys_sessions_put(app, g_run_state, media, video_bg, track,
                           track_loop);
        sys_ui_app_hidden();
    }
    else
    {
        sys_sessions_remove(app->path);
        sys_ui_app_end();
    }

    return rc;
}

/* 下一次 screen_begin() 以一级页面的形态出现（页里的那种）。 */
static int g_deck_as_page_req;

static void deck_req(const char *path, int as_page)
{
    strncpy(g_deck_req_path, path, sizeof(g_deck_req_path) - 1);
    g_deck_req_path[sizeof(g_deck_req_path) - 1] = '\0';
    g_deck_req_as_page = as_page ? 1 : 0;
}

int sys_apps_run(const sys_app_t *app)
{
    int as_page = g_deck_as_page_req;
    int paused  = g_deck_req_paused;
    int rc;

    if (app == NULL)
    {
        return -1;
    }
    g_deck_as_page_req = 0;
    g_deck_req_paused  = 0;

    /* 预加载只对还没驻留的应用有意义：已经在跑的就是在跑，不重新启动，
     * 也不把它从后台拽到前台。 */
    if (paused && js_bg_find(app->path) >= 0)
    {
        return -1;
    }

    if (app->resident)
    {
        /* 一级页面里的应用：控件树长在框架给那一页造的 body 里。启动意图
         * 决定它先出现成页里的那种还是整屏 —— 从应用网格打开永远是整屏。 */
        if (sys_deck_index_of_path(app->path) > 0)
        {
            /* 还活着的一级页面应用（多半正挂在某一页里）：从应用网格打开
             * 要整屏出现，所以先把它切到全屏视图 —— 之后 js_bg_show 的
             * 宿主回调会按视图显示它，同一个实例，不重启。 */
            if (!as_page && !paused && js_bg_find(app->path) >= 0)
            {
                sys_ui_deck_js_view_app(app->path, app->name);
            }
            deck_req(app->path, as_page);
            rc = run_resident(app, NULL, paused);
            g_deck_req_path[0] = '\0';      /* 没走到 screen_begin 时兜底 */
            g_deck_req_as_page = 0;
            return rc;
        }
        return run_resident(app, NULL, paused);
    }
    return run_internal(app, NULL);
}

static int run_path_with_intent(const char *path, int paused)
{
    sys_app_t apps[SYS_APP_MAX];
    int       count;
    int       i;

    if (path == NULL || path[0] == '\0')
    {
        return -1;
    }
    /* 只认已安装的应用：一级页面随时可能被用户删掉，那时启动就什么也不
     * 做，而不是留下一个没有名字的宿主。 */
    count = sys_apps_scan_dir(sys_apps_dir(), apps, SYS_APP_MAX);
    for (i = 0; i < count; i++)
    {
        if (strcmp(apps[i].path, path) == 0)
        {
            g_deck_as_page_req = 1;
            g_deck_req_paused  = paused ? 1 : 0;
            return sys_apps_run(&apps[i]);
        }
    }
    SYS_HAL->log("[deck] %s is not installed\r\n", path);
    return -1;
}

int sys_apps_run_path_as_page(const char *path)
{
    return run_path_with_intent(path, 0);
}

int sys_apps_run_path_as_page_paused(const char *path)
{
    return run_path_with_intent(path, 1);
}

void sys_apps_deck_stop_all(void)
{
    int i;

    for (i = 1; i < sys_deck_count(); i++)
    {
        const char *path = sys_deck_path_at(i);

        if (path != NULL && js_bg_find(path) >= 0)
        {
            /* 只是一次请求：调用方（重建分页器）随后 pump。 */
            js_bg_exit_path(path);
        }
    }
}

int sys_apps_run_resumed(const sys_app_t *app, const char *state)
{
    if (app == NULL)
    {
        return -1;
    }
    if (state != NULL && state[0] == '\0')
    {
        state = NULL;
    }
    if (app->resident)
    {
        ensure_host();
        if (js_bg_find(app->path) >= 0)
        {
            /* 仍是常驻：无需重启，它只是失去了屏幕。回来路上的第一帧
             * 会重绘后台帧不被允许绘制的部分。 */
            if (sys_deck_index_of_path(app->path) > 0)
            {
                /* 一级页面里的应用还活着（比如正在某一页里跑）：从应用
                 * 网格打开仍然是整屏打开，底层还是同一个应用。 */
                sys_ui_deck_js_view_app(app->path, app->name);
            }
            return (js_bg_show(app->path) == 0) ? 0 : -1;
        }
        return run_resident(app, state, 0);
    }
    return run_internal(app, state);
}

/*----------------------------------------------------------------------------
 * 页面托管（sys_page.h）
 *--------------------------------------------------------------------------*/
int sys_apps_run_page(struct _lv_obj_t *root, const char *entry)
{
    sys_app_t        apps[SYS_APP_MAX];
    sys_app_t        fallback;
    const sys_app_t *app = NULL;
    int              count;
    int              i;
    int              rc;

    if (root == NULL || entry == NULL || entry[0] == '\0')
    {
        return -1;
    }
    if (g_page_screen != NULL)
    {
        SYS_HAL->log("[page] %s is still hosting an application\r\n", entry);
        return -1;
    }

    /* 入口指定一个启动器应用（标题或脚本路径）…… */
    count = sys_apps_scan(apps, SYS_APP_MAX);
    for (i = 0; i < count; i++)
    {
        if (strcmp(apps[i].name, entry) == 0 || strcmp(apps[i].path, entry) == 0)
        {
            app = &apps[i];
            break;
        }
    }

    if (app == NULL)
    {
        /* ……或启动器没有列出的脚本路径（固定绑定到某个程序的页面
         * 不需要它可被启动）。 */
        memset(&fallback, 0, sizeof(fallback));
        strncpy(fallback.path, entry, sizeof(fallback.path) - 1);
        if (!fs_exists(fallback.path))
        {
            SYS_HAL->log("[page] no such application: %s\r\n", entry);
            return -1;
        }
        strncpy(fallback.name, entry, sizeof(fallback.name) - 1);
        fallback.icon[0] = '?';
        fallback.color   = SYS_APP_DEF_COLOR;
        fallback.resident = 1;
        app = &fallback;
    }

    if (!app->resident)
    {
        /* 阻塞式脚本会独占 UI 任务，冻住页面后面的框架。 */
        SYS_HAL->log("[page] %s is not frame driven (@resident 1)\r\n", entry);
        return -1;
    }

    strncpy(g_page_app, app->path, sizeof(g_page_app) - 1);
    g_page_screen = root;
    g_page_launch = 1;
    rc = run_resident(app, NULL, 0);
    g_page_launch = 0;
    if (rc != 0)
    {
        g_page_app[0] = '\0';
        g_page_screen  = NULL;
    }
    return rc;
}

void sys_apps_page_end(void)
{
    int slot;

    if (g_page_app[0] != '\0')
    {
        ensure_host();
        slot = js_bg_find(g_page_app);
        if (slot >= 0)
        {
            /* 必须让它在屏幕上，服务才能拆除它；如果这期间别的东西
             * 占了前台，先把它交回去 —— 关闭页面会结束其中的应用。 */
            if (js_bg_foreground() != slot)
            {
                (void)js_bg_show(g_page_app);
            }
            js_bg_request_exit();
            js_bg_pump((uint32_t)SYS_HAL->now_ms());
        }
        g_page_app[0] = '\0';
    }
    g_page_screen = NULL;
}

#else /* !(CONFIG_LVGL && CONFIG_JS) */

#include "sys_apps.h"

int  sys_apps_scan(sys_app_t *apps, int max) { (void)apps; (void)max; return 0; }
int  sys_apps_scan_dir(const char *dir, sys_app_t *apps, int max)
{
    (void)dir; (void)apps; (void)max;
    return 0;               /* 没有 JS：目录里的小程序一个也认不出来 */
}
int  sys_apps_logo(const char *entry, char *buf, unsigned len)
{
    (void)entry; (void)buf; (void)len;
    return 0;
}
int  sys_apps_run(const sys_app_t *app) { (void)app; return -1; }
int  sys_apps_run_resumed(const sys_app_t *app, const char *state)
{
    (void)app; (void)state;
    return -1;
}
int  sys_apps_run_page(struct _lv_obj_t *root, const char *entry)
{
    (void)root; (void)entry;
    return -1;
}
int  sys_apps_run_path_as_page(const char *path) { (void)path; return -1; }
int  sys_apps_run_path_as_page_paused(const char *path) { (void)path; return -1; }
void sys_apps_deck_stop_all(void) { }
void sys_apps_page_end(void) { }
void sys_apps_request_exit(void) { }
void sys_apps_ask_exit(void) { }
void sys_apps_force_exit(void) { }
void sys_apps_request_background(void) { }
int  sys_apps_exit_requested(void) { return 1; }
int  sys_apps_active(void) { return 0; }
const sys_app_t *sys_apps_current(void) { return NULL; }
void sys_apps_reset_exit(void) { }
void sys_apps_set_state(const char *state) { (void)state; }
const char *sys_apps_resume_state(void) { return ""; }

#endif /* CONFIG_LVGL && CONFIG_JS */
