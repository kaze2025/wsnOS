# LVGL (LittlevGL) 移植说明

本仓库内置 **LVGL v9.6.0**，并按 wsnOS 的分层规则接入：

- **LVGL 本身只调用 wsnOS 通用接口**，不直接使用 Win32 / 硬件 / 编译器模拟层：
  - 时间：`lv_tick_set_cb()` → `wsn_get_msec()`，`lv_delay_set_cb()` → `wsn_sleep()`
  - 内存：`LV_STDLIB_CUSTOM` → `wsn_mem_alloc()` / `wsn_mem_free()`
  - 显示/输入：BDD 设备 `/vbus/lcd`（帧缓冲在屏幕的 PSRAM 里 + flush）
    和 `/vbus/touch`（指针 / 键盘事件）
  - 任务：LVGL 主循环跑在 wsnOS 任务里
- **平台实现全部在 BDD**：PC 模拟器用 `bdd/bdd_lcd/`（GDI + DIB 窗口 +
  模拟 PSRAM + 消息泵任务）和 `bdd/bdd_touch/`（窗口消息 → 输入事件），
  都不启动任何原生线程；MCU 只需提供同样的两个设备
- 编译开关可以整体关闭 LVGL，不影响内核和其它 demo

---

## 1. 快速开始

```bash
# Windows 版（在 Linux 上交叉编译，或在 MSYS2/WinLibs 里本机编译）
make -f Makefile.mingw            # 默认 LVGL=1
# 产物：output/wsnOS.exe

# Windows 上运行
output\wsnOS.exe lvgl
# 或双击 / 运行 test_windows.bat 后手动执行：
#   wsnOS.exe lvgl
```

不想要图形 demo、想恢复原来的精简构建：

```bash
make -f Makefile.mingw LVGL=0
```

运行效果（800x480，界面由 `app/test/lvgl_demo.c` 构建）：

![wsnOS + LVGL 9.6 demo](lvgl_demo.png)

关闭窗口即退出 `wsnOS.exe`；鼠标点击按钮、拖动滑条均可交互。

Linux 原生 `make` 默认 **不启用** LVGL（默认没有 Linux 的
`/vbus/lcd`、`/vbus/touch` 驱动），内核和其它 demo 不受影响。要启用只需在
Linux 侧提供这两个 BDD 设备（SDL/X11/fbdev 均可），
`third_party/os_port/lvgl/lv_port_display.c` 不需要改动。

---

## 2. 开关

| 位置 | 默认值 | 作用 |
|---|---|---|
| `Makefile.mingw` 的 `LVGL` 变量 | `1` | 决定是否编译 LVGL 源码、端口层和 `lvgl` demo |
| `kernel/inc/wsn_config.h` 的 `CONFIG_LVGL` | Windows 模拟默认 `1`，其它平台 `0` | 源码级开关：`app/test/lvgl_demo.c`、`main.c` 的 demo 表、`lv_port_display.c` 都用它包住 |

命令行优先级最高：

```bash
make -f Makefile.mingw LVGL=1     # 打开
make -f Makefile.mingw LVGL=0     # 关闭
```

> 注意：`LVGL=0` 时 `CONFIG_LVGL` 会被强制定义为 0，与 `wsn_config.h`
> 里的默认值无关。两者保持一致即可。

`Makefile.mingw` 用配置戳记录上一次的 `LVGL` 取值，切换 `1` / `0` 时会自动
重建所有受 `CONFIG_LVGL` 影响的目标文件，不需要手动 `clean`。

---

## 3. 代码结构

```
third_party/lvgl/          LVGL v9.6.0 官方源码（src/ + include/ + 许可证，一处本地修正见下）
  src/                     核心、控件、绘制（官方 drivers/windows 不参与编译）
  include/                 公共头文件

third_party/os_port/       第三方库的 wsnOS 适配层（与硬件无关，见其 README.md）
  lvgl/
    lv_conf.h              LVGL 配置（自定义内存、RGB565/ARGB8888、LV_OS_NONE、字体、日志）
    lv_port.h              端口层 API（含 lv_port_display_closed()）
    lv_port_display.c      LVGL ↔ wsnOS：tick/延时/内存/显示/输入全部转接到 wsnOS
    lv_port_mem.c          LVGL 分配器 → wsn_mem_alloc / wsn_mem_free

bdd/bdd_lcd/       /vbus/lcd：窗口 + DIB + 模拟 PSRAM 帧缓冲 + 消息泵任务
  bdd_lcd.h/.c
bdd/bdd_touch/     /vbus/touch：窗口消息 → 指针/键盘事件队列
  bdd_touch.h/.c

port/wsn_services.h        wsnOS 通用系统服务（控制台、墙钟、时区、进程退出）

port/bsp_win32/            平台适配（只有这里允许 Win32 API）
  win_services.c           wsn_console_* / wsn_get_unix_msec / wsn_system_exit 等

app/test/lvgl_demo.c            UI + 两个 wsnOS 任务（GUI 任务 + 模拟传感器任务）
```

