# wsnOS 系统分层与目录对照

这份文档回答三件事：

1. 每个目录属于哪一层；
2. 每一层**向下**封装了哪些接口（它调用谁）；
3. 每一层**向上**提供了哪些接口（谁能调用它、通过什么头文件）。

规则只有一条，贯穿全树：**只能向下调用**。唯一的"向上回调"是平台层给内核的两个钩子
（`port_bdd_init()` 与 tick / idle 钩子），见第 6 节。

---

## 1. 一眼看全

```
┌──────────────────────────────────────────────────────────────────────┐
│ L5 产品 / 演示      app/watch/（手表） · app/wsndemo/（最小产品）     │
│                     app/test/（演示与测试）                           │
│                     只 include sys_interface.h（外加 lv_* 画控件）    │
├──────────────────────────────────────────────────────────────────────┤
│ L4 系统框架         sys_framework/                                    │
│                     主界面链表 · 一级界面分页器 · 三个边缘页槽位 ·     │
│                     小程序宿主 · 后台会话与音频仲裁 · sys.* 对象      │
├──────────────────────────────────────────────────────────────────────┤
│ L3 适配层           third_party/os_port/lvgl/   third_party/os_port/js/│
│                     port/fs/                    port/wsn_services.*   │
│                     LVGL 移植 · JS 引擎移植+绑定 · 文件系统 · 控制台  │
├──────────────────────────────────────────────────────────────────────┤
│ L2 设备层（BDD）    bdd/bdd_lcd · bdd_touch · bdd_encoder ·           │
│                     bdd_speaker · bdd_video · bdd_sensors · spi_sd    │
│                     挂在 /vbus/lcd、/vbus/touch、/vbus/speaker……      │
├──────────────────────────────────────────────────────────────────────┤
│ L1 内核             kernel/                                           │
│                     任务与调度 · tick · 信号量/互斥/消息队列/事件标志 │
│                     定时器 · 中断与下半部 · 内存 · BDD 总线 · 监控    │
├──────────────────────────────────────────────────────────────────────┤
│ L0 平台层（板级）   port/bsp_win32/（Windows 模拟器）                │
│                     port/bsp_linux/（Linux 模拟器）                  │
│                     port/bsp_stm32/（STM32 裸机参考）                │
└──────────────────────────────────────────────────────────────────────┘

第三方库（不属于任何层，只被 L3 封装）：third_party/lvgl/  third_party/jerryscript/
设备存储（数据，不参与链接）      ：fs_win32/
```

---

## 2. 目录 → 层对照表

| 目录 / 文件 | 层 | 职责 |
|---|---|---|
| `port/bsp_win32/` | L0 | Windows 模拟器的"板子"：Fibers 上下文、高精度 tick 定时器、日志窗口、QPC 时钟 |
| `port/bsp_linux/` | L0 | Linux 模拟器的同名实现（ucontext + SIGALRM） |
| `port/bsp_stm32/` | L0 | Cortex-M 板级实现（PendSV 上下文切换、SysTick） |
| `port/wsn_platform.h`、`port/irq_num_table.h` | L0 | 平台判定与中断号表 |
| `port/wsn_port.c`、`port/wsn_port.h` | L0→L1 边界 | 板级钩子：`port_bdd_init()`（设备表）、`wsn_tick_hook()`、`wsn_idle_task_hook()`、`port_irq_process()` |
| `kernel/inc/`、`kernel/src/` | L1 | 内核：调度、tick、同步原语、定时器、中断、内存、BDD 总线、监控 |
| `bdd/bdd_lcd/` | L2 | `/vbus/lcd` 显示设备（窗口 + 模拟 PSRAM 帧缓冲） |
| `bdd/bdd_touch/` | L2 | `/vbus/touch` 输入设备（指针/按键/文本样本队列） |
| `bdd/bdd_encoder/` | L2 | `/vbus/encoder` 旋转编码器（表冠：转动 + 按键，单击/连击/长按） |
| `bdd/bdd_speaker/` | L2 | `/vbus/speaker` 音频输出（waveOut 混音） |
| `bdd/bdd_video/` | L2 | `/vbus/video` 视频解码（Media Foundation） |
| `bdd/bdd_sensors/` | L2 | `/vbus/sensors` 人体传感器快照（心率/血氧/步数/电量） |
| `bdd/spi_sd.c`、`bdd/bdd_init_table.h`、`bdd/bdd_config.h` | L2 | SD 卡设备、设备注册声明表、BDD 配置 |
| `third_party/os_port/lvgl/` | L3 | LVGL 移植：显示/输入/文件系统/内存，以及 `lv_conf.h` 裁剪 |
| `third_party/os_port/js/` | L3 | JerryScript 移植、`os.*` / `lv.*` / `sys.*` 绑定、后台小程序服务 |
| `port/fs/` | L3 | 设备文件系统接口 + PC 后端（把卷映射到 `fs_win32/`） |
| `port/wsn_services.c/.h` | L3 | 平台必须提供的最小服务：控制台、Unix 时间、时区、退出 |
| `sys_framework/` | L4 | 与产品无关的 UI 框架与 JS 宿主；对外只有 `sys_interface.h` |
| `app/watch/` | L5 | 手表产品：面板尺寸、主界面、三块边缘页、一级页应用、传感器值 |
| `app/wsndemo/` | L5 | 最小产品：纯色 C 主界面 + 三块纯色边缘页，没有任何应用（`wsnOS.exe wsndemo`） |
| `app/test/`、`app/main.c`、`app/wsn_test.h` | L5 | 内核/外设演示与测试，以及 `wsnOS.exe <demo>` 的演示选择器 |
| `fs_win32/` | 数据 | 模拟器挂载的"设备卷"内容（小程序、JS 主界面、`home.cfg`） |
| `third_party/lvgl/`、`third_party/jerryscript/` | 第三方 | 原样 vendored，只经 L3 与系统往来 |
| `tools/`、`Makefile.mingw`、`makefile` | 构建 | 构建脚本、字体子集生成等工具 |

