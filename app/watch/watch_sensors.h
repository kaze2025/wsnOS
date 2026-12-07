/**
 * @file watch_sensors.h
 * 手表的身体数据，提供给小程序和主界面使用。
 *
 * 框架（sys_framework/）是 UI 与交互框架：它知道如何显示一个界面，却不知道
 * 佩戴者的心率是多少。那属于产品，因此手表产品读取 /vbus/sensors
 * （bdd/bdd_sensors/），并把希望脚本看到的数值注册为 `sys` getter：
 *
 *   sys.hr()        心率，bpm               sys.calories()  今日消耗，kcal
 *   sys.spo2()      血氧，%                 sys.sleep()     昨夜睡眠，分钟
 *   sys.steps()     今日步数                sys.stress()    1..100
 *   sys.stepGoal()  每日步数目标            sys.battery()   电量，%
 *
 * 在带真实传感器块的板子上，同一 BDD 设备由传感器驱动注册，本文件无需
 * 修改。
 */

#ifndef WATCH_SENSORS_H_
#define WATCH_SENSORS_H_

#ifdef __cplusplus
extern "C" {
#endif

/** 在 `sys` 对象上注册手表的 getter。请在 sys_framework_run() 之前调用；
 *  框架此后创建的每个引擎（主界面和小程序）都能看到它们。
 *
 *  设备在第一次读取时打开并保持打开；设备缺失时（构建中不含仿真器的
 *  传感器块），每个 getter 都返回 0。 */
void watch_sensors_register(void);

/** 同一份快照，给 C 代码用（内置主界面就画在这里）。设备不存在时返回 0。
 *  与 `sys` 上的同名 getter 一一对应 —— sys.steps() 和
 *  watch_sensors_steps() 读到的是同一份数据。 */
double watch_sensors_steps(void);       /**< 今日步数                     */
double watch_sensors_battery(void);     /**< 电量，%                      */
double watch_sensors_hr(void);          /**< 心率，bpm                    */
double watch_sensors_spo2(void);        /**< 血氧，%                      */
double watch_sensors_calories(void);    /**< 今日消耗，千卡               */
double watch_sensors_sleep(void);       /**< 昨夜睡眠，分钟               */
double watch_sensors_stress(void);      /**< 压力 1..100                  */

#ifdef __cplusplus
}
#endif

#endif /* WATCH_SENSORS_H_ */
