/**
 * @file sys_home.h
 * 主界面注册表（链表）—— 框架内部接口。
 *
 * 主界面由产品注册：一个内置 C UI 节点（sys_home_register()）加一个 JS
 * 主界面索引目录（sys_home_index_dir()）。链表按「内置节点（注册顺序）→
 * 目录里扫描到的 JS 节点」重建，框架永远显示表头；用户在选择器里选中某个
 * 节点时，它被摘下来插到表头并写进 home_cfg。
 *
 * 链表约定（sys_ui.c 依赖它）：
 *
 *   - 表头 g_head 就是当前显示的主界面；
 *   - 链表的最后一个节点 next == NULL —— 所有遍历都以它为结束条件；
 *   - 重载与选择之后都必须重新保证这一点。
 *
 * 本文件只管理链表与持久化，不碰 LVGL。公开接口（sys_home_register 等）
 * 声明在 sys_interface.h；这里的是框架自己的 .c 之间用的。
 */

#ifndef SYS_HOME_H_
#define SYS_HOME_H_

#include "sys_interface.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 产品最多注册多少个内置主界面。 */
#define SYS_HOME_BUILTIN_MAX  8

/** 索引目录里最多收多少个 JS 主界面。 */
#define SYS_HOME_SCAN_MAX     16

/** 持久化身份（home_cfg 里的一行）最多多长。 */
#define SYS_HOME_KEY_MAX      160

/** 链表节点。@p home 指向产品注册的结构或扫描池里的副本。 */
typedef struct sys_home_node_s
{
    const sys_home_t       *home;
    struct sys_home_node_s *next;   /**< 尾节点必须是 NULL */
} sys_home_node_t;

/** 重建链表：内置节点 + 重扫索引目录，并恢复 home_cfg 里记住的节点。
 *  只在 UI 任务里、且没有 JS 主界面脚本运行时调用（首次在 sys_ui_init()，
 *  之后每次打开主界面选择器）。 */
void sys_home_reload(void);

/** 链表长度（遍历到 next == NULL）。 */
int sys_home_count(void);

/** 第 @p idx 个节点的主界面；越界返回 NULL。 */
const sys_home_t *sys_home_at(int idx);

/** 把 @p home 对应的节点摘下来插到表头（尾节点仍以 NULL 收尾），并把它的
 *  身份 key 写进 home_cfg。
 *  @return 0 成功；@p home 不在当前链表里返回 -1。 */
int sys_home_select(const sys_home_t *home);

/** 产品注册的 JS 主界面索引目录；未注册时返回 ""。 */
const char *sys_home_dir(void);

/** @p home 的持久化身份 key（"c:<id>" 或 "js:<脚本路径>"）。
 *  @return 0 成功；参数无效或缓冲不够返回 -1。 */
int sys_home_key(const sys_home_t *home, char *buf, unsigned len);

#ifdef __cplusplus
}
#endif

#endif /* SYS_HOME_H_ */