---

## 3. 逐层说明

### L0 平台层（`port/bsp_win32/`、`port/bsp_linux/`、`port/bsp_stm32/`）

**是什么。** 一棵树里唯一知道"自己跑在什么上面"的代码：Windows 的 Fibers、
`CreateWaitableTimerEx`、`waveOut`，Linux 的 `ucontext`，Cortex-M 的 PendSV / SysTick。

**向下封装。** 操作系统与硬件的原生接口：Win32 API、POSIX、MCU 寄存器。
`<windows.h>` / `<unistd.h>` 这类头只出现在三处：这一层、设备的平台实现
（`bdd/*_win32.c`），以及 `kernel/inc/wsn_internal.h` 里按 `_WIN32` 选平台的
那一小段（内核只借它拿 `CPU_SR` 等类型，不调用平台 API）。

**向上提供（内核只认识这些）。**

| 接口 | 头文件 | 说明 |
|---|---|---|
| `cpu_sr_save()` / `cpu_sr_restore()` | `port/bsp_*/cpu.h` | 临界区（内核的 `CPU_ENTER_CRITICAL()` 宏基于它们） |
| `cpu_first_switch()` / `cpu_context_switch()` | 同上 | 第一次/后续任务切换 |
| `cpu_enable_irqs()` / `cpu_disable_irqs()` | 同上 | tick 源起停 |
| `OS_MSEC_PER_SYSTICK`、`MSEC2TICKS`、`TICKS2MSEC`、`SEC2TICKS` | 同上 | tick ↔ 毫秒 |
| `bsp_init()` | 同上 | 时钟基准、定时器精度、平台初始化 |
| `wsn_tick_hook()` / `wsn_idle_task_hook()` | `port/wsn_port.h` | 内核每次 tick / 空闲任务每轮调用 |
| `port_irq_process(irq)` | 同上 | 中断入口（可选的中断模式） |
| `port_bdd_init()` | 同上 | **板级设备表**：把这块板上的 BDD 设备注册进总线（Windows 上就是六个 `bdd_*_register()`，见 `port/wsn_port.c`） |
| `wsn_console_write()` / `wsn_console_flush()` / `wsn_get_unix_msec()` / `wsn_get_tz_offset_min()` / `wsn_system_exit()` | `port/wsn_services.h` | 最小平台服务 |

**约束。** 不 include LVGL / JS / 框架；只包含 `wsn_internal.h` 与自己的头。

### L1 内核（`kernel/`）

**是什么。** 优先级抢占 + 可选时间片的微内核，外加 BDD 总线框架、内存管理和运行时监控。

**向下封装。** 平台层的 CPU 原语与钩子（上一节的表）、`bsp_init()` 之后的启动状态；
并且通过 `wsn_os_init()` 调用 `port_bdd_init()`，由板级代码登记设备。

**向上提供。** 全部声明在 `kernel/inc/`：

