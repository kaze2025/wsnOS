/**
 * @file wsndemo.h
 * 最小的系统框架产品（wsndemo）：没有应用，主界面和三个边缘页面都是纯色加一行标题。
 *
 * 它和 app/watch/ 是同一层的两个产品，只是简单到只剩框架：用来验证翻页、
 * 边缘页面、返回这些框架行为，而不掺杂任何小程序 / JS 主界面 / 传感器。
 *
 *   面板        466x466 圆屏，窗口标题 "wsnOS wsndemo"
 *   主界面      纯色 + “wsnOS demo 框架”（SYS_HOME_C）
 *   边缘页面    左 / 下 / 上三条，各一块纯色 + 标题（SYS_PAGE_C）
 *   应用        无（apps_dir 指向一个不存在的目录）
 *
 * 实现见 wsndemo.c。系统框架本身一行都不用改。
 */

#ifndef WSNDEMO_H_
#define WSNDEMO_H_

#include "wsn_type.h"
#include "sys_interface.h"

#define WSNDEMO_HOR_RES       466
#define WSNDEMO_VER_RES       466
#define WSNDEMO_ROUND         1         /* 1 = 圆屏；方屏产品改成 0 */

#define WSNDEMO_TITLE         "wsnOS wsndemo"
#define WSNDEMO_TASK_NAME     "wsndemo"
#define WSNDEMO_TASK_STACK    (8 * 1024u)   /* PORT_STACK 个元素：框架 + LVGL（实测峰值 ~20.6 KB）*/
#define WSNDEMO_TASK_PRIO     6

/* 存储路径：故意指向不存在的目录 —— 没有小程序、没有 JS 主界面、
 * 没有记住的主界面选择。 */
#define WSNDEMO_FS_ROOT       "fs_win32/wsndemo"
#define WSNDEMO_APPS_DIR      "wsndemo/apps"
#define WSNDEMO_HOME_CFG      "wsndemo/home.cfg"

/** 由 app/main.c 的演示表调用（`wsnOS.exe wsndemo`）。 */
extern WSN_VOID wsn_wsndemo_test( WSN_VOID );

#endif /* WSNDEMO_H_ */