构建时额外加入的源文件：

- `third_party/lvgl/src/**/*.c`
- `third_party/os_port/lvgl/lv_port_display.c`
- `third_party/os_port/lvgl/lv_port_mem.c`
- `port/wsn_services.c`（通用默认实现，BSP 用强符号覆盖）
- `bdd/bdd_lcd/*.c`、`bdd/bdd_touch/*.c`
- `port/bsp_win32/win_services.c`

链接库：`gdi32`、`user32`（`/vbus/lcd` 的窗口与 DIB）、`winmm`（原有）。
`bdd_lcd.c` / `bdd_touch.c` / `win_services.c` 是 LVGL 侧
唯一会碰到 Win32 的地方。设备模型、ioctl 和 PSRAM 模拟见
[BDD_LCD.md](BDD_LCD.md)。

**对 LVGL 源码的本地修正**（`third_party/lvgl` 里唯一的一处）：

- `src/widgets/canvas/lv_canvas.c` 的 `lv_canvas_destructor()`：原来调用
  `lv_image_cache_drop(&canvas->draw_buf)`，传的是指针字段的地址，图像缓存会
  把它当图像源去读首字节，于是每次删除画布都打一条
  `lv_image_src_get_type: image src ... invalid magic` 日志，真正的缓存项却
  没被清掉。改成 `lv_image_cache_drop(canvas->draw_buf)`。

---

## 4. 运行模型

```
                 wsnOS 调度器（Windows 上用 Fiber 实现）
 ┌──────────────────────────────────────────────────────────┐
 │  lvgl_task (prio 6)                                      │
 │    lv_init()                                             │
 │    lv_port_display_init()                                │
 │        bdd_lcd_open("/vbus/lcd") + INIT（建窗口 + PSRAM）  │
 │        bdd_touch_open("/vbus/touch")                     │
 │    build_ui()                                            │
 │    while (1) {                                           │
 │        wait = lv_timer_handler();   // 渲染 + 定时器       │
 │        wsn_sleep(MSEC2TICKS(wait)); // 让出 CPU           │
 │    }                                                     │
 ├──────────────────────────────────────────────────────────┤
 │  sensor_task (prio 4)                                    │
 │    每 120 ms 更新 g_sensor_value，然后 wsn_sleep()        │
 ├──────────────────────────────────────────────────────────┤
 │  lcd_pump (prio 2, 由 /vbus/lcd 驱动创建)                 │
 │    PeekMessage / TranslateMessage / DispatchMessage      │
 │    WndProc → bdd_touch_feed_*()                  │
 │    wsn_sleep(5 ms)                                       │
 └──────────────────────────────────────────────────────────┘
```

关键点：

1. **所有 LVGL API 都在 `lvgl_task` 里调用**。`sensor_task` 只写一个
   `volatile` 整数，由 `lv_timer_handler()` 驱动的 LVGL timer 读取，
   因此不存在并发访问 LVGL 对象的问题——`LV_USE_OS` 是 `LV_OS_NONE`，
   LVGL 内部锁全部编译成空操作。
2. 窗口和消息泵是 `/vbus/lcd` 驱动里的 `lcd_pump` 这个 **wsnOS 任务**：
   `WndProc` 只把鼠标/键盘消息交给 `/vbus/touch`
   （`bdd_touch_feed_*()`，相当于触摸控制器中断），`lvgl_task` 里的
   indev read_cb 再用 `bdd_touch_read()` 取出来交给 LVGL，UI 逻辑永远跑在
   GUI 任务里。整个 GUI 链路没有原生线程。