| 头文件 | 接口 | 用途 |
|---|---|---|
| `wsn_task.h` | `wsn_task_create()` | 建任务（栈以 `PORT_STACK` 为单位） |
| `wsn_system.h` | `wsn_os_init()` / `wsn_os_start()`、`CPU_ENTER_CRITICAL()` 等宏、字符串工具 | 启动与临界区 |
| `wsn_tick.h` | `wsn_get_msec()`、`wsn_sleep()` | 时间与睡眠（以 tick 计） |
| `wsn_sem.h` / `wsn_mutex.h` / `wsn_msg_queue.h` / `wsn_event_flags.h` / `wsn_signal.h` | `wsn_semaphore_*`、`wsn_mutex_*`、`wsn_mqueue_*`、`wsn_eflags_*`、异步信号 | 同步原语 |
| `wsn_timer.h` | `wsn_timer_init/register/unregister/update/process` | 软件定时器 |
| `wsn_irq.h` | `wsn_irq_register/request/free` | 中断注册与下半部 |
| `wsn_mem.h` | `wsn_mem_alloc/free/get_info` | 内核堆（PC 上是 8 MB 池） |
| `wsn_bdd.h` | 注册侧：`os_vbus_init`、`wsn_bus_init`、`wsn_dev_init`、`wsn_ops_init`、`wsn_drv_init`、`wsn_bus_register`、`wsn_dev_register`、`wsn_drv_register`；使用侧：`dev_open` / `dev_read` / `dev_write` / `dev_ioctl` / `dev_close` | 设备总线（BDD） |
| `wsn_circle_queue.h` / `wsn_list.h` | 圆环队列、链表 | 通用结构 |
| `wsn_monitor.h` | 运行时监控任务 | 每 10 s 打任务/栈/堆报告 |
| `wsn_config.h` | `CONFIG_*` 开关 | 见第 7 节 |

**约束。** 不 include LVGL / JS / `sys_framework`；与平台的联系只有 `cpu.h` 和
`wsn_port.h` 里的那几个符号。

### L2 设备层（`bdd/`）

**是什么。** 总线-驱动-设备模型下的几台设备，每台挂在 `/vbus/<名字>` 上。使用者只拿
路径和一组薄封装，看不见 ioctl 号、Win32 或寄存器。

**向下封装。** 内核的 BDD 核心（`wsn_dev_init` / `wsn_ops_init` / `wsn_drv_register` 等）、
内核同步原语与堆；以及各平台后端的系统 API（`waveOut`、Media Foundation、GDI、SD 驱动）。

**向上提供（给 L3 与 L4）。** 每台设备一个头文件、一组 `bdd_*` 函数：

| 设备 | 头文件 | 主要接口 |
|---|---|---|
| `/vbus/lcd` | `bdd/bdd_lcd/bdd_lcd.h` | `bdd_lcd_open/close/init/info/fb/flush/psram/psram_alloc/psram_reset/request_close/closed` |
| `/vbus/touch` | `bdd/bdd_touch/bdd_touch.h` | `bdd_touch_open/close/read/pending/drain`；样本注入 `bdd_touch_feed_pointer/feed_key/feed_text` |
| `/vbus/encoder` | `bdd/bdd_encoder/bdd_encoder.h` | `bdd_encoder_open/close/read/pending/drain`（转动、按下/松开、单击/连击/长按）；样本注入 `bdd_encoder_feed_rotate/feed_button/feed_wheel` |
| `/vbus/speaker` | `bdd/bdd_speaker/bdd_speaker.h` | `bdd_spk_open/close/set_volume/tone/play/play_loop/seek/stop/busy/set_format/write/queue` |
| `/vbus/video` | `bdd/bdd_video/bdd_video.h` | `bdd_vid_open/close/box/load/info/play/pause/seek/stop/unload/status/grab/audio` |
| `/vbus/sensors` | `bdd/bdd_sensors/bdd_sensors.h` | `bdd_sensors_open/close/read`（一份快照：心率/血氧/步数/电量…） |
| 注册 | 各自的 `bdd_*_register()` | 由 `port_bdd_init()` 调用一次 |

**约束。** 设备驱动不认识 LVGL、不认识脚本、不认识框架。

### L3 适配层（`third_party/os_port/`、`port/fs/`、`port/wsn_services.*`）

这一层的共同职责是**把第三方库和通用服务接到 wsnOS 的接口上**，让上下两边都不必互相
认识。共四块：

#### 3.1 LVGL 移植（`third_party/os_port/lvgl/`）

- **向下封装**：内核（`wsn_get_msec` 作 tick、`wsn_sleep` 作 delay、`wsn_mem_*` 作堆）、
  设备层（`bdd_lcd_*` 作显示、`bdd_touch_*` 作输入）、`fs_*` 作图片/字体的文件系统。
