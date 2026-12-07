/**
 * @file sys_fonts.h
 * 主界面 UI 和小程序使用的中日韩子集字体。
 *
 * LVGL 自带的字体只覆盖拉丁字符；本项目里的中文字形由两个用
 * lv_font_conv 从 Noto Sans SC（SIL OFL 1.1）生成的字体提供。
 * 它们只包含本项目实际用到的字形，从而小到足以放进 MCU flash：
 *
 *   lv_font_sys_16   正文
 *   lv_font_sys_22   标题
 *
 * 构建过程不会重新生成它们；新增中文字符串后运行
 *
 *   python -I tools\scripts\gen_sys_fonts.py
 *
 * （需要 node/npx；也有同名的 .ps1）。生成器从 sys_framework/ 与产品的
 * app/watch/ 下的 C 源码、以及 fs_win32/watch 里两个脚本目录（小程序
 * 和 JS 主界面，包含子目录）下的每个 .js 中收集所有非 ASCII 字符，
 * 所以改完界面文案后只需重新运行一次。
 */

#ifndef SYS_FONTS_H_
#define SYS_FONTS_H_

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

LV_FONT_DECLARE(lv_font_sys_16)
LV_FONT_DECLARE(lv_font_sys_22)

#ifdef __cplusplus
}
#endif

#endif /* SYS_FONTS_H_ */