3. **tick / 延时 / 内存全部是 wsnOS 接口**：
   `lv_tick_set_cb()` → `wsn_get_msec()`；
   `lv_delay_set_cb()` → `wsn_sleep()`；
   `LV_USE_STDLIB_MALLOC = LV_STDLIB_CUSTOM` → `third_party/os_port/lvgl/lv_port_mem.c`
   → `wsn_mem_alloc()` / `wsn_mem_free()`。
4. `lv_timer_handler()` 的返回值是"距离下一个 LVGL timer 还有多少 ms"，
   代码把它限制在 2~10 ms 后再 `wsn_sleep()`，既保持响应又不会空转。
5. 关闭窗口（`WM_DESTROY`）后 `/vbus/lcd` 置位关闭标志（`BDD_LCD_IOCTL_CLOSED`），
   `bdd_lcd_closed()` 返回 1；demo 轮询 `lv_port_display_closed()` 后经
   `wsn_system_exit()` 退出进程。
6. 拖动标题栏由驱动手工实现（`WM_NCLBUTTONDOWN` + `SetCapture`），
   避免 `DefWindowProc` 的模态移动循环卡住整个 Fiber 调度器。

---

## 5. 界面与配置

- 分辨率：默认 `LV_PORT_DEF_HOR_RES` / `LV_PORT_DEF_VER_RES`（800x480），
  应用可以用 `lv_port_set_resolution()` 覆盖（手表是 466x466）。
  `lv_port_display_init()` 把它作为 `bdd_lcd_init(width, height, 0, title)`
  的参数；窗口标题用 `lv_port_set_title()` 设置。窗口客户区固定大小
  （驱动去掉 `WS_THICKFRAME`），运行时不能改。
- 颜色格式：由 `kernel/inc/wsn_config.h` 的 `CONFIG_LCD_COLOR_DEPTH` 选择，
  默认 **16 = RGB565**（2 字节/像素，无逐像素 alpha；UI 半透明仍在写入
  帧缓冲前由 LVGL 混合），`32 = ARGB8888`（`B,G,R,A`，带 alpha）。
  `lv_conf.h` 的 `LV_COLOR_FORMAT_DEFAULT`、`lv_port_display.c` 的 display
  format、绘制缓冲大小，以及 `bdd_lcd` 的 stride/帧缓冲大小都从同一个宏
  推导；`make -f Makefile.mingw LCD_DEPTH=32` 可覆盖。flush 时按行拷贝
  `w * BPP` 字节。
- 帧缓冲在屏幕的 **模拟 PSRAM** 里（`bdd/bdd_lcd/`，默认 4 MB；
  466x466 在 RGB565 下占 424 KB、ARGB8888 下占 848 KB；800x480 约
  750/1500 KB），不在内核堆里。
- 绘制缓冲：`LV_PORT_BUF_LINES`（默认 24 行）的局部刷新缓冲。
  466x24 在 RGB565 下是 21 KB，ARGB8888 下是 43 KB。
  先 `bdd_lcd_psram_alloc()` 从屏幕 PSRAM 里拿（和板子上 LVGL 的渲染缓冲
  位置一致），PSRAM 放不下时才退回 `lv_malloc()`（内核堆）。日志里会打印
  是走哪条路：
  ```
  [lvgl] draw buffer 21 KB in panel PSRAM (offset 0x6A0C0)   # RGB565
  [lvgl] draw buffer 43 KB in panel PSRAM (offset 0xD4140)   # ARGB8888
  ```
- 呈现一次一帧（防撕裂）：`flush_cb()` 只把每个刷新区域按行拷进帧缓冲，
  同时把区域并进脏矩形；等 LVGL 走完整个刷新周期
  （`LV_EVENT_REFR_READY`）才调一次 `bdd_lcd_flush()`。驱动此时才把该矩形
  **从 PSRAM 拷到面板表面**再 `BitBlt`——这段拷贝就是板子上真实的
  PSRAM 带宽开销，`bdd_lcd_info()` 里有累计字节数。
  如果每块区域都立刻刷窗口，滚动一屏时窗口里会看到上半帧是新位置、
  下半帧还是旧位置——就是“撕裂”。
- 内存：`LV_USE_STDLIB_MALLOC = LV_STDLIB_CUSTOM`，由 `lv_port_mem.c`
  转接到 `wsn_mem_alloc()` / `wsn_mem_free()`，与 LVGL 固定内存池、
  libc `malloc` 都无关；池大小是 `kernel/inc/wsn_config.h` 的
  `CONFIG_MEM_SIZE`（PC 模拟 8 MB，裸机仍为 10 KB）。LVGL、JS HAL、
  FS 后端共用这一个池。帧缓冲和绘制缓冲不占这个池（见上两条）。