- **向上提供**：
  - `lv_port_display_init()`（建立 display + pointer/keypad indev，注册 flush/read 回调）、
    `lv_port_set_resolution()`、`lv_port_set_title()`、`lv_port_display_closed()`；
  - 输入补充：`lv_port_pointer()`、`lv_port_pointer_down_point()`、`lv_port_pointer_dragged()`；
  - `lv_port_fs_init()`（把卷以盘符 `A:` 挂给 LVGL）；
  - 以及 LVGL 本身（`lv_*`）——框架与产品直接使用。
- **文件**：`lv_conf.h`（裁剪：`LV_USE_OS=LV_OS_NONE`、RGB565/ARGB8888（`CONFIG_LCD_COLOR_DEPTH`）、刷新周期、字体、
  lodepng + 解码缓存）、`lv_port_display.c`、`lv_port_fs.c`、`lv_port_mem.c`。

#### 3.2 JavaScript（`third_party/os_port/js/`）

- **向下封装**：`js_hal` 表（控制台、睡眠、uptime、Unix 时间、时区、临时内存 —— PC 实现
  `js_hal_pc.c` 只调 `port/wsn_services` 与内核堆）、`fs_*`（加载脚本）、
  LVGL（`js_bindings_lvgl`）、设备层（`js_bindings_audio` → `/vbus/speaker`、
  `js_bindings_video` → `/vbus/video`）。
- **向上提供**：
  - `js_engine_*`（`init/run/parse_function/call_function/request_stop/owner/enter/leave/kick`）
    —— 引擎生命周期与可重入控制；
  - `js_app_*` —— 小程序（脚本）的加载、运行、停止、页面模式；
  - `js_bindings_*` —— 脚本看到的三组对象：
    `os.*`（`uptime` / `sleep` / `engine`，加上 `os.audio`、`os.video` 两个按设备
    挂上的子对象）、`lv.*`（控件与事件，含 `lv.on` / `lv.pointer_x`）、
    `sys.*`（产品注册的值）；`console.log` 是全局对象；
  - `js_background_service_*` —— 隐藏到后台的小程序、帧泵、音频通道仲裁。

#### 3.3 设备文件系统（`port/fs/`）

- **向下封装**：具体后端。PC 上是 `fs_backend_pc.c`，把卷根映射到工作目录下的 `fs_win32/`；
  板上换成 FatFS 等（`CONFIG_FATFS_MODULE`）。
- **向上提供**：`fs_mount()`、`fs_is_mounted()`、`fs_read_file()`、`fs_write_file()`、
  `fs_list()`、`fs_free()`（`port/fs/fs.h`）。

#### 3.4 平台服务（`port/wsn_services.c/.h`）

- **向下封装**：平台层（`port/bsp_*`）与必要的系统调用。
- **向上提供**：`wsn_console_write/flush`、`wsn_get_unix_msec`、`wsn_get_tz_offset_min`、
  `wsn_system_exit` —— 内核、日志、框架都要用到的几个"平台必须回答的问题"。

**约束。** 适配层不认识"手表"，也不认识任何产品语义。

### L4 系统框架（`sys_framework/`）

**是什么。** 与产品无关的 UI 框架 + JS 宿主：主界面链表、一级界面分页器、三个边缘页槽位、
小程序宿主、后台会话与音频仲裁、`sys.*` 宿主对象。

**向下封装。**

- `SYS_HAL`（`sys_os_hal.h` / `sys_os_hal.c`）：框架只依赖 8 个原语 ——
  `now_ms`、`sleep_ms`、`log`、`console_flush`、`unix_ms`、`tz_offset_min`、
  `system_exit`、`task_start`。实现里分别转发 `wsn_get_msec`、`wsn_sleep`、
  `wsn_console_*`、`wsn_get_unix_msec`、`wsn_get_tz_offset_min`、`wsn_system_exit`、
  `wsn_task_create`。
- LVGL：`lv_*` 与 `lv_port_*`（显示/输入/文件系统）。
- JS：`js_engine_*`、`js_app_*`、`js_bindings_*`、`js_background_service_*`。
- 文件系统：`fs_*`（读 `home.cfg`、扫描小程序目录、取图标）。

#### 主界面视图的状态机

主界面只有三种形态，状态保存在 `g_home_view`（`sys_ui.c`），**所有写入都经过
`home_view_set()`**（会打 `[ui] home view A -> B`），`sys_pager.c` 只调用
`home_view_is_js()` / `home_view_request_start()`：

```
IDLE ──物化 C 节点──────────▶ C       （g_home_live 指向那个节点）
IDLE ──启动 JS 主界面脚本────▶ JS
C/JS ──teardown / 选择器打开──▶ IDLE
JS   ──脚本结束──────────────▶ IDLE
```

