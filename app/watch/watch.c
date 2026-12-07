/**
 * @file watch.c
 * `wsnOS.exe watch` —— 手表产品，建立在系统框架之上。
 *
 * 让框架成为一台手表的一切都在本文件和 app/watch/ 中：面板尺寸与形状、
 * 窗口标题、框架解析的路径（小程序、记住的主界面）、本文件向框架注册的
 * 主界面（内置 C 的时钟 / 健康 / 日历 + watch/faces 里的 JS 主界面），
 * 以及三个边缘页面
 * （mini_apps.c / messages.c / control_center.c）。框架本身是
 * sys_framework/，对手表一无所知——也不知道这些东西分别是什么。
 *
 * 安装小程序或 JS 主界面无需重新编译：把它的文件夹放进 fs_win32/watch/，
 * 然后重启或热重载即可。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "wsn_api.h"
#include "wsn_test.h"

#include "watch.h"
#include "watch_deck.h"
#include "watch_homes.h"
#include "watch_pages.h"
#include "watch_sensors.h"

/* 指定初始化器：字段的增删由框架决定，位置初始化会让它静默错位。 */
const sys_framework_config_t g_watch_cfg =
{
    .title      = WATCH_TITLE,
    .width      = WATCH_HOR_RES,
    .height     = WATCH_VER_RES,
    .round      = WATCH_ROUND,
    .task_name  = WATCH_TASK_NAME,
    .fs_root    = WATCH_FS_ROOT,
    .apps_dir   = WATCH_APPS_DIR,
    .home_cfg   = WATCH_HOME_CFG,
    .task_stack = WATCH_TASK_STACK,
    .task_prio  = WATCH_TASK_PRIO,

    /* 表冠转动的**反向防抖**系数（毫秒）：顺着转时蹦出来的反方向一格，
     * 距上一次转动不足这个窗口就当噪声丢掉；隔了窗口的反向才算真的反向。
     * 越大越不被反跳干扰（真实反向也等得越久），0 = 框架默认值。
     * 产品在这里调。 */
    .encoder_debounce_ms = 500,
};

/* 手表的主界面：三个内置 C 主界面（时钟 / 健康 / 日历）加上 watch/faces
 * 里的 JS 主界面。框架按「内置（注册顺序）→ 索引目录扫描」把它们排成
 * 链表，永远显示表头；用户长按选择后表头随之改变，并记在 home.cfg 里。
 * 第一个注册的是时钟，所以没有 home.cfg 时它就落在表头。 */
static void watch_register_homes(void)
{
    (void)sys_home_register(&watch_home_clock);
    (void)sys_home_register(&watch_home_health);
    (void)sys_home_register(&watch_home_calendar);
    sys_home_index_dir(WATCH_JS_HOMES_DIR);
}

/* 框架的三个槽位分别承载什么。注册即可生效：槽位注册了哪个 C 页面
 * （或小程序），框架就滑出哪个；这里没有列出的槽位就是一张黑页。 */
static void watch_register_pages(void)
{
    (void)sys_page_register(SYS_PAGE_EDGE_LEFT,   &watch_mini_apps_page);
    (void)sys_page_register(SYS_PAGE_EDGE_BOTTOM, &watch_messages_page);
    (void)sys_page_register(SYS_PAGE_EDGE_TOP,    &watch_control_center_page);

    /* 没有来源的应用（开机就启动的）落在应用网格上；从边缘页面启动的应用
     * 不进这里，它们结束时回主界面 —— 边缘页面只是临时层，退出后再把那一
     * 层留在面前，用户会以为没退出去。这个落点同时是 JS 主界面
     * sys.open("apps") 的目标。 */
    sys_page_set_return(SYS_PAGE_EDGE_LEFT);
}

/* 一级页面里的内置 C 应用页。注册了就进候选，用户自己在设置里决定要不要
 * 把它留在第一级、排第几（默认一个都不加，一级页面只有主界面）。 */
static void watch_register_deck(void)
{
    (void)sys_deck_register(&watch_deck_timer);
    (void)sys_deck_register(&watch_deck_long_page);
}

WSN_VOID wsn_watch_test(void)
{
    watch_register_homes();
    watch_register_deck();
    watch_register_pages();

    /* 框架提供交互，产品提供数值：sys.hr()、sys.steps() 等之所以存在，
     * 只因为手表在这里注册了它们（见 watch_sensors.c）。 */
    watch_sensors_register();

    sys_framework_run(&g_watch_cfg);
}

#endif /* CONFIG_LVGL && CONFIG_JS */