- 调试内存：需要分配统计时可调用 `lv_mem_monitor()`，`lv_port_mem.c`
  会报告池总量、LVGL 已用/峰值。
- 字体：默认 Montserrat 14；额外启用了 20 / 28 用于标题。
- 日志：`LV_USE_LOG=1`、`LV_LOG_LEVEL_WARN`，输出到 stdout，便于从
  `test_logs` 或控制台排查。

修改 `lv_conf.h` 后需要重新编译所有 LVGL 目标文件：

```bash
make -f Makefile.mingw clean
make -f Makefile.mingw
```

---

## 6. 新增自己的页面

在 `app/test/lvgl_demo.c` 的 `build_ui()` 里创建控件即可。可参考的 LVGL v9 API：

```c
lv_obj_t *btn = lv_button_create(lv_screen_active());
lv_obj_t *lbl = lv_label_create(btn);
lv_label_set_text(lbl, "Hello");
lv_obj_add_event_cb(btn, my_event_cb, LV_EVENT_CLICKED, NULL);
```

如果界面需要和别的 RTOS 任务交换数据，推荐两种方式：

1. 像 demo 一样用 `volatile` 简单变量 + LVGL timer 轮询；
2. 用 `wsn_msg_queue` / `wsn_sem` 传递数据，在 `lvgl_task` 里取出后
   再调用 LVGL API（不要在别的任务里直接操作控件）。

---

## 7. 更新 LVGL 版本

1. 下载新版 LVGL 发布包；
2. 用新包的 `src/`、`include/`、`lvgl.h`、`lvgl_private.h`、`LICENCE.txt`
   替换 `third_party/lvgl/` 下对应内容；
3. 对照新版 `lv_conf_template.h` 检查 `third_party/os_port/lvgl/lv_conf.h` 中是否有
   配置项改名（本移植只覆盖了少量选项，其余走默认值）；
4. 本移植不用 LVGL 的官方 Win32 驱动，升级时只需保证 `lv_tick_set_cb()`、
   `lv_delay_set_cb()`、`lv_display_create()` 和 `LV_STDLIB_CUSTOM` 的
   hook 签名不变（否则按编译错误调整 `lv_port_display.c` / `lv_port_mem.c`）；
   `bdd_lcd_*()` / `bdd_touch_*()` 接口与 LVGL 版本无关，一般不用动。
5. `make -f Makefile.mingw clean && make -f Makefile.mingw`。

---

## 8. 常见问题

| 现象 | 原因 / 处理 |
|---|---|
| 编译报 `WM_DPICHANGED` / `HTOUCHINPUT` 未定义 | `_WIN32_WINNT` 太低；本 Makefile 已设为 `0x0A00`（Windows 10） |
| 运行后窗口一闪而过 | 检查 `main.c` 的 demo 表是否包含 `lvgl`，以及 `CONFIG_LVGL=1` |
| `lvgl` demo 没有输出 | 窗口和消息泵都是 wsnOS 任务，控制台只打印启动日志；看到窗口即成功 |
| 界面模糊 / 太小 | 驱动在 `INIT` 里调用 `SetProcessDPIAware()` 保持 1:1 像素；分辨率用 `lv_port_set_resolution()` 或 `LV_PORT_DEF_HOR_RES` / `LV_PORT_DEF_VER_RES` 调整 |
| 拖动标题栏时界面卡住 | 不应发生：驱动手写拖拽以避免模态循环；若出现说明用了 `DefWindowProc` 的默认拖拽 |
| 分配失败 / 界面元素消失 | 内核堆只有 `CONFIG_MEM_SIZE`（PC 8 MB）；调大 `wsn_config.h` 即可 |
| 想彻底去掉 LVGL | `make -f Makefile.mingw LVGL=0` 并清理 `output/list/` |
| Linux 下想用 LVGL | LVGL 接入层不变，只需在 Linux 侧提供 `/vbus/lcd`、`/vbus/touch` 两个 BDD 设备（SDL/X11/fbdev 均可），然后打开 `CONFIG_LVGL` |

---

## 9. 许可证

LVGL 采用 MIT 许可证，见 `third_party/lvgl/LICENCE.txt`。
本仓库对 LVGL 源码未做修改，仅新增端口层和配置。