与状态并列的是**请求位** `g_home_start_req`（进入视野、选择完成、页面收回时置位，
由主循环的 `sys_ui_home_needs_start()` 消费）。它刻意不并进枚举：`HOME_PEND_LAUNCH`
会在 JS 主界面运行期间保留它，二者可以同时为真。

修改这一块时先问两件事：这次变化属于**形态**（改 `g_home_view`）还是**请求**
（置 `g_home_start_req`）？是否在所有出口（脚本自行退出、引擎停止、选择器切换、
应用返回）都回到了 IDLE？

#### 向下的三个接缝（移植一个新产品要实现的全部接口）

框架只通过下面三个头文件碰到底层；`sys_framework/` 里不允许出现其它 `port/`、
`bdd/`、`kernel/` 的头文件（`grep -rn "#include" sys_framework/ | grep -E "port/|bdd/|kernel/"` 应当为空）。

| 接缝 | 头文件 | 框架用到的入口 | 提供什么 |
|---|---|---|---|
| OS 原语 | `sys_os_hal.h` | `now_ms`、`sleep_ms`、`log`、`console_flush`、`unix_ms`、`tz_offset_min`、`system_exit`、`task_start` | 时间、睡眠、控制台、退出、建任务 |
| 显示 / 输入 | `lv_port.h` | `lv_port_set_resolution`、`lv_port_set_title`、`lv_port_display_init`、`lv_port_display_closed`、`lv_port_pointer`、`lv_port_pointer_down_point`、`lv_port_pointer_dragged`、`lv_port_fs_init` | 打开面板与触摸、读指针、挂 `A:` 盘 |
| 文件系统 | `fs.h` | `fs_mount`、`fs_list`、`fs_read`、`fs_is_mounted` | 设备上的文件树 |
| JS 引擎（仅 `CONFIG_JS`） | `js_engine.h` / `js_app.h` / `js_bindings_*.h` | 启动、停止、喂帧，以及 `os.*` / `lv.*` 绑定 | `sys_bindings.c` 是**唯一**直接 `#include "jerryscript.h"` 的框架文件（`sys.*` 对象） |

耦合可以用下面几条 `grep` 直接验收（都应当为空或只剩那一个实现文件）：

```bash
# 1) 框架不直接调内核、不用内核类型（sys_os_hal.c 是唯一的实现文件；
#    注释里提到 wsn_* 不算）
grep -rn "wsn_[a-z_]*(" sys_framework/ | grep -v sys_os_hal.c \
    | grep -vE ":\s*(\*|/\*|//)"
grep -rn "WSN_[A-Z]"    sys_framework/ | grep -v sys_os_hal.c | grep -v WSN_UI_DBG

# 2) 框架不认识任何设备层
grep -rn "bdd_"         sys_framework/

# 3) 框架不知道任何产品符号（产品只从 sys_interface.h 进来）
grep -rn "watch_\|control_center\|deck_apps" sys_framework/
```

当前实测：四条都是 **0**。

显示/输入刻意**不**并进 `sys_os_hal`：前者是 GUI 移植（面板、触摸、LVGL 驱动），
后者是 OS 原语（任务、时钟、日志）。两者可以独立更换 —— 换一块屏不改 HAL，
换一个 OS 不改 LVGL 移植。

**向上提供（给产品）。** 只有一份头文件 —— `sys_framework/sys_interface.h`：

| 分组 | 接口 |
|---|---|
| 1. 启动 | `sys_framework_config_t`、`sys_framework_run()`、`sys_apps_dir()`、`sys_home_cfg()`、`sys_fs_root()` |
| 2. 主界面 | `sys_home_register()`、`sys_home_index_dir()`、`sys_home_first()` |
| 3. 页面槽位 | `sys_page_register()`、`sys_page_set_return()`、`sys_page_return()`、`sys_page_t` 的 `build/on_show/on_hide/tick/refresh`（触摸走控件级回调，见 4.1） |
| 4. 控件工具集 | `sys_ui_panel/label/text/image/button`、`sys_ui_style_panel`、`sys_ui_panel_w/h/radius`、`sys_ui_set_text`、`sys_ui_click_blocked`、`sys_ui_page_visible`、`sys_ui_launch_app`、`sys_ui_open_app_path`、`sys_ui_toast` |
| 5. 小程序 | `sys_apps_scan()`、`sys_apps_logo()`、`sys_apps_run()`、`sys_apps_run_page()`、`sys_apps_page_end()` |
| 6. 会话 | `sys_sessions_count()`、`sys_sessions_at()` |
| 7. 时间 | `sys_time_t`、`sys_time_now()` |
| 8. 脚本值 | 产品注册 `sys.<name>()` 的 getter（`sys_bindings` 侧的注册表） |
| 9. 一级界面 | `sys_deck_register()`、`sys_deck_count/name/key/index/add/…`（设置页用） |

