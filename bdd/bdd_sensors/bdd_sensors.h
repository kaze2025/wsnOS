/**
 * @file bdd_sensors.h
 * wsnOS BDD 总线的模拟传感器模块。
 *
 * 与板卡上相同的“硬件”契约：人体传感器（心率、SpO2、计步器、皮肤温度、
 * 电量计、天气源）挂在虚拟总线上，系统框架只从它们读取一份快照。
 *
 *   设备路径    "/vbus/sensors"        （总线：/vbus，名称：sensors）
 *   驱动名称    "sensors"              （必须与设备名称相等）
 *   打开模式    O_RDONLY               （独占，与所有 BDD 设备一样）
 *
 * 在模拟器上，一个低优先级的 wsnOS 任务伪造这些传感器：心率会漂移，步数
 * 会增加，电量会下降。板卡上则由真实的传感器驱动（或 BLE 通知处理程序）
 * 注册同一个设备，上层框架无需改变。
 *
 * 读取：dev_read()
 * -------------------
 *   dev_read(fid, (WSN_U8 *)&snap, sizeof(snap))
 *       复制当前快照。与 /vbus/touch 不同，本设备始终有数据，因此缓冲区
 *       过短会被当作错误（WSN_ERR_PARAM），而不是返回空样本。所有任务都以
 *       协作方式运行，因此读取永远不会落在传感器任务更新到一半的时候。
 *
 * 在具备该硬件的目标平台上该设备存在：注册调用把本头文件的 API 绑定到
 * 该板卡的驱动上，在没有该硬件时为空操作，从而让 bdd_init_table.h 在
 * 任何平台上都能编译。
 */

#ifndef BDD_SENSORS_H_
#define BDD_SENSORS_H_

/* wsn_bdd.h 建立在基础类型之上，但自身并不包含这些类型。 */
#include "wsn_type.h"
#include "wsn_bdd.h"

/** 设备注册所用的路径。 */
#define BDD_SENSORS_PATH            "/vbus/sensors"

/** 设备 / 驱动名称（总线按名称完全相等进行绑定）。 */
#define BDD_SENSORS_NAME            "sensors"

/** 快照中携带的历史 / 数组大小。 */
#define BDD_SENSORS_HR_HIST         12      /**< 每小时 5 分钟一个心率样本 */
#define BDD_SENSORS_STRESS_HIST     12      /**< 压力样本                   */
#define BDD_SENSORS_WEEK_DAYS       7       /**< 最近 7 天的步数            */
#define BDD_SENSORS_STR_MAX         16      /**< 天气/城市字符串，UTF-8 + '\0' */

/** 模拟传感器模块的一份快照。 */
typedef struct bdd_sensors_s
{
    WSN_S32 heart_rate;         /**< 次/分                                 */
    WSN_S32 spo2;               /**< 血氧，%                               */
    WSN_S32 stress;             /**< 1..100                                */
    WSN_S32 steps;              /**< 今日步数                              */
    WSN_S32 step_goal;          /**< 每日目标                              */
    WSN_S32 calories;           /**< 今日消耗的千卡                        */
    WSN_S32 sleep_minutes;      /**< 昨晚睡眠                              */
    WSN_S32 battery;            /**< %，缓慢下降                           */
    WSN_S32 temperature;        /**< 皮肤温度，单位 0.1 摄氏度             */
    WSN_S32 weather_temp;       /**< 摄氏度                                */
    char    weather[BDD_SENSORS_STR_MAX];   /**< UTF-8，例如 "晴"（晴天）  */
    char    city[BDD_SENSORS_STR_MAX];      /**< UTF-8，例如 "深圳"        */

    /* ---- 活动数据，由计步器推导 ---------------------------------------- */
    WSN_S32 active_minutes;     /**< 今日中等活动分钟数                    */
    WSN_S32 distance_m;         /**< 今日步行米数                          */
    WSN_S32 floors;             /**< 爬楼层数                              */
    WSN_S32 stand_hours;        /**< 12 小时中至少有一步的小时数           */

    /* ---- 历史 ---------------------------------------------------------- */
    WSN_S32 hr_rest;            /**< 静息心率                              */
    WSN_S32 hr_max;             /**< 今日最高心率                          */
    WSN_S32 hr_hist[BDD_SENSORS_HR_HIST];       /**< 最近一小时，每 5 分钟一个 */
    WSN_S32 stress_hist[BDD_SENSORS_STRESS_HIST];/**< 最近一小时             */
    WSN_S32 steps_week[BDD_SENSORS_WEEK_DAYS];  /**< [0]=6 天前..今天       */
    WSN_S32 week_max;           /**< steps_week 中最高的柱                 */

    /* ---- 睡眠阶段，单位分钟 -------------------------------------------- */
    WSN_S32 sleep_deep;
    WSN_S32 sleep_light;
    WSN_S32 sleep_rem;
    WSN_S32 sleep_awake;

    WSN_S32 battery_hours;      /**< 预计剩余小时数                        */

    /* ---- 天气详情 ------------------------------------------------------ */
    WSN_S32 weather_high;
    WSN_S32 weather_low;
    WSN_S32 aqi;                /**< 空气质量指数                          */
    WSN_S32 humidity;           /**< %                                     */
    WSN_S32 wind_level;         /**< 蒲福风级                              */
} bdd_sensors_t;

/** 在虚拟总线上注册驱动 + 设备。
 *
 *  启动时由 port_bdd_init() 调用。只能安全地调用一次。仿真任务不在这里
 *  启动：它在第一次 open 时启动，因此无论总线多早被初始化，设备都能工作。 */
extern WSN_VOID bdd_sensors_register( WSN_VOID );

/* dev_open()/dev_read() 的薄封装。 */
extern WSN_ERR_NO bdd_sensors_open( DEV_OPEN_ID *fid );
extern WSN_ERR_NO bdd_sensors_close( DEV_OPEN_ID fid );
/** 复制当前快照。@return 成功时返回 WSN_ERR_NON。 */
extern WSN_ERR_NO bdd_sensors_read( DEV_OPEN_ID fid, bdd_sensors_t *out );

#endif /* BDD_SENSORS_H_ */
