/**
 * @file bdd_touch.h
 * wsnOS BDD 总线上的触摸 / 指针输入，由模拟器的窗口提供数据。
 *
 * 与板卡上相同的“硬件”契约：输入设备挂在虚拟总线上，GUI 栈只从它读取事件。
 *
 *   设备路径    "/vbus/touch"          （总线：/vbus，名称：touch）
 *   驱动名称    "touch"                （必须与设备名称完全相等）
 *   打开模式    O_RDONLY               （独占，与所有 BDD 设备一样）
 *
 * 样本的来源是 LCD 窗口（bdd/bdd_lcd/）：其窗口过程把 WM_MOUSE* /
 * WM_KEY* / WM_CHAR 转换成样本，并用 bdd_touch_feed_*() 交给本驱动。
 * 这是模拟器对触摸控制器中断的替身；板卡上则由触摸/按键 ISR 调用同样的
 * 三个函数（或者换成通过 I2C 与控制器通信的驱动）。
 *
 * 键盘事件也经由同一个设备，因为在模拟器上窗口是唯一的输入源。带触摸
 * 面板和几个按键的板卡通常会把它们呈现为两个设备；GUI 栈只需任何能产生
 * BDD_TOUCH_TYPE_KEY / BDD_TOUCH_TYPE_TEXT 事件的设备即可。
 *
 * 读取：dev_read()
 * -------------------
 *   dev_read(fid, (WSN_U8 *)&ev, sizeof(ev))
 *       弹出一个已排队的样本。该调用不会失败——BDD 框架中没有“空”的
 *       错误码——因此处理函数总是返回 0，并在复制到事件时置 ev.valid = 1，
 *       队列为空时置 0。bdd_touch_read() 对此作了封装。
 *
 * 其他 ioctl：
 *   BDD_TOUCH_IOCTL_PENDING   WSN_U32 *   已排队的样本数（供 continue_reading 使用）
 *   BDD_TOUCH_IOCTL_DRAIN     NULL        丢弃所有已排队项
 *
 * 在具备该硬件的目标平台上该设备存在：注册调用把本头文件的 API 绑定到
 * 该板卡的驱动上，在没有该硬件时为空操作，从而让 bdd_init_table.h 在
 * 任何平台上都能编译。
 */

#ifndef BDD_TOUCH_H_
#define BDD_TOUCH_H_

/* wsn_bdd.h 建立在基础类型之上，但自身并不包含这些类型。 */
#include "wsn_type.h"
#include "wsn_bdd.h"

/** 设备注册所用的路径。 */
#define BDD_TOUCH_PATH          "/vbus/touch"

/** 设备 / 驱动名称（总线按名称完全相等进行绑定）。 */
#define BDD_TOUCH_NAME          "touch"

/* ioctl 命令。其取值仅属于本驱动私有。 */
#define BDD_TOUCH_IOCTL_PENDING 0x0001u  /**< WSN_U32 *     已排队的样本数    */
#define BDD_TOUCH_IOCTL_DRAIN   0x0002u  /**< NULL          丢弃队列          */

/** bdd_touch_event_t.type */
enum
{
    BDD_TOUCH_TYPE_POINTER = 0,     /**< 手指 / 鼠标；x、y、action        */
    BDD_TOUCH_TYPE_KEY     = 1,     /**< 不可打印按键，位于 .code         */
    BDD_TOUCH_TYPE_TEXT    = 2      /**< Unicode 码点，位于 .code         */
};

/** bdd_touch_event_t.action，仅用于 BDD_TOUCH_TYPE_POINTER。 */
enum
{
    BDD_TOUCH_MOVE = 0,
    BDD_TOUCH_DOWN = 1,
    BDD_TOUCH_UP   = 2
};

/** bdd_touch_event_t.code 用于 BDD_TOUCH_TYPE_KEY，由数据源映射。 */
enum
{
    BDD_TOUCH_KEY_UP = 1,
    BDD_TOUCH_KEY_DOWN,
    BDD_TOUCH_KEY_LEFT,
    BDD_TOUCH_KEY_RIGHT,
    BDD_TOUCH_KEY_ESC,
    BDD_TOUCH_KEY_DEL,
    BDD_TOUCH_KEY_BACKSPACE,
    BDD_TOUCH_KEY_ENTER,
    BDD_TOUCH_KEY_NEXT,
    BDD_TOUCH_KEY_PREV,
    BDD_TOUCH_KEY_HOME,
    BDD_TOUCH_KEY_END
};

/** 一个输入样本。由 bdd_touch_read() 填充。 */
typedef struct bdd_touch_event_s
{
    WSN_U32 valid;      /**< 1 = 该槽位存有事件，0 = 队列为空             */
    WSN_U32 type;       /**< BDD_TOUCH_TYPE_*                              */
    WSN_U32 action;     /**< 指针：MOVE/DOWN/UP；按键/文本：1 按下，0 释放 */
    WSN_S32 x;          /**< 面板像素坐标，仅指针事件                     */
    WSN_S32 y;          /**< 面板像素坐标，仅指针事件                     */
    WSN_U32 code;       /**< BDD_TOUCH_KEY_* 或 Unicode 码点               */
} bdd_touch_event_t;

/** 在虚拟总线上注册驱动 + 设备。
 *
 *  启动时由 port_bdd_init() 调用。只能安全地调用一次。 */
extern WSN_VOID bdd_touch_register( WSN_VOID );

/* dev_open()/dev_read()/dev_ioctl() 的薄封装。 */
extern WSN_ERR_NO bdd_touch_open( DEV_OPEN_ID *fid );
extern WSN_ERR_NO bdd_touch_close( DEV_OPEN_ID fid );
/** 弹出一个样本。@return 若已填充 @p ev 则返回 1，队列为空时返回 0。 */
extern WSN_U32    bdd_touch_read( DEV_OPEN_ID fid, bdd_touch_event_t *ev );
/** 当前已排队的样本数（驱动 LVGL 的 data->continue_reading）。 */
extern WSN_U32    bdd_touch_pending( DEV_OPEN_ID fid );
/** 丢弃所有已排队内容（例如重新打开后残留的旧样本）。 */
extern WSN_ERR_NO bdd_touch_drain( DEV_OPEN_ID fid );

/* 数据注入点：由 LCD 窗口（bdd/bdd_lcd/）调用，而不是由应用程序调用。
 * 在没有客户端打开该设备期间，样本会被丢弃。 */
extern WSN_VOID bdd_touch_feed_pointer( WSN_U32 action, WSN_S32 x, WSN_S32 y );
extern WSN_VOID bdd_touch_feed_key( WSN_U32 key, WSN_U32 pressed );
extern WSN_VOID bdd_touch_feed_text( WSN_U32 code_point );

#endif /* BDD_TOUCH_H_ */
