/**
 * @file home_health.c
 * 手表的第二个内置 C 主界面：健康。
 *
 * 和 home_clock.c 是同一层东西（一个 .c 一个 sys_home_t），区别只在画的
 * 内容：上面是实时心率，下面四张卡片是血氧 / 消耗 / 睡眠 / 压力。数值全部
 * 来自 watch_sensors.h，也就是小程序在 `sys` 对象上看到的同一份快照 ——
 * 主界面和脚本不会各读各的。
 *
 * 执行模型与时钟主界面一致：build() 画一次，tick() 由框架空闲时约 100 ms
 * 调一次，只在数值真的变了才重写标签。主界面从不阻塞主循环。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"

#include "watch_homes.h"
#include "watch_sensors.h"

#include <stdio.h>

/* 框架调色板（sys_interface.h）。 */
#define C_TEXT      SYS_UI_COL_TEXT
#define C_MUTED     SYS_UI_COL_MUTED
#define C_CARD      SYS_UI_COL_CARD
#define C_HR        0xff5f6du   /* 心率红：调色板里没有，主界面自带一个 */

#define HEALTH_HINT "长按切换主界面"

/* 四张统计卡片：一行摆开，按面板宽度居中。 */
#define CARD_NUM    4
#define CARD_W      100
#define CARD_H      72
#define CARD_GAP    7
#define CARD_Y      214
#define CARD_X      (((int32_t)466 - (CARD_NUM * CARD_W + \
                     (CARD_NUM - 1) * CARD_GAP)) / 2)

static lv_obj_t *g_hr;              /* 大号心率数字 */
static lv_obj_t *g_card_val[CARD_NUM];

static const char *const CARD_NAME[CARD_NUM] = { "血氧", "消耗", "睡眠", "压力" };

/* 四张卡片的数值，顺序与 CARD_NAME 一致。 */
static void health_values(char buf[CARD_NUM][16])
{
    double sleep_min = watch_sensors_sleep();
    int    h         = (int)(sleep_min / 60.0);
    int    m         = (int)sleep_min % 60;

    if (m < 0)
    {
        m = 0;
    }

    snprintf(buf[0], 16, "%d%%", (int)(watch_sensors_spo2() + 0.5));
    snprintf(buf[1], 16, "%d",   (int)(watch_sensors_calories() + 0.5));
    snprintf(buf[2], 16, "%dh%02d", h, m);      /* 纯 ASCII：不新增字形 */
    snprintf(buf[3], 16, "%d",   (int)(watch_sensors_stress() + 0.5));
}

static void health_tick(void)
{
    char buf[CARD_NUM][16];
    char hr[16];
    int  i;

    if (g_hr == NULL)
    {
        return;                 /* 还没物化（或刚被拆掉） */
    }

    snprintf(hr, sizeof(hr), "%d", (int)(watch_sensors_hr() + 0.5));
    sys_ui_set_text(g_hr, hr);

    health_values(buf);
    for (i = 0; i < CARD_NUM; i++)
    {
        sys_ui_set_text(g_card_val[i], buf[i]);
    }
}

static void health_build(lv_obj_t *root)
{
    lv_obj_t *lbl;
    char      buf[CARD_NUM][16];
    int       i;

    /* 旧对象可能已经被框架清掉了：句柄一律重新赋值。 */
    g_hr = NULL;
    for (i = 0; i < CARD_NUM; i++)
    {
        g_card_val[i] = NULL;
    }

    sys_ui_style_panel(root);

    lbl = sys_ui_text(root, "心率", &lv_font_sys_16, C_MUTED, 0, 0);
    lv_obj_align(lbl, LV_ALIGN_CENTER, 0, -166);

    g_hr = sys_ui_text(root, "", &lv_font_montserrat_48, C_HR, 0, 0);
    lv_obj_align(g_hr, LV_ALIGN_CENTER, 0, -118);

    lbl = sys_ui_text(root, "BPM", &lv_font_sys_16, C_MUTED, 0, 0);
    lv_obj_align(lbl, LV_ALIGN_CENTER, 0, -78);

    health_values(buf);
    for (i = 0; i < CARD_NUM; i++)
    {
        lv_obj_t *card = sys_ui_panel(root,
                                      CARD_X + i * (CARD_W + CARD_GAP), CARD_Y,
                                      CARD_W, CARD_H, C_CARD, 14);

        g_card_val[i] = sys_ui_text(card, buf[i], &lv_font_sys_22, C_TEXT,
                                    0, 0);
        lv_obj_align(g_card_val[i], LV_ALIGN_CENTER, 0, -12);

        lbl = sys_ui_text(card, CARD_NAME[i], &lv_font_sys_16, C_MUTED, 0, 0);
        lv_obj_align(lbl, LV_ALIGN_CENTER, 0, 18);
    }

    lbl = sys_ui_text(root, HEALTH_HINT, &lv_font_sys_16, C_MUTED, 0, 0);
    lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -62);
}

const sys_home_t watch_home_health =
{
    .kind   = SYS_HOME_C,
    .id     = "health",         /* 持久化身份：改显示文案不会丢选择 */
    .name   = "健康(内置)",
    .icon   = "健",
    .color  = SYS_UI_COL_GREEN,
    .script = NULL,

    .build  = health_build,
    .show   = health_tick,      /* 重新进入视野时立刻校正数值 */
    .hide   = NULL,
    .tick   = health_tick,
};

#endif /* CONFIG_LVGL && CONFIG_JS */
