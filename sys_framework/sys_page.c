/**
 * @file sys_page.c
 * 三个边缘页面的注册表（见 sys_page.h）。
 *
 * 刻意保持简单：它保存产品注册的东西，记住框架为每个槽位创建的容器，
 * 并把框架的事件转发给页面。C 页面把自己绘制进容器；小程序页面在
 * show 时被启动进去、在 hide 时结束 —— 两次拉出之间它什么都不保留。
 *
 * 槽位没有注册页面就得到一个空的黑色容器：框架仍会把它滑进来，只是
 * 产品在那里没有任何内容。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_os_hal.h"

#include "sys_apps.h"
#include "sys_page.h"

static const sys_page_t  *g_page[SYS_PAGE_COUNT];
static struct _lv_obj_t  *g_root[SYS_PAGE_COUNT];
static int                g_sealed;
static int                g_return = SYS_PAGE_NONE;

static int valid(sys_page_id_t id)
{
    return (id >= 0 && id < SYS_PAGE_COUNT);
}

int sys_page_register(sys_page_id_t id, const sys_page_t *page)
{
    if (!valid(id) || page == NULL || g_sealed)
    {
        SYS_HAL->log("[page] registration refused (id %d, %s)\r\n", (int)id,
                     g_sealed ? "the framework already built its screens" : "bad page");
        return -1;
    }

    g_page[id] = page;
    SYS_HAL->log("[page] %s registered on the %s edge\r\n",
                 (page->name != NULL) ? page->name : "?",
                 (id == SYS_PAGE_EDGE_LEFT)   ? "left"
                 : (id == SYS_PAGE_EDGE_BOTTOM) ? "bottom" : "top");
    return 0;
}

void sys_page_set_return(sys_page_id_t id)
{
    g_return = valid(id) ? (int)id : (int)SYS_PAGE_NONE;
}

const sys_page_t *sys_page_get(sys_page_id_t id)
{
    return valid(id) ? g_page[id] : NULL;
}

int sys_page_return(void)
{
    return g_return;
}

void sys_page_seal(void)
{
    g_sealed = 1;
}

void sys_page_bind_root(sys_page_id_t id, struct _lv_obj_t *root)
{
    if (valid(id))
    {
        g_root[id] = root;
    }
}

void sys_page_build_all(void)
{
    int i;

    for (i = 0; i < SYS_PAGE_COUNT; i++)
    {
        const sys_page_t *page = g_page[i];

        if (page == NULL || page->kind != SYS_PAGE_C || page->build == NULL ||
            g_root[i] == NULL)
        {
            /* 空槽位：容器创建时是黑的，并保持黑色。
             * APP 页面在用户拉出它时才启动，不在这里。 */
            continue;
        }
        page->build(g_root[i]);
    }
}

void sys_page_show(sys_page_id_t id)
{
    const sys_page_t *page;

    if (!valid(id) || (page = g_page[id]) == NULL)
    {
        return;
    }

    if (page->kind == SYS_PAGE_APP)
    {
        if (page->app == NULL || g_root[id] == NULL)
        {
            return;
        }
        if (sys_apps_run_page(g_root[id], page->app) != 0)
        {
            SYS_HAL->log("[page] %s could not start %s\r\n",
                         (page->name != NULL) ? page->name : "?", page->app);
        }
        return;
    }

    if (page->on_show != NULL)
    {
        page->on_show();
    }
}

void sys_page_hide(sys_page_id_t id)
{
    const sys_page_t *page;

    if (!valid(id) || (page = g_page[id]) == NULL)
    {
        return;
    }

    if (page->kind == SYS_PAGE_APP)
    {
        /* 页面消失，它的应用也随之结束：后台不会留下任何运行的东西，
         * 也没有会话记录。 */
        sys_apps_page_end();
        return;
    }

    if (page->on_hide != NULL)
    {
        page->on_hide();
    }
}

void sys_page_tick(sys_page_id_t id)
{
    const sys_page_t *page = sys_page_get(id);

    if (page != NULL && page->tick != NULL)
    {
        page->tick();
    }
}

void sys_page_refresh(sys_page_id_t id)
{
    const sys_page_t *page = sys_page_get(id);

    if (page != NULL && page->refresh != NULL)
    {
        page->refresh();
    }
}

#else /* !(CONFIG_LVGL && CONFIG_JS) */

#include "sys_page.h"

int sys_page_register(sys_page_id_t id, const sys_page_t *page)
{
    (void)id; (void)page; return -1;
}
void sys_page_set_return(sys_page_id_t id) { (void)id; }
const sys_page_t *sys_page_get(sys_page_id_t id) { (void)id; return NULL; }
int  sys_page_return(void) { return SYS_PAGE_NONE; }
void sys_page_seal(void) { }
void sys_page_bind_root(sys_page_id_t id, struct _lv_obj_t *root)
{
    (void)id; (void)root;
}
void sys_page_build_all(void) { }
void sys_page_show(sys_page_id_t id) { (void)id; }
void sys_page_hide(sys_page_id_t id) { (void)id; }
void sys_page_tick(sys_page_id_t id) { (void)id; }
void sys_page_refresh(sys_page_id_t id) { (void)id; }

#endif /* CONFIG_LVGL && CONFIG_JS */