实现模块（都是框架内部接线，不属于产品 API）：

| 文件 | 作用 |
|---|---|
| `sys_framework.c` | 框架任务与主循环（`lv_timer_handler` + 会话 tick + 后台帧泵） |
| `sys_ui.c` | 屏幕、视图状态、手势路由、边缘页策略（谁开 / 谁收）、主界面物化、应用宿主 |
| `sys_home.c` | 主界面链表（内置 C 节点 + JS 主界面索引目录） |
| `sys_deck.c` | 一级界面链表与 `home.cfg` 持久化 |
| `sys_page.c` | 三个边缘页槽位 |
| `sys_input.c` | **触摸归属**：应用优先的优先级状态机（见 4.1），含"滚动容器 vs 框架"的唯一判定点 |
| `sys_pager.c` | **一级界面分页器**：页面、环形槽位、`pager_go()`（唯一的"放回某页"入口）、自己接管的拖动 / 落点（不经过 LVGL 滚动）、预加载、JS 页挂载 |
| `sys_ui_internal.h` | 框架内部接线：两个编译单元之间的共享状态 / 常量 / 接口（不对外） |
| `sys_edge.c` | **边缘页面槽位的几何与滑动**：停靠 / 当前位置 / 目标、动画、跟手（开合策略在 `sys_ui.c`） |
| `sys_overlay.c` | 浮层：Toast 与「结束 / 隐藏后台」对话框 |
| `sys_apps.c` | 小程序扫描、运行、页面模式 |
| `sys_sessions.c` | 后台会话与音频仲裁 |
| `sys_bindings.c` | `sys.*` 对象（产品注册的 getter） |
| `sys_time.c`、`sys_fonts.h`、`fonts/`、`sys_os_hal.*` | 本地时间、CJK 子集字体、HAL |

**约束。** 框架不知道任何具体产品；产品只 include `sys_interface.h`。

### L5 产品 / 演示（`app/`）

- **`app/watch/`** —— 手表产品。`watch.h` 定义面板尺寸（466×466 圆屏）、窗口标题、
  任务名/栈/优先级、存储路径；`watch.c` 填 `sys_framework_config_t`、注册主界面
  （`faces/`）、三个边缘页（`mini_apps.c` / `messages.c` / `control_center.c`）、
  一级页内置应用（`deck_apps.c`）、设置页（`settings.c`）、`sys.*` 数值来源
  （`watch_sensors.c`）。**只 include `sys_interface.h`**（画控件时直接用 `lv_*`）。
- **`app/test/`** —— 内核与外设演示/测试（`test_sleep`、`test_sem`、`lvgl_demo`、
  `js_demo`、`js_ui_demo`、`video_demo`…），它们直接调用内核与设备接口。
- **`app/main.c` / `app/wsn_test.h`** —— 演示选择器：`wsnOS.exe <名字>`（`list` 打印全部）。

**约束。** 产品层不出现任何平台 API。

### L6 设备存储（`fs_win32/`）

不是代码层，而是挂载进模拟器的"设备卷"内容。改动不需要重新编译：

| 路径 | 内容 |
|---|---|
| `fs_win32/apps/` | 通用 JS 演示（`hello.js` 等，`js`/`jsui` 演示用） |
| `fs_win32/watch/apps/` | 手表小程序（music、video、map、douyin、weixin、meituan…） |
| `fs_win32/watch/faces/` | JS 主界面（`main.js` + 资源） |
| `fs_win32/watch/home.cfg` | 用户选中的主界面与一级页面顺序 |

运行时由 `port/fs/fs_backend_pc.c` 把工作目录下的 `fs_win32/` 挂成卷根；LVGL 侧
（`lv_port_fs.c`）看到的盘符是 `A:`。

### 第三方（`third_party/lvgl/`、`third_party/jerryscript/`）

原样 vendored，不属任何一层：只有 L3 的移植层与框架/产品经 `lv_*`、`jerry_*` 使用它们。
源码直接编进同一个二进制（见 `Makefile.mingw`）。

---

## 4. 依赖方向

```
L5 产品 ──► L4 框架 ──► L3 适配层 ──► L2 设备 ──► L1 内核 ──► L0 平台
   │            │            │            │           │          │
   └─ lv_* ─────┴─ lv_*/fs_* ┴─ dev_*/fs_*┴─ wsn_* ───┴─ cpu_* ──┘
```

