/**
 * @file wsndemo.c
 * `wsnOS.exe wsndemo` —— 最小的系统框架产品。
 *
 * 没有任何应用：主界面和三个边缘页面都是纯色加一行标题。产品只做
 * 三件事 —— 填一份 sys_framework_config_t、注册一个内置 C 主界面、注册
 * 三块页面，然后交给 sys_framework_run()。框架是原样的，一行没动。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "wsn_api.h"

#include "wsndemo.h"

/* 四块纯色：主界面 + 左 / 下 / 上三个边缘页面。 */
#define WSNDEMO_COL_HOME     0x16233du
#define WSNDEMO_COL_LEFT     0x3a1f2eu
#define WSNDEMO_COL_BOTTOM   0x1f3a2eu
#define WSNDEMO_COL_TOP      0x2e2a3au

/* 指定初始化器：字段的增删由框架决定，位置初始化会让它静默错位。 */
static const sys_framework_config_t g_wsndemo_cfg =
{
    .title      = WSNDEMO_TITLE,
    .width      = WSNDEMO_HOR_RES,
    .height     = WSNDEMO_VER_RES,
    .round      = WSNDEMO_ROUND,
    .task_name  = WSNDEMO_TASK_NAME,
    .fs_root    = WSNDEMO_FS_ROOT,
    .apps_dir   = WSNDEMO_APPS_DIR,
    .home_cfg   = WSNDEMO_HOME_CFG,
    .task_stack = WSNDEMO_TASK_STACK,
    .task_prio  = WSNDEMO_TASK_PRIO,
};

/* 把一块容器刷成纯色（覆盖它原来的样式；圆角 / 裁剪仍由框架控制）。 */
static void fill(lv_obj_t *root, uint32_t rgb)
{
    lv_obj_set_style_bg_color(root, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
}

/* 纯色 + 一行居中的标题。 */
static void fill_with_text(lv_obj_t *root, uint32_t rgb, const char *text)
{
    lv_obj_t *lbl;

    fill(root, rgb);

    lbl = sys_ui_label(root, text, &lv_font_sys_22, 0xf2f6ffu);
    lv_obj_center(lbl);
}

/* ---- 主界面：一块纯色 + 标题 ------------------------------------------ */
static void demo_home_build(lv_obj_t *root)
{
    fill_with_text(root, WSNDEMO_COL_HOME, "wsnOS demo 框架");
}

static const sys_home_t g_demo_home =
{
    .kind  = SYS_HOME_C,
    .id    = "wsndemo",
    .name  = "wsndemo",
    .icon  = "D",
    .color = WSNDEMO_COL_HOME,
    .build = demo_home_build,
};

/* ---- 三个边缘页面：各一块纯色 + 标题 ---------------------------------- */
static void demo_page_left(lv_obj_t *root)
{
    fill_with_text(root, WSNDEMO_COL_LEFT, "左边缘界面");
}

static void demo_page_bottom(lv_obj_t *root)
{
    fill_with_text(root, WSNDEMO_COL_BOTTOM, "下边缘界面");
}

static void demo_page_top(lv_obj_t *root)
{
    fill_with_text(root, WSNDEMO_COL_TOP, "上边缘界面");
}

static const sys_page_t g_demo_edge_left =
{
    .kind  = SYS_PAGE_C,
    .name  = "wsndemo/left",
    .build = demo_page_left,
};

static const sys_page_t g_demo_edge_bottom =
{
    .kind  = SYS_PAGE_C,
    .name  = "wsndemo/bottom",
    .build = demo_page_bottom,
};

static const sys_page_t g_demo_edge_top =
{
    .kind  = SYS_PAGE_C,
    .name  = "wsndemo/top",
    .build = demo_page_top,
};

WSN_VOID wsn_wsndemo_test(WSN_VOID)
{
    /* 注册必须发生在 sys_framework_run() 之前：框架在任务启动时就把
     * 主界面链表和页面表封好了。 */
    (void)sys_home_register(&g_demo_home);

    (void)sys_page_register(SYS_PAGE_EDGE_LEFT,   &g_demo_edge_left);
    (void)sys_page_register(SYS_PAGE_EDGE_BOTTOM, &g_demo_edge_bottom);
    (void)sys_page_register(SYS_PAGE_EDGE_TOP,    &g_demo_edge_top);

    /* 产品只提供"有什么"，交互全在框架。 */
    sys_framework_run(&g_wsndemo_cfg);
}

#endif /* CONFIG_LVGL */
