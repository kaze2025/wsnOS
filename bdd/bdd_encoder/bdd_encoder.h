/**
 * @file bdd_encoder.h
 * wsnOS BDD 总线上的旋转编码器（表冠）：转动、按键，以及由这两样归纳出来的
 * 单击 / 连击 / 长按。
 *
 * 与板卡上相同的“硬件”契约：编码器挂在虚拟总线上，上层只从它读取事件。
 *
 *   设备路径    "/vbus/encoder"        （总线：/vbus，名称：encoder）
 *   驱动名称    "encoder"              （必须与设备名称完全相等）
 *   打开模式    O_RDONLY               （独占，与所有 BDD 设备一样）
 *
 * 硬件只产生两种东西
 * -------------------
 *   转动：一格一格（+1 / -1），正方向 = 顺时针 / 向前；
 *   按键：按下 / 松开。
 *
 * 板卡上的驱动把编码器两路正交信号解码成一格一格，按键消抖，然后调用
 *
 *     bdd_encoder_feed_rotate( +1 或 -1 )
 *     bdd_encoder_feed_button( 1 或 0 )
 *
 * 模拟器里它们来自 LCD 窗口（bdd/bdd_lcd/）：滚轮 -> feed_wheel()（把
 * Windows 的 1/120 格累加成整格），滚轮按下 / 松开 -> feed_button()。
 *
 * 读出来的事件（bdd_encoder_event_t.type）
 * -------------------------------
 *   原始事实（每一下都有，应用可以自己做手势）：
 *       BDD_ENCODER_DOWN    按键按下
 *       BDD_ENCODER_UP      按键松开
 *       BDD_ENCODER_ROTATE  转过 @c delta 格（一次读取内的同向转动已合并）
 *
 *   归纳出来的手势（驱动在读取时按时钟算出，应用可以只用它们）：
 *       BDD_ENCODER_CLICK   单击：按下后不足 BDD_ENCODER_LONG_MS 就松开，
 *                           且 BDD_ENCODER_DOUBLE_MS 内没有第二下
 *       BDD_ENCODER_DOUBLE  连击：两下单击，间隔不超过 BDD_ENCODER_DOUBLE_MS
 *                           且两下都没按到长按时间
 *       BDD_ENCODER_LONG    长按：按住时每隔 BDD_ENCODER_LONG_MS 一次，
 *                           @c held_ms 是已经按住的时长（1 s、2 s、3 s……）
 *
 *   单击是**延迟**报告的（等连击窗口过去），所以鼠标松开后最多
 *   BDD_ENCODER_DOUBLE_MS 才收到 CLICK；DOWN / UP 是立刻给的，要即时
 *   “按下去”的手感用它们。连击的那一支不会先冒出一个 CLICK：两下短按只
 *   产生一个 DOUBLE。
 *
 * 轮询模型
 * --------
 * 长按的每秒一次、单击的延迟报告都不是由中断推的，而是在
 * bdd_encoder_read() 里按 wsn_get_msec() 算出来的。这要求使用方**持续读取**
 * （框架主循环每圈一次，约 10 ms），否则按住不动时既不会收到 LONG，松开
 * 以后也不会收到 CLICK。队列满时丢最旧的样本，最新的永远进得来。
 *
 * 其他 ioctl：
 *   BDD_ENCODER_IOCTL_PENDING   WSN_U32 *   已排队的事件数（不含还要等时钟的
 *                                           长按 / 单击，它们在下一次读取时才算）
 *   BDD_ENCODER_IOCTL_DRAIN     NULL        丢弃所有已排队内容，手势状态归零
 *
 * 在没有该硬件（或没有 BDD 总线）的目标平台上，注册为空操作、打开失败，
 * 从而让 bdd_init_table.h 在任何平台上都能编译。
 */

#ifndef BDD_ENCODER_H_
#define BDD_ENCODER_H_

/* wsn_bdd.h 建立在基础类型之上，但自身并不包含这些类型。 */
#include "wsn_type.h"
#include "wsn_bdd.h"

