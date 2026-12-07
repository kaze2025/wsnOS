/**
 * @file watch_deck.h
 * 手表内置的 C 一级页面（sys_interface.h 第 7 节的一级界面）。
 *
 * 这些是产品的应用页，和内置主界面一样是普通的 C UI，区别在于它们挂在
 * 一级界面链表里、每个占分页器的一页，用户可以在设置里增删、调序。
 * 实现见 deck_apps.c。
 */

#ifndef WATCH_DECK_H_
#define WATCH_DECK_H_

#include "sys_interface.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 计时器：大号计秒、开始 / 暂停、复位。 */
extern const sys_deck_app_t watch_deck_timer;

/** 长页：40 行的滚动列表，演示跟手滚动、惯性缓停和表冠步进。 */
extern const sys_deck_app_t watch_deck_long_page;

#ifdef __cplusplus
}
#endif

#endif /* WATCH_DECK_H_ */