- 任何一层都**只能向下**调用；反向只有第 6 节那两个钩子。
- `lv_*` 属于"横切"的第三方接口：L3、L4、L5 都可以直接用，但**产品不碰 `lv_port_*`**。
- 平台 API（`<windows.h>`、`waveOut`、寄存器）只出现在 L0、各 `bdd/*_win32.c` 实现，
  以及 `wsn_internal.h` 里选平台的那一小段。
- `sys_framework` 不 include 任何 `app/` 的头；产品不 include 框架内部头
  （`sys_ui_internal.h`、`sys_apps.h`…）。

### 4.1 触摸归属：逐层冒泡

一次触摸从按下的控件开始，**沿父链一层一层往外交**：`最里层控件 → 父控件 →
…… → 页面 → 系统框架`（`sys_ui.c` 的 `touch_report()`）。每一层返回非零就把
这次触摸交给下一层，返回 0 就当场截住。各层的顺序见下表：

| 顺序 | 谁 | 什么时候 |
|---|---|---|
| 1 | **控件层**（里层先） | 控件注册了触摸回调（C：`sys_ui_on_touch()`；脚本：`lv.on(h, "press"\|"move"\|"release", fn)`） |
| 2 | **滚动容器** | 按下的地方有一个还能朝这个方向滚的列表：拖动归它（滚到头就归框架 —— 下拉收起面板就是这样） |
| 3 | **系统框架** | 以上都没有：翻一级页面、拉 / 收边缘页面、长按、轻点 |

优先级 2（滚动容器）只有**一个**判定点（`sys_input_set_scroll_cb()` 装进去的
`scroll_owns_drag()`）：容器是按下那一刻沿按下点往上找到的，不依赖 LVGL
"已经滚起来"才算数 —— 框架的轮询比 LVGL 记下滚动对象早一帧，用后者会在
起手那几个像素里把列表的拖动抢走。分页器不在内，它归框架。

这条判定有两个容易踩空的地方，都在 `sys_input.c` 里：

- 找到的容器必须**真的能滚**（内容超出它自己的大小）。只看
  `LV_OBJ_FLAG_SCROLLABLE` 不行：LVGL 给每个 `lv_obj` 都带这个标记，列表里
  的一行、设置页的一张卡片都会被选中，它们一像素也滚不动，框架于是以为
  拖动归自己 —— 列表在滚，整页也在跟着走。
- 答案在手指动够 8 px 时算一次，之后**同一个主导方向**上不再变（横 / 竖换
  了才重新判）。每帧重算的话，列表滚到头的那一帧（哪怕只是弹性越界的
  `top = -1`）就把手势中途交给了框架：用户下拉通知列表、刚到顶，页面就被
  拽下去收掉了。手势归谁不能在一根手指中间换主人。

应用用**返回值**表态（几个入口同一条协议）：

- C 控件：`sys_ui_on_touch(obj, fn)`，返回**非零 = 交给外层**，0 = 已消费；
- 脚本控件：`lv.on(h, "press"|"move"|"release", fn)` 的回调**必须**返回 `true` = 交给外层、`false` = 已消费；不返回按 `false` 处理并打印提醒（硬性规范，见 SYS_FRAMEWORK.md）。

页面 / 控件只有在**当前显示**时才会被问到 —— 后台
应用的屏幕不是活动屏幕，它的控件根本不在命中链上。

---

## 5. 启动顺序

```
main()                       app/main.c：按 argv[1] 选演示
 ├─ bsp_init()               L0：时钟基准、定时器精度、平台初始化
 ├─ wsn_os_init()            L1：建内核对象；→ port_bdd_init() 注册本板设备；
 │                                → fs / 定时器 / 中断 / monitor 任务
 ├─ demo()                   选中的演示 / 产品：
 │                             watch 走 wsn_watch_test() → 注册主界面、页面、sys.* 值，
 │                             然后 sys_framework_run()
 └─ wsn_os_start()           L1：开始调度
```

`sys_framework_run()` 用 `SYS_HAL->task_start()` 起框架任务；框架任务里依次
`lv_port_display_init()` → `sys_ui_init()`（建屏幕、分页器、边缘页）→ 主循环
（`lv_timer_handler()` + `sys_sessions_tick()` + `js_bg_pump()`）。

---

## 6. 唯一的两处"向上回调"

1. `wsn_os_init()` → `port_bdd_init()`：内核在初始化末尾请板级代码登记设备
   （`port/wsn_port.c`，Windows 上调用 `bdd_lcd_register()` 等五个注册函数）。
