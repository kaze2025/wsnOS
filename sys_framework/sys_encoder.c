/**
 * @file sys_encoder.c
 * 框架的旋转编码器输入（见 sys_encoder.h）。
 *
 * 编码器只是一个设备：驱动在 bdd/bdd_encoder/ 里，把转动、按键归纳成
 * 单击 / 连击 / 长按。这里做三件事：
 *
 *   1. 把设备的事件码翻译成框架的 SYS_ENCODER_*（唯一翻译点）；
 *   2. 转动做**反向防抖**：顺着转时偶尔蹦出来的反方向一格丢掉（见下面的
 *      g_debounce_ms），产品通过配置调窗口；
 *   3. 决定"谁收得到"——事件跟着屏幕走，屏幕上那个应用收，别的应用
 *      （后台的、上一屏的）一个都收不到。
 *
 * 把 drain 放在"换屏幕"这一刻，是为了让按键不跨屏：在应用里松开、一下
 * 退出应用，那一下的单击不能落到下一屏的应用头上。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_encoder.h"

#include "bdd_encoder.h"        /* BDD_ENCODER_*：设备侧的事件码 */

#include "sys_os_hal.h"

/* 打开日志之外再打印每个事件（和 sys_ui.c 的 UI_DBG 一个用途）。
 * 调试手势时序时打开：-DSYS_ENC_DBG=1。 */
#ifndef SYS_ENC_DBG
#define SYS_ENC_DBG     0
#endif

static DEV_OPEN_ID    g_fid = DEV_OPEN_ID_INVALID;
static sys_encoder_handler_t g_fn;
static int            g_context = -1;   /* -1 = 还没落过任何屏幕 */

/* 转动的**反向防抖**：产品给的窗口（毫秒）。
 *
 * 编码器（包括模拟器的滚轮）在顺着一个方向转时，偶尔会蹦出一格反方向的
 * 噪声 —— 往下滚着突然识别到一次"往上回滚"。规则：
 *
 *   - 和上一次接受的转动同方向：立刻发；
 *   - 反方向，且距上一次接受的转动不足窗口：当成噪声，**丢掉**；
 *   - 反方向，但已经隔了窗口：用户是真的要反向，接受并改向。
 *
 * 窗口越大越不容易被反跳，代价是真实反向也要等这么久才认。
 * g_rot_ms 只在**接受**时更新，所以持续的反向转过窗口之后会自然通过。 */
static uint32_t       g_debounce_ms = SYS_ENCODER_DEBOUNCE_DEFAULT_MS;
static int            g_rot_dir;        /* 上一次接受的转动方向：+1/-1/0 */
static uint32_t       g_rot_ms;         /* 上一次接受转动的时刻 */

/* 设备事件码 -> 框架事件码。
 *
 * 这是 bdd/bdd_encoder 与 sys_interface.h 之间唯一的翻译点：两份定义各自
 * 独立，谁都不依赖对方的数值。设备以后新增事件，这里返回 -1，poll() 丢掉
 * 它 —— 宁可少一个事件，也不要把它当成别的事件送错。 */
static int framework_code( WSN_U32 bdd_type )
{
    switch( bdd_type ) {
    case BDD_ENCODER_ROTATE: return SYS_ENCODER_ROTATE;
    case BDD_ENCODER_DOWN:   return SYS_ENCODER_DOWN;
    case BDD_ENCODER_UP:     return SYS_ENCODER_UP;
    case BDD_ENCODER_CLICK:  return SYS_ENCODER_CLICK;
    case BDD_ENCODER_DOUBLE: return SYS_ENCODER_DOUBLE;
    case BDD_ENCODER_LONG:   return SYS_ENCODER_LONG;
    default:                 return -1;
    }
}

#if SYS_ENC_DBG
static const char *enc_name( int type )
{
    switch( type ) {
    case SYS_ENCODER_ROTATE: return "rotate";
    case SYS_ENCODER_DOWN:   return "down";
    case SYS_ENCODER_UP:     return "up";
    case SYS_ENCODER_CLICK:  return "click";
    case SYS_ENCODER_DOUBLE: return "double";
    case SYS_ENCODER_LONG:   return "long";
    default:                 return "?";
    }
}
#endif

void sys_encoder_init(void)
{
    if (g_fid != DEV_OPEN_ID_INVALID)
    {
        return;
    }

    if (bdd_encoder_open(&g_fid) != WSN_ERR_NON)
    {
        g_fid = DEV_OPEN_ID_INVALID;
        SYS_HAL->log("[enc] no rotary encoder at %s\r\n", BDD_ENCODER_PATH);
        return;
    }

    /* 打开之前的样本属于上一次运行。 */
    (void)bdd_encoder_drain(g_fid);
    SYS_HAL->log("[enc] rotary encoder ready (wheel = rotate, "
                 "middle button = press, reverse debounce %u ms)\r\n",
                 (unsigned)g_debounce_ms);
}

void sys_encoder_set_handler(sys_encoder_handler_t fn)
{
    g_fn = fn;
}

void sys_encoder_set_debounce(uint32_t ms)
{
    g_debounce_ms = (ms == 0u) ? SYS_ENCODER_DEBOUNCE_DEFAULT_MS : ms;
}

/* 一格转动经过反向防抖之后再发。 */
static void rot_accept(int32_t delta)
{
    uint32_t now = SYS_HAL->now_ms();
    int      dir = (delta > 0) ? 1 : -1;

    if (delta == 0)
    {
        return;
    }

    if (g_rot_dir != 0 && dir != g_rot_dir &&
        (uint32_t)(now - g_rot_ms) < g_debounce_ms)
    {
        /* 顺着转的时候蹦出来的一格反向：噪声，丢掉。 */
#if SYS_ENC_DBG
        SYS_HAL->log("[enc] drop reverse delta=%d (%ums since last)\r\n",
                     (int)delta, (unsigned)(now - g_rot_ms));
#endif
        return;
    }

    g_rot_dir = dir;
    g_rot_ms  = now;

#if SYS_ENC_DBG
    SYS_HAL->log("[enc] rotate delta=%d (debounce %ums)\r\n",
                 (int)delta, (unsigned)g_debounce_ms);
#endif
    if (g_fn != NULL)
    {
        g_fn(SYS_ENCODER_ROTATE, delta, 0u);
    }
}

static void forward(int type, int32_t delta, uint32_t held_ms)
{
    if (g_fn == NULL)
    {
        return;
    }
#if SYS_ENC_DBG
    SYS_HAL->log("[enc] %s delta=%d held=%u\r\n",
                 enc_name(type), (int)delta, (unsigned)held_ms);
#endif
    g_fn(type, delta, held_ms);
}

void sys_encoder_poll(int context)
{
    bdd_encoder_event_t ev;

    if (g_fid == DEV_OPEN_ID_INVALID)
    {
        return;
    }

    /* 屏幕上换人了：上一屏排着队的按下 / 松开 / 手势都不是给新应用的；
     * 方向也忘掉，新屏幕上的第一格不该被上一屏的方向"防抖"掉。 */
    if (context != g_context)
    {
        (void)bdd_encoder_drain(g_fid);
        g_context = context;
        g_rot_dir = 0;
    }

    while (bdd_encoder_read(g_fid, &ev))
    {
        int type = framework_code(ev.type);

        if (type < 0)
        {
            continue;           /* 设备的新事件：这一版框架不认识 */
        }

        if (type == SYS_ENCODER_ROTATE)
        {
            rot_accept((int32_t)ev.delta);
            continue;
        }

        forward(type, (int32_t)ev.delta, ev.held_ms);
    }
}

#endif /* CONFIG_LVGL */
