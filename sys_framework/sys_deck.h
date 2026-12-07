/**
 * @file sys_deck.h
 * 一级界面链表 —— 框架内部接口。
 *
 * 一级界面是一张链表：表头永远是主界面（框架自己造的哨兵节点，固化，
 * 不可删不可移），后面按用户排列的顺序挂着内置 C 应用页和已安装的 JS
 * 小程序。分页器每一页对应链表的一个节点，左右滑动就是沿链表走。
 *
 * 链表约定（sys_ui.c 依赖它）：
 *
 *   - 表头 g_head 的 kind 永远是 SYS_DECK_HOME；
 *   - 最后一个节点的 next == NULL —— 所有遍历都以它为结束条件；
 *   - add / del / move / reload 之后都必须重新保证这一点。
 *
 * 本文件只管理链表与持久化，不碰 LVGL（页面指针只是存着，由 sys_ui.c
 * 填、由 sys_ui.c 用）。公开接口（sys_deck_register 等）声明在
 * sys_interface.h。
 */

#ifndef SYS_DECK_H_
#define SYS_DECK_H_

#include "sys_interface.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 产品最多注册多少个内置 C 应用页。 */
#define SYS_DECK_REG_MAX   8

/** 表头之后最多挂多少个一级页面。 */
#define SYS_DECK_MAX       8

/** 持久化身份（home_cfg 里的一行）最多多长。 */
#define SYS_DECK_KEY_MAX   160

/** 表头身份 key：主界面不写进配置（配置第 0 行已经就是它）。 */
#define SYS_DECK_HOME_KEY  "home"

/** 重建链表：表头 + 读 home_cfg 第 1..N 行恢复一级页面。
 *  只在 UI 任务里、且没有 JS 主界面脚本运行时调用（首次在
 *  sys_ui_init()）。 */
void sys_deck_reload(void);

/** 把「主界面 + 一级页面」整份写回 home_cfg（第 0 行主界面，
 *  之后一行一个一级页面）。主界面选择变化与一级页面增删调序都走它。
 *  @return 0 成功；没有文件系统 / 写失败 -1。 */
int sys_deck_save(void);

/** 一级页面发生增删调序之后通知框架（框架重建分页器并回到第 0 页）。 */
void sys_deck_set_change_cb(void (*cb)(void));

/** 记录第 @p idx 页对应的分页器页面对象（重建分页器时调用）。 */
void sys_deck_set_page(int idx, struct _lv_obj_t *page);

/** 第 @p idx 页对应的分页器页面对象；没有则 NULL。 */
struct _lv_obj_t *sys_deck_page_at(int idx);

/** @p idx 是内置 C 应用页时返回它的定义；表头与 JS 页面返回 NULL。 */
const sys_deck_app_t *sys_deck_app_at(int idx);

/** @p idx 是 JS 页面时返回脚本入口路径；否则 NULL。 */
const char *sys_deck_path_at(int idx);

/** 入口路径对应的页面下标；不是一级页面时返回 -1。 */
int sys_deck_index_of_path(const char *path);

#ifdef __cplusplus
}
#endif

#endif /* SYS_DECK_H_ */