2. `wsn_tick_hook()` / `wsn_idle_task_hook()`：内核每次 tick、空闲任务每轮调用一次，
   由平台层实现（模拟器上用来泵消息、投递 tick）。

除此之外的所有调用都是自上而下。

---

## 7. 配置与开关

| 位置 | 开关 | 影响 |
|---|---|---|
| `kernel/inc/wsn_config.h` | `CONFIG_ROUND_ROBIN`、`CONFIG_SEMAPHORE`、`CONFIG_MSG_QUEUE`、`CONFIG_MUTEX`、`CONFIG_EVENT_FLAGS`、`CONFIG_ASYNC_SIGNAL`、`CONFIG_TIMER`、`CONFIG_IRQ_PATTERN`、`CONFIG_BDD_PATTERN`、`CONFIG_MEM_MANAGE`、`CONFIG_CIRCLE_QUEUE` | 内核各功能模块是否编入 |
| 同上 | `CONFIG_LVGL`、`CONFIG_JS`、`CONFIG_FS` | 上层各层是否编入 |
| 同上 | `CONFIG_GIF` | GIF 动画：LVGL 的 `lv_gif` + AnimatedGIF 解码器，以及 `sys_ui_gif()`（C）/ `lv.gif()`、`lv.set_gif()`（脚本）。关掉时 C 侧是返回 NULL 的空壳、脚本侧这两个函数不存在；`CONFIG_LVGL=0` 时恒为 0 |
| 同上 | `CONFIG_TASK_MONITOR`、`CONFIG_MONITOR_INTERVAL_MS` | 运行时监控任务 |
| `third_party/os_port/lvgl/lv_conf.h` | `LV_USE_OS=LV_OS_NONE`、颜色格式、刷新周期、字体、lodepng 与解码缓存、`LV_USE_GIF`（跟随 `CONFIG_GIF`） | LVGL 裁剪 |
| `Makefile.mingw` | `LVGL=0/1` | LVGL 与框架（L4）整体不编 |
| `Makefile.mingw` | `JS=0/1` | **只影响 JS 那一半**：JerryScript、`sys_apps`/`sys_sessions`/`sys_bindings`、JS 主界面与 JS 一级页。框架、C 内置主界面、C 页面、边缘页照常工作（`JS=0` 的 `watch` 日志会写 `C apps only`） |
| `Makefile.mingw` | `GIF=0/1` | 只影响 `CONFIG_GIF`；`LVGL=0` 时强制按 0 构建 |

---

## 8. 换一块板子要改哪里

| 想换的东西 | 改这些文件 | 不必动的地方 |
|---|---|---|
| 换平台（Windows → MCU/Linux） | `port/bsp_*/`：`cpu.h` + `cpu_init.c`（上下文切换、临界区、tick 源、`bsp_init`） | 内核、框架、产品 |
| 板上的外设（屏、触摸、喇叭、摄像头、传感器） | `bdd/bdd_*/` 下的设备实现 + `port/wsn_port.c` 的 `port_bdd_init()` | 适配层、框架、产品 |
| 文件系统后端 | `port/fs/fs_backend_*.c`（FatFS 等） | `fs_*` 的调用方 |
| 产品形态（方屏、别的尺寸、别的路径） | `app/<product>/` 的配置头 + 注册代码；必要时新增 `faces/`、页面 | 内核、设备、框架 |
| 只装应用 / 换主界面 / 换素材 | `fs_win32/`（或板上的卷）里的文件 | **全部代码** |

---

## 9. 相关文档

| 文档 | 内容 |
|---|---|
| [README_WIN.md](README_WIN.md) | Windows 版使用、demo 列表、日志窗口、运行时监控 |
| [BUILDING.md](BUILDING.md)、[SETUP_LINUX.md](SETUP_LINUX.md) | 两种模拟器的构建 |
| [SYS_FRAMEWORK.md](SYS_FRAMEWORK.md) | 框架（L4）的完整说明：手势、页面、会话、落点规则 |
| [LVGL_PORT.md](LVGL_PORT.md) | LVGL 移植层（L3.1） |
| [JS_PORT.md](JS_PORT.md) | JS 引擎移植与 `os.*` / `lv.*` / `sys.*` 绑定（L3.2） |
| [BDD_LCD.md](BDD_LCD.md)、[BDD_SPEAKER.md](BDD_SPEAKER.md)、[BDD_VIDEO.md](BDD_VIDEO.md) | 设备层（L2）各设备的契约 |
| [TEST_PLAN.md](TEST_PLAN.md) | 回归测试清单 |
