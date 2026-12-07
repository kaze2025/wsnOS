/**
 * @file js_app.c
 * Application loader for the JavaScript demos.
 *
 * Keeps the "where does the script come from" policy in one place: every
 * .js file is read through the wsnOS filesystem API (port/fs), i.e. from
 * fs_win32/ on the PC simulator and from flash/SD on a board.  The loader
 * never opens host files itself.  See js_app.h.
 */

#include "js_app.h"
#include "wsn_config.h"

#if (CONFIG_FS > 0)
#  include "fs.h"
#endif

#include <stdio.h>
#include <string.h>

#define JS_APP_MAX_SCAN   32

static void set_path(js_app_t *app, const char *path)
{
    size_t n = strlen(path);

    if (n >= sizeof(app->path))
    {
        n = sizeof(app->path) - 1;
    }
    memcpy(app->path, path, n);
    app->path[n] = '\0';
}

#if (CONFIG_FS > 0)
static int load_from_fs(js_app_t *app, const char *path)
{
    char  *data = NULL;
    size_t length = 0;

    if (fs_read_file(path, &data, &length) != 0)
    {
        return -1;
    }
    app->data    = data;
    app->length  = length;
    app->from_fs = 1;
    set_path(app, path);
    return 0;
}

static int ends_with_js(const char *name)
{
    size_t len = strlen(name);

    return len > 3 && strcmp(name + len - 3, ".js") == 0;
}
#endif /* CONFIG_FS */

int js_app_load(js_app_t *app, const char *arg,
                const char *fs_default, const char *flat_fallback)
{
#if (CONFIG_FS > 0)
    fs_entry_t entries[JS_APP_MAX_SCAN];
    char       candidate[FS_MAX_PATH];
    int        i;
    int        count;
#else
    (void)fs_default;
#endif

    if (app == NULL)
    {
        return -1;
    }
    app->data    = NULL;
    app->length  = 0;
    app->path[0] = '\0';
    app->from_fs = 0;

#if (CONFIG_FS > 0)
    if (!fs_is_mounted())
    {
        (void)fs_mount(NULL);   /* failure just disables the FS candidates */
    }

    if (fs_is_mounted())
    {
        /* 1. explicit path from the command line */
        if (arg != NULL && arg[0] != '\0')
        {
            if (load_from_fs(app, arg) == 0)
            {
                return 0;
            }
            if (strchr(arg, '/') == NULL && strchr(arg, '\\') == NULL)
            {
                snprintf(candidate, sizeof(candidate), "apps/%s", arg);
                if (load_from_fs(app, candidate) == 0)
                {
                    return 0;
                }
            }
        }

        /* 2. default application path */
        if (fs_default != NULL && load_from_fs(app, fs_default) == 0)
        {
            return 0;
        }

        /* 3. first *.js shipped in apps/ (sorted by the backend) */
        count = fs_list("/apps", entries, JS_APP_MAX_SCAN);
        for (i = 0; i < count; i++)
        {
            size_t name_len;

            if (entries[i].is_dir || !ends_with_js(entries[i].name))
            {
                continue;
            }
            name_len = strlen(entries[i].name);
            if (name_len > FS_MAX_NAME - 1 ||
                name_len + 5 >= sizeof(candidate))
            {
                continue;
            }
            memcpy(candidate, "apps/", 5);
            memcpy(candidate + 5, entries[i].name, name_len + 1);
            if (load_from_fs(app, candidate) == 0)
            {
                return 0;
            }
        }
    }
#else
    (void)arg;
#endif

    /* 4. fallback name through the same filesystem (standalone builds put
     *    the script in the mounted volume, e.g. fs_win32/demo.js) */
    if (flat_fallback != NULL)
    {
#if (CONFIG_FS > 0)
        if (!fs_is_mounted())
        {
            (void)fs_mount(NULL);
        }
        if (fs_is_mounted() && load_from_fs(app, flat_fallback) == 0)
        {
            return 0;
        }
#else
        (void)flat_fallback;   /* no filesystem: only embedded scripts run */
#endif
    }

    return -1;
}

void js_app_free(js_app_t *app)
{
    if (app == NULL || app->data == NULL)
    {
        return;
    }
#if (CONFIG_FS > 0)
    fs_free(app->data);     /* buffers owned by the wsnOS FS backend */
#endif
    app->data = NULL;
    app->length = 0;
}
