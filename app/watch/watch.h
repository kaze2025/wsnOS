/**
 * @file watch.h
 * 手表产品：手表向系统框架告知的关于自身的一切。sys_framework/ 与产品
 * 无关，因此面板尺寸与形状、窗口标题、任务参数以及三条存储路径都定义在
 * 这里——方屏面板或其它屏幕尺寸的产品只需修改本文件。实现位于 watch.c。
 *
 *   设备存储         fs_win32/watch/apps/<name>/main.js   小程序
 *                    fs_win32/watch/faces/<name>/main.js  JS 主界面
 *                    fs_win32/watch/home.cfg              选中的主界面
 *   硬件             /vbus/lcd, /vbus/touch, /vbus/speaker, /vbus/video,
 *                    /vbus/sensors（见 bdd/）
 */

#ifndef WATCH_H_
#define WATCH_H_

#include "wsn_type.h"
#include "sys_interface.h"

/* HUAWEI WATCH 6（42 mm）：1.38 英寸圆形 AMOLED，466x466，338 ppi。 */
#define WATCH_HOR_RES       466
#define WATCH_VER_RES       466
#define WATCH_ROUND         1       /* 1：圆形面板，0：方形面板 */
#define WATCH_TITLE         "wsnOS 系统框架"

#define WATCH_TASK_NAME     "watch"
#define WATCH_TASK_STACK    (8 * 1024u)     /* PORT_STACK 个元素：JS + LVGL（实测峰值 ~20.6 KB）*/
#define WATCH_TASK_PRIO     6

/* 由框架解析的设备路径；fs_root 仅用于空状态提示
 * （“把 apps 文件夹放到 ... 下”）。 */
#define WATCH_FS_ROOT       "fs_win32/watch"
#define WATCH_APPS_DIR      "watch/apps"
/* JS 主界面的索引目录（目录名是历史沿用的，框架不关心它叫什么）。内置
 * C 主界面不需要目录，它由 watch.c 注册。 */
#define WATCH_JS_HOMES_DIR  "watch/faces"
#define WATCH_HOME_CFG      "watch/home.cfg"

/** 由 watch.c 交给 sys_framework_run() 的配置。 */
extern const sys_framework_config_t g_watch_cfg;

#endif /* WATCH_H_ */