/** 设备注册所用的路径。 */
#define BDD_ENCODER_PATH            "/vbus/encoder"

/** 设备 / 驱动名称（总线按名称完全相等进行绑定）。 */
#define BDD_ENCODER_NAME            "encoder"

/* ioctl 命令。其取值仅属于本驱动私有。 */
#define BDD_ENCODER_IOCTL_PENDING   0x0001u  /**< WSN_U32 *  待读取的事件数 */
#define BDD_ENCODER_IOCTL_DRAIN     0x0002u  /**< NULL       丢弃队列与手势 */

/** 长按的节奏：按住这么久报告第一次，之后每隔这么久再报告一次。 */
#ifndef BDD_ENCODER_LONG_MS
#define BDD_ENCODER_LONG_MS         1000u
#endif

/** 连击窗口：两下按下相隔不超过它才算连击；单击也要等它过去才报告。 */
#ifndef BDD_ENCODER_DOUBLE_MS
#define BDD_ENCODER_DOUBLE_MS       300u
#endif

/** Windows 滚轮一格 = 这个增量（GET_WHEEL_DELTA_WPARAM 的单位）。 */
#define BDD_ENCODER_WHEEL_DELTA     120

/** bdd_encoder_event_t.type */
enum
{
    BDD_ENCODER_ROTATE = 0,     /**< 转过 .delta 格（正 = 顺时针 / 向前） */
    BDD_ENCODER_DOWN   = 1,     /**< 按键按下                             */
    BDD_ENCODER_UP     = 2,     /**< 按键松开                             */
    BDD_ENCODER_CLICK  = 3,     /**< 单击                                 */
    BDD_ENCODER_DOUBLE = 4,     /**< 连击（两下单击）                     */
    BDD_ENCODER_LONG   = 5      /**< 长按，按住期间每秒一次               */
};

/** 一个编码器事件。由 bdd_encoder_read() 填充。 */
typedef struct bdd_encoder_event_s
{
    WSN_U32 valid;      /**< 1 = 该槽位存有事件，0 = 队列为空             */
    WSN_U32 type;       /**< BDD_ENCODER_*                                */
    WSN_S32 delta;      /**< ROTATE：转过的格数（正 = 顺时针 / 向前）     */
    WSN_U32 held_ms;    /**< LONG：已经按住的毫秒数                       */
} bdd_encoder_event_t;

/** 在虚拟总线上注册驱动 + 设备。
 *
 *  启动时由 port_bdd_init() 调用。只能安全地调用一次。 */
extern WSN_VOID bdd_encoder_register( WSN_VOID );

/* dev_open()/dev_read()/dev_ioctl() 的薄封装。 */
extern WSN_ERR_NO bdd_encoder_open( DEV_OPEN_ID *fid );
extern WSN_ERR_NO bdd_encoder_close( DEV_OPEN_ID fid );
/** 取下一个事件（含按时钟补发的手势）。@return 有事件 1，没有 0。 */
extern WSN_U32    bdd_encoder_read( DEV_OPEN_ID fid, bdd_encoder_event_t *ev );
/** 当前可读的事件数（不推进时钟；只用于判断“有没有东西”）。 */
extern WSN_U32    bdd_encoder_pending( DEV_OPEN_ID fid );
/** 丢弃所有已排队内容，并让手势状态归零（换屏幕时用）。 */
extern WSN_ERR_NO bdd_encoder_drain( DEV_OPEN_ID fid );

/* 数据注入点：由按键扫描 / 编码器 ISR（模拟器里是 LCD 窗口）调用，
 * 而不是由应用程序调用。没有客户端打开设备时样本会被丢弃。 */
extern WSN_VOID bdd_encoder_feed_rotate( WSN_S32 detents );
extern WSN_VOID bdd_encoder_feed_button( WSN_U32 pressed );
/** Windows 滚轮原始增量（GET_WHEEL_DELTA_WPARAM）；按 120 累加成整格。 */
extern WSN_VOID bdd_encoder_feed_wheel( WSN_S32 wheel_delta );

#endif /* BDD_ENCODER_H_ */
