/**
 * @file lvgl_demo.c
 * 用于 wsnOS Windows 模拟的 LVGL 9.6 演示程序。
 *
 * 两个 wsnOS 任务协同工作：
 *
 *   lvgl_task   (优先级 6)  拥有所有 LVGL 调用。它调用 lv_timer_handler()，
 *                         然后按 LVGL 请求的延时调用 wsn_sleep()，
 *                         完全就是经典的"在任务中跑 LVGL"模式。
 *
 *   sensor_task (优先级 4)  每 120 ms 产生一个模拟的传感器值，并通过一个
 *                         volatile 变量发布。LVGL 定时器读取该变量并更新
 *                         控件 -- 传感器任务不进行任何 LVGL 调用，因此不会
 *                         发生跨线程的 LVGL 访问。
 *
 * 面板是一个 BDD 设备（/vbus/lcd，bdd/bdd_lcd/），它自己的消息泵是第三个
 * wsnOS 任务；鼠标/键盘是第二个设备（/vbus/touch，bdd/bdd_touch/）。
 * LVGL 的 tick/睡眠/内存分配全部经由 wsnOS（wsn_get_msec / wsn_sleep /
 * wsn_mem_alloc），控制台输出和进程退出经由 wsn_services.h。
 * GUI 路径上任何地方都不涉及原生线程。
 */

#include "wsn_api.h"
#include "wsn_test.h"
#include "wsn_services.h"

#if (CONFIG_LVGL > 0)

#include "lv_port.h"

/* 在 Windows fiber 移植层上，字节大小是 stack_size * sizeof(PORT_STACK)
 * （x64 上为 8），所以 16K 个元素 == 128 KB 的 fiber 栈。 */
#define LVGL_TASK_STACK_SIZE    16 * 1024u
#define SENSOR_TASK_STACK_SIZE  4 * 1024u

static WSN_TASK_TCB  g_lvgl_tcb;
static PORT_STACK    g_lvgl_stack[LVGL_TASK_STACK_SIZE];
static WSN_TASK_TCB  g_sensor_tcb;
static PORT_STACK    g_sensor_stack[SENSOR_TASK_STACK_SIZE];

/* 由 sensor_task 发布，由 LVGL 定时器回调消费。 */
static volatile WSN_U32 g_sensor_value = 0;
static volatile WSN_U32 g_clicks = 0;

/* lv_tick_get() 就是 wsn_get_msec()，即自 wsnOS 启动以来的毫秒数；
 * 记住 UI 启动时的值，以便演示显示 GUI 任务的运行时长。 */
static uint32_t g_tick_base;

/* 回调中需要用到的控件句柄。 */
static lv_obj_t         *g_lbl_status;
static lv_obj_t         *g_bar;
static lv_obj_t         *g_chart;
static lv_chart_series_t *g_series;
static lv_obj_t         *g_led;
static lv_obj_t         *g_lbl_clicks;

/*----------------------------------------------------------------------------
 * 调色板
 *--------------------------------------------------------------------------*/
#define COL_BG       0x0b1220
#define COL_CARD     0x111c2e
#define COL_BORDER   0x1e293b
#define COL_TEXT     0xe2e8f0
#define COL_MUTED    0x64748b
#define COL_ACCENT   0x22d3ee
#define COL_ACCENT2  0x6366f1
#define COL_GREEN    0x22c55e

/*----------------------------------------------------------------------------
 * 辅助函数
 *--------------------------------------------------------------------------*/
static lv_obj_t *make_card(lv_obj_t *parent, uint8_t grow)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_scrollable(card, false);
    lv_obj_set_flex_grow(card, grow);
    lv_obj_set_height(card, lv_pct(100));
    lv_obj_set_style_bg_color(card, lv_color_hex(COL_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(COL_BORDER), 0);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_set_style_pad_all(card, 14, 0);
    lv_obj_set_style_pad_gap(card, 10, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    return card;
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, uint32_t color,
                            const lv_font_t *font)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_color(lbl, lv_color_hex(color), 0);
    if (font != NULL) {
        lv_obj_set_style_text_font(lbl, font, 0);
    }
    return lbl;
}

/*----------------------------------------------------------------------------
 * 控件回调（全部经由 lv_timer_handler 在 lvgl_task 内运行）
 *--------------------------------------------------------------------------*/
static void button_cb(lv_event_t *e)
{
    (void)e;
    g_clicks++;
    lv_label_set_text_fmt(g_lbl_clicks, "Clicks: %u", (unsigned)g_clicks);
}

