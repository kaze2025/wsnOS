# wsnOS

**一个小型抢占式 RTOS：Linux / Windows 双平台模拟器 + LVGL 9.6 图形 + JerryScript 小程序 + Cortex-M3 移植参考。**

[![CI](https://github.com/kaze2025/wsnOS/actions/workflows/ci.yml/badge.svg)](https://github.com/kaze2025/wsnOS/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**项目主页与演示视频：<https://kaze2025.github.io/wsnOS/>**

![watch demo](docs/media/watch-preview.gif)

小型 RTOS，PC 上 GCC emulate 跑各种 demo 学习/验证。**Linux 原生 + Windows 原生**双平台支持。

## 快速开始

```bash
# Linux 版
make
./output/wsnOS selftest
./output/wsnOS sleep

# Windows 版（在 Linux 交叉编译）
make -f Makefile.mingw          # 出 output/wsnOS.exe + tools/dist/wsnOS-windows.zip
                                # 把 zip 拷到 Windows 解压双击 test_windows.bat
                                # 默认已启用 LVGL 和 JerryScript：
                                #   wsnOS.exe lvgl
                                #   wsnOS.exe js
                                #   wsnOS.exe jsui   (JS 驱动 LVGL 界面)
                                #   wsnOS.exe watch  (智能手表 + 可安装小程序)
                                #   wsnOS.exe fs     (模拟设备文件系统 fs_win32/)
                                #   wsnOS.exe speaker (BDD 喇叭：蜂鸣音 / PCM / WAV)
                                #   wsnOS.exe video  (BDD 视频设备：MP4 / TS 解码自检)
                                #   wsnOS.exe js apps/hello.js  (指定应用)
# 不需要图形 / JS 引擎时：
make -f Makefile.mingw LVGL=0
make -f Makefile.mingw JS=0
# 显示像素格式（默认 RGB565；ARGB8888 带逐像素 alpha）：
make -f Makefile.mingw LCD_DEPTH=32
```

详细参见 [docs/BUILDING.md](docs/BUILDING.md)。

## 完整文档

| 文档 | 内容 |
|---|---|
| **[docs/architecture.html](docs/architecture.html)** | **一页看全：系统分层 / 每层接口 / 每层移植说明（HTML，浏览器打开）** |
| **[docs/BUILDING.md](docs/BUILDING.md)** | 完整编译/测试/依赖指南（**新拿到源码包看这个**） |
| [docs/LVGL_PORT.md](docs/LVGL_PORT.md) | **LVGL 9.6 移植说明（全部走 wsnOS 通用接口 + 开关）** |
| [docs/JS_PORT.md](docs/JS_PORT.md) | **JerryScript JS 引擎移植说明（wsnOS 服务 + FS + MCU 预留 + 开关）** |
| [docs/SYS_FRAMEWORK.md](docs/SYS_FRAMEWORK.md) | **系统框架层（可切换的主界面 + 一级界面链表 / 分页器：内置 C UI 与从 FS 安装的 JS 应用混排 + JS 小程序：微信/地图/美团/抖音，以手表为例）** |
| [docs/BDD_LCD.md](docs/BDD_LCD.md) | **BDD 屏幕/触摸设备（Win32 窗口 + 模拟 PSRAM 帧缓冲 + 窗口消息转输入事件）** |
| [docs/BDD_SPEAKER.md](docs/BDD_SPEAKER.md) | **BDD 喇叭设备（Win32 waveOut 接入总线：蜂鸣音 / PCM / WAV）** |
| [docs/BDD_VIDEO.md](docs/BDD_VIDEO.md) | **BDD 视频设备（Media Foundation：MP4 / MPEG-TS / 直播流 → RGB565 帧 + PCM）** |
| [docs/SETUP_LINUX.md](docs/SETUP_LINUX.md) | Linux 端一键部署 MinGW 交叉编译环境 |
| [docs/README_WIN.md](docs/README_WIN.md) | Windows 用户使用说明 |
| [docs/TEST_PLAN.md](docs/TEST_PLAN.md) | 23 个测试用例 + 实测结果（23/23 PASS） |
| [docs/LINUX_BUG_FIX.md](docs/LINUX_BUG_FIX.md) | 原版 Linux segfault bug 详细分析 |
| [docs/WINDOWS_PORT_OPTIONS.md](docs/WINDOWS_PORT_OPTIONS.md) | 三种 Windows 移植方案对比 |

## 源码结构

```
sys_framework/ 系统框架层（框架 UI / 一级界面链表与分页器 / 小程序宿主 /
              会话与音频仲裁 / sys JS 对象 / 中文字体）
              对外只有 sys_interface.h；对下只有移植层 sys_os_hal.c（转调 wsnOS 接口）
app/         main.c（demo 分发入口）+ wsn_test.h（demo 声明）
  test/           各 demo 与 RTOS 测试（lvgl_demo.c、js_ui_demo.c、test_*.c …）
  watch/          手表特有的 C（demo 入口、三块边缘页面、内置 C 一级页面、
                  控制中心里的「设置」）
    faces/        内置 C 主界面，一个主界面一个 .c（home_clock.c 时钟、
                 home_health.c 健康、home_calendar.c 日历）
                 fs_win32/watch 下放 JS 主界面与小程序
bdd/         总线/设备/驱动框架
  bdd_speaker/  Windows 模拟喇叭（waveOut → BDD 设备 /vbus/speaker）
  bdd_video/    Windows 模拟播放器（Media Foundation → BDD 设备 /vbus/video）
  bdd_lcd/      Windows 模拟屏幕（窗口 + 模拟 PSRAM 帧缓冲 → BDD 设备 /vbus/lcd）
  bdd_touch/    Windows 模拟触摸/键盘（窗口消息 → BDD 设备 /vbus/touch）
  bdd_encoder/  Windows 模拟旋转编码器/表冠（滚轮 + 中键 → BDD 设备 /vbus/encoder）
  bdd_sensors/  Windows 模拟传感器（心率/血氧/步数/电量/天气 → /vbus/sensors）
kernel/      RTOS 核心（任务/调度/同步原语/timer/内存）
port/
  bsp_linux/ Linux BSP (ucontext + SIGALRM)
  bsp_win32/ Windows BSP (Fibers + TimerQueue + QPC + wsn_services 后端)
  bsp_stm32/ STM32 BSP (裸机移植参考)
  wsn_services.h/.c  wsnOS 通用系统服务（控制台/墙钟/时区/退出）
  fs/        文件系统抽象（PC 后端挂载 fs_win32/，MCU 用 FatFs）
third_party/
  lvgl/      LVGL v9.6.0 官方源码（MIT）
  jerryscript/ JerryScript v3.0.0 amalgamated（Apache-2.0）
  os_port/   第三方库的 wsnOS 适配层，与硬件无关
    lvgl/    LVGL 配置 + 端口层（只调 wsnOS 接口）
    js/      JerryScript 端口层（引擎 / 绑定 / 应用加载，文件走 fs_*）
fs_win32/    模拟的设备存储；apps/ 下放 JS 应用，watch/apps/ 下放手表小程序
             （一个小程序一个目录，入口 main.js，素材放同一目录：图片进 res/
              ——每个应用/主界面目录都有 res/，现在只有 music/res 有 PNG；
              music/audio 是循环曲目 WAV，video/clips
              是视频小程序的 MP4 / MPEG-TS 素材；watch/faces/ 同样是每个 JS 主界面
              一个目录，手表用 sys_home_index_dir("watch/faces") 注册它；
              watch/home.cfg 是选中的主界面，其后每行是一个一级页面）
tools/       开发与构建辅助（都不参与编译）
  video/     mf_probe.c / mf_cut.c / mp4_to_ts.py：视频素材探查、无损切片、
             MP4→TS 重封装
  scripts/   gen_sys_fonts.*：中文子集字体；gen_app_logos：每个小应用的
             res/logo.png 图标；gen_music_art / gen_music_audio：音乐小程序的
             封面 PNG 与循环曲目 WAV；sys_input / sys_dragshot：模拟器点按
             滑动与拖动截图；setup_mingw_linux.sh：部署 MinGW 工具链
  dist/      打包输出（make dist / srcpkg，已 gitignore）
docs/        文档
```

## 平台支持

| 平台 | 入口 | 产物 | 主测环境 |
|---|---|---|---|
| Linux x86-64 | `make` | `output/wsnOS` | Ubuntu 20.04 |
| Windows x86-64 | `make -f Makefile.mingw` | `output/wsnOS.exe` | Windows 10 22H2 / 11 |

工具链 + 源码宏完全隔离，互不干扰。详见 [docs/BUILDING.md §1.1 §1.2](docs/BUILDING.md)。

## 发布包

| Target | 产物 | 用途 |
|---|---|---|
| `make -f Makefile.mingw` | `tools/dist/wsnOS-windows.{zip,tar.gz}` | Windows 用户解压即用（含 exe + 测试脚本 + 文档）|
| `make -f Makefile.mingw srcpkg` | `tools/dist/wsnOS-src.{zip,tar.gz}` | 源码包发给其他人 |

## 许可证

本项目使用 [MIT License](LICENSE)。第三方组件：LVGL v9.6.0（MIT，[`third_party/lvgl/LICENCE.txt`](third_party/lvgl/LICENCE.txt)）、JerryScript v3.0.0（Apache-2.0，[`third_party/jerryscript/LICENSE`](third_party/jerryscript/LICENSE)），详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## 项目主页

网站源码是 `docs/index.html`，GitHub Pages 直接发布 `docs/`：<https://kaze2025.github.io/wsnOS/>。
演示视频由 [`tools/scripts/record_watch_demo.py`](tools/scripts/record_watch_demo.py) 录制（需要 ffmpeg）。
