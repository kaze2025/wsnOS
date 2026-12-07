/**
 * @file watch_homes.h
 * 手表产品自己提供的主界面。
 *
 * 框架（sys_framework/）只知道「主界面链表」：节点是 C 内置 UI 还是索引
 * 目录里的 JS 脚本，它都不关心，只显示表头。哪些节点存在由产品决定 ——
 * 本文件声明内置的那几个，watch.c 在 sys_framework_run() 之前按顺序注册
 * 它们，并把 watch/faces 作为 JS 主界面的索引目录交给框架：
 *
 *   内置 C    faces/home_clock.c      时钟   节点 watch_home_clock
 *   内置 C    faces/home_health.c     健康   节点 watch_home_health
 *   内置 C    faces/home_calendar.c   日历   节点 watch_home_calendar
 *   索引目录  watch/faces/<名字>/main.js    全部 JS 主界面（框架扫描）
 *
 * 内置节点按注册顺序排在扫描节点之前，所以首次启动（没有 home.cfg 时）
 * 落在表头，也就是时钟。想再加一个内置主界面：往 faces/ 写一份 sys_home_t
 * 常量，在这里声明，在 watch.c 里多注册一次即可 —— 框架不用改。
 */

#ifndef WATCH_HOMES_H_
#define WATCH_HOMES_H_

#include "sys_interface.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 内置的 C 时钟主界面：大号时间、日期、步数与电量，长按可换成别的
 *  主界面。数值来自 watch_sensors.h，时间来自 sys_time_now()。 */
extern const sys_home_t watch_home_clock;

/** 内置的 C 健康主界面：实时心率，加血氧 / 消耗 / 睡眠 / 压力四张卡片。
 *  数据与小程序在 `sys` 上看到的是同一份传感器快照。 */
extern const sys_home_t watch_home_health;

/** 内置的 C 日历主界面：大号日期、星期，加当月月历（今天带圆底高亮）。 */
extern const sys_home_t watch_home_calendar;

#ifdef __cplusplus
}
#endif

#endif /* WATCH_HOMES_H_ */