static void slider_cb(lv_event_t *e)
{
    lv_obj_t *slider = (lv_obj_t *)lv_event_get_target(e);
    int32_t v = lv_slider_get_value(slider);
    lv_led_set_brightness(g_led, (uint8_t)((v * 255) / 100));
}

static void ui_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    WSN_U32 sensor = g_sensor_value;

    lv_label_set_text_fmt(g_lbl_status,
                          "LVGL tick : %u ms\n"
                          "RTOS task : lvgl_task (prio 6)\n"
                          "Sensor    : %u %%",
                          (unsigned)(lv_tick_get() - g_tick_base),
                          (unsigned)sensor);

    lv_bar_set_value(g_bar, (int32_t)sensor, LV_ANIM_ON);
    lv_chart_set_next_value(g_chart, g_series, (int32_t)sensor);
}

/*----------------------------------------------------------------------------
 * UI 构建
 *--------------------------------------------------------------------------*/
static void build_ui(void)
{
    lv_obj_t *scr = lv_screen_active();

    g_tick_base = lv_tick_get();
    lv_obj_set_scrollable(scr, false);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(scr, 16, 0);
    lv_obj_set_style_pad_gap(scr, 12, 0);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    /* ---- 头部 --------------------------------------------------------- */
    lv_obj_t *header = lv_obj_create(scr);
    lv_obj_set_scrollable(header, false);
    lv_obj_set_width(header, lv_pct(100));
    lv_obj_set_height(header, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(header, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_all(header, 0, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    make_label(header, "wsnOS + LVGL", COL_TEXT, &lv_font_montserrat_28);
    make_label(header, "LVGL v9.6.0  |  Win32 simulator  |  800x480",
               COL_MUTED, NULL);

    /* ---- 主体 --------------------------------------------------------- */
    lv_obj_t *body = lv_obj_create(scr);
    lv_obj_set_scrollable(body, false);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_pad_all(body, 0, 0);
    lv_obj_set_style_pad_gap(body, 12, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);

    /* 左卡片：RTOS 桥接状态 */
    lv_obj_t *left = make_card(body, 3);

    make_label(left, "RTOS -> LVGL bridge", COL_ACCENT, &lv_font_montserrat_20);

    g_lbl_status = make_label(left,
                              "LVGL tick : 0 ms\n"
                              "RTOS task : lvgl_task (prio 6)\n"
                              "Sensor    : 0 %",
                              COL_TEXT, NULL);

    g_bar = lv_bar_create(left);
    lv_obj_set_width(g_bar, lv_pct(100));
    lv_obj_set_height(g_bar, 16);
    lv_bar_set_range(g_bar, 0, 100);
    lv_obj_set_style_radius(g_bar, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g_bar, lv_color_hex(COL_BORDER), LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_bar, lv_color_hex(COL_ACCENT),
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(g_bar, lv_color_hex(COL_ACCENT2),
                                   LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(g_bar, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);

    /* 传感器 / LED 行 */
    lv_obj_t *row = lv_obj_create(left);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_style_pad_gap(row, 10, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g_led = lv_led_create(row);
    lv_obj_set_size(g_led, 18, 18);
    lv_led_set_color(g_led, lv_color_hex(COL_GREEN));
    lv_led_set_brightness(g_led, 200);
    make_label(row, "sensor link", COL_MUTED, NULL);

    make_label(left, "LED brightness", COL_MUTED, NULL);

    lv_obj_t *slider = lv_slider_create(left);
    lv_obj_set_width(slider, lv_pct(100));
    lv_slider_set_range(slider, 0, 100);
    lv_slider_set_value(slider, 78, LV_ANIM_OFF);
    lv_obj_add_event_cb(slider, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* 右卡片：实时图表 */
    lv_obj_t *right = make_card(body, 2);
    make_label(right, "Live sensor chart", COL_ACCENT, &lv_font_montserrat_20);

    g_chart = lv_chart_create(right);
    lv_obj_set_width(g_chart, lv_pct(100));
    lv_obj_set_flex_grow(g_chart, 1);
    lv_chart_set_type(g_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(g_chart, 40);
    lv_chart_set_update_mode(g_chart, LV_CHART_UPDATE_MODE_SHIFT);
    lv_chart_set_axis_range(g_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    lv_chart_set_div_line_count(g_chart, 3, 5);
    lv_obj_set_style_bg_color(g_chart, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_border_width(g_chart, 0, 0);
    lv_obj_set_style_radius(g_chart, 10, 0);
    lv_obj_set_style_pad_all(g_chart, 8, 0);
    lv_obj_set_style_line_width(g_chart, 2, LV_PART_ITEMS);
    lv_obj_set_style_size(g_chart, 0, 0, LV_PART_INDICATOR);

    g_series = lv_chart_add_series(g_chart, lv_color_hex(COL_ACCENT),
                                   LV_CHART_AXIS_PRIMARY_Y);
    {
        int i;
        for (i = 0; i < 40; i++) {
            lv_chart_set_next_value(g_chart, g_series, (int32_t)(i % 20));
        }
    }

    /* ---- 页脚 --------------------------------------------------------- */
    lv_obj_t *footer = lv_obj_create(scr);
    lv_obj_set_scrollable(footer, false);
    lv_obj_set_width(footer, lv_pct(100));
    lv_obj_set_height(footer, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(footer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(footer, 0, 0);
    lv_obj_set_style_pad_all(footer, 0, 0);
    lv_obj_set_style_pad_gap(footer, 12, 0);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *btn = lv_button_create(footer);
    lv_obj_set_scrollable(btn, false);
    lv_obj_set_height(btn, 36);
    lv_obj_set_style_bg_color(btn, lv_color_hex(COL_ACCENT2), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, 9, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_add_event_cb(btn, button_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *btn_label = make_label(btn, "Click me", COL_TEXT, NULL);
    lv_obj_center(btn_label);

    g_lbl_clicks = make_label(footer, "Clicks: 0", COL_MUTED, NULL);

    make_label(footer, "Mouse + keyboard input enabled", COL_MUTED, NULL);

    /* 100 ms 的 UI 刷新，由 lvgl_task 中的 lv_timer_handler() 驱动。 */
    lv_timer_create(ui_timer_cb, 100, NULL);
}

/*----------------------------------------------------------------------------
 * 任务
 *--------------------------------------------------------------------------*/
static WSN_VOID sensor_task(WSN_VOID)
{
    WSN_U32 value = 0;
    WSN_U32 up = 1;

    while (1) {
        if (up) {
            value += 2;
            if (value >= 100) {
                value = 100;
                up = 0;
            }
        } else {
            if (value >= 2) {
                value -= 2;
            } else {
                value = 0;
                up = 1;
            }
        }
        g_sensor_value = value;

        /* 两次采样间隔 120 ms；wsn_sleep() 会让出给调度器。 */
        wsn_sleep(MSEC2TICKS(120));
    }
}

static WSN_VOID lvgl_task(WSN_VOID)
{
    lv_display_t *disp;

    wsn_printf("[lvgl] task started (LVGL %d.%d.%d)\r\n",
               LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);

    lv_init();

    disp = lv_port_display_init();
    if (disp == NULL) {
        wsn_printf("[lvgl] display init failed\r\n");
        while (1) {
            wsn_sleep(SEC2TICKS(1));
        }
    }

    build_ui();

    while (1) {
        uint32_t wait_ms = lv_timer_handler();

        /* 关闭窗口会置上后端的 closed 标志（WM_DESTROY）。
         * 此时就退出演示，否则 RTOS 会继续无界面地跑下去，
         * 直到用户杀掉控制台。 */
        if (lv_port_display_closed()) {
            wsn_printf("[lvgl] window closed, exiting.\r\n");
            wsn_console_flush();
            wsn_system_exit(0);
        }

        /* LVGL 可能要求立即处理；限制睡眠时长，使 UI 保持响应而不空转。
         * 最小 1 tick 也保证协作式 Windows 调度器对其他任务保持公平。 */
        if (wait_ms < 2) {
            wait_ms = 2;
        } else if (wait_ms > 10) {
            wait_ms = 10;
        }

        wsn_sleep(MSEC2TICKS(wait_ms));
    }
}

WSN_VOID wsn_lvgl_test(void)
{
    wsn_task_create(&g_lvgl_tcb, (WSN_U8 *)"lvgl",
                    lvgl_task, 6,
                    g_lvgl_stack, LVGL_TASK_STACK_SIZE, WSN_NULL);

    wsn_task_create(&g_sensor_tcb, (WSN_U8 *)"sensor",
                    sensor_task, 4,
                    g_sensor_stack, SENSOR_TASK_STACK_SIZE, WSN_NULL);
}

#endif /* CONFIG_LVGL */
