# wsnOS 编译 / 测试 完整指南

收到 `wsnOS-src.tar.gz` 或 `wsnOS-src.zip` 后照此操作。本文档覆盖：
- 编译环境依赖（最小化）
- Linux 原生编译（`make`）
- Linux 上交叉编译 Windows 版（`make -f Makefile.mingw`）
- Windows 端原生编译（MSYS2，备选）
- 测试方法（Linux + Windows）
- 常见问题

---

## 1. 项目是什么

wsnOS 是个小型协作式 / 抢占式 RTOS。本仓库提供两种"emulate"目标平台（不烧到嵌入式硬件，跑在 PC 上当 demo 学习用）：

| 目标 | 入口 | 产物 |
|---|---|---|
| **Linux x86-64** | `make` | `output/wsnOS`（ELF 64-bit） |
| **Windows x86-64** | `make -f Makefile.mingw` | `output/wsnOS.exe`（PE32+） |

两份编译入口**互不干扰**，源码 99% 共享，差异在 `port/bsp_linux/`（Linux 用 ucontext + SIGALRM）和 `port/bsp_win32/`（Windows 用 Fibers + TimerQueue）。

### 1.1 双工具链隔离

| 编译目标 | 调用的 gcc | 来源 |
|---|---|---|
| Linux 版 (`make`) | 系统 `/usr/bin/gcc` | apt install build-essential |
| Windows 版 (`make -f Makefile.mingw`) | `$HOME/claude-tools/mingw-w64/usr/bin/x86_64-w64-mingw32-gcc`（默认，可改） | apt install gcc-mingw-w64-x86-64，或 portable 解压 |

**核心保证**：
- `Makefile.mingw` 内部**绝对路径**调 mingw gcc，**不修改 PATH 环境变量**
- 两份 makefile 完全平行不互相调用
- 删除 mingw 工具链目录后只 Windows 编不了，**Linux 编不受任何影响**
- 不写 `~/.bashrc` 不动系统配置 不需要 sudo

### 1.2 源码宏隔离

跨平台代码用以下宏区分：

| 宏 | 来源 | 用途 |
|---|---|---|
| `_WIN32` | MinGW-w64 / MSVC **编译器自动定义** | 选择 `<windows.h>` vs POSIX 头 |
| `WSN_PLATFORM_WINDOWS` | `port/wsn_platform.h` 显式定义 | 业务代码用，意图清晰 |
| `WSN_PLATFORM_LINUX` | 同上 | 业务代码用 |
| `GCC_EMULATE` | `kernel/inc/wsn_config.h` (=1) | "在 PC 上跑而非裸机" |

物理隔离：

| 目录 | Linux 编 | Windows 编 |
|---|---|---|
| `port/bsp_linux/` | ✓ 编 | ✗ 不编 |
| `port/bsp_win32/` | ✗ 不编 | ✓ 编 |
| `port/bsp_stm32/` | ✗（裸机用，PC 不编） | ✗ |
| `kernel/`、`bdd/`、`app/` | ✓ 共享 | ✓ 共享 |

详细参见 `port/wsn_platform.h`。

---

## 2. 解压源码包

```bash
tar -xzf wsnOS-src.tar.gz
# 或者
unzip wsnOS-src.zip

cd wsnOS-src/
ls
# app/  bdd/  docs/  kernel/  Makefile.mingw  makefile  port/  README.md  si_proj/  test_windows.bat
```

---

## 3. Linux 编译 + 跑 Linux 版

### 3.1 依赖

| 包 | Ubuntu/Debian 命令 | 说明 |
|---|---|---|
| GCC | `sudo apt install build-essential` | 任意现代版本，4.8+ 都行 |
| GNU make | 同上（build-essential 自带） | - |
| glibc | 系统默认 | 提供 ucontext / setitimer |

### 3.2 编译

```bash
make
```

（`output/` 和 `output/list/` 由 `dirs` 目标自动创建，全新检出也能直接编。）

产物：`output/wsnOS`（~80 KB ELF 64-bit）

### 3.3 跑

```bash
# 默认跑 sleep demo
./output/wsnOS

# 显式选 demo
./output/wsnOS sleep
./output/wsnOS sem
./output/wsnOS list           # 列出全部 demo 名

# 注意：因 stdout 缓冲，建议加 stdbuf 看实时输出
stdbuf -o0 ./output/wsnOS sleep | head -30
```

可用 demo：`sleep / slice / sem / eflags / signal / mqueue / mutex / timer / cqueue / mem / fs`

按 Ctrl+C 退出。一次跑完全部（每个 4 s，打印退出码和日志尾巴）：

```bash
bash tools/scripts/run_linux_demos.sh
```

这些 demo 都是无限循环，**退出码 124（timeout 结束）是正常的**；出现 139
才是段错误。当前 Linux 移植（ucontext + SIGALRM）下这 11 个 demo 全部通过。

### 3.4 清理

```bash
make clean   # 移除 output/list/*.o + output/wsnOS
```

---

## 4. Linux 上交叉编译 Windows 版（推荐）

### 4.1 依赖

#### 方法 A：一键脚本（推荐，无需 sudo）

```bash
bash tools/scripts/setup_mingw_linux.sh        # 默认装到 $HOME/wsnOS-mingw/
```

`Makefile.mingw` 会自动找到。完整说明见 [SETUP_LINUX.md](SETUP_LINUX.md)。

#### 方法 B：系统 apt（需要 sudo）

| 包 | Ubuntu/Debian 命令 | 说明 |
|---|---|---|
| MinGW-w64 GCC | `sudo apt install gcc-mingw-w64-x86-64` | 提供 `x86_64-w64-mingw32-gcc` |
| zip | `sudo apt install zip` | Makefile.mingw 打 zip 用 |
| tar | 系统默认 | 打 tar.gz 用 |
| git | `sudo apt install git` | `make srcpkg` 用 |

#### 方法 C：portable 工具链

下载 winlibs / mingw-w64 官方 portable 包，解压到任意目录，指定 `MINGW_BIN`：

```bash
make -f Makefile.mingw MINGW_BIN=/path/to/portable/mingw/bin
```

下载地址 + 各方案详细对比见 [SETUP_LINUX.md §7](SETUP_LINUX.md#7-手动方案-bportable-winlibs-工具链任意-linux-发行版)。

#### Makefile 自动搜索顺序

`Makefile.mingw` 找 mingw gcc 的顺序：

1. `MINGW_BIN=...` 命令行覆盖
2. `./toolchain/mingw-w64/usr/bin/`（in-tree）
3. `$HOME/wsnOS-mingw/usr/bin/`（脚本默认）
4. `$HOME/claude-tools/mingw-w64/usr/bin/`（legacy 兼容）
5. `/usr/bin/`（系统 apt 装的）

### 4.2 编译

```bash
make -f Makefile.mingw
```

产物：
- `output/wsnOS.exe`（含 LVGL + JerryScript 时约 12 MB，带调试符号；`JS=0` 时约 7 MB，`LVGL=0 JS=1` 时约 5.5 MB。PE32+ x86-64 console）
- `tools/dist/wsnOS-windows.zip`（**自动打包** exe + 测试脚本 + 文档）
- `tools/dist/wsnOS-windows.tar.gz`

`tools/dist/wsnOS-windows.zip` 解压后含：
```
wsnOS.exe
test_windows.bat
README_WIN.md
LVGL_PORT.md
lvgl_demo.png
jsui_demo.png
JS_PORT.md
TEST_PLAN.md
LINUX_BUG_FIX.md
fs_win32/
  apps/
    js_demo.js        # wsnOS.exe js
    ui.js             # wsnOS.exe jsui
    hello.js          # wsnOS.exe js apps/hello.js
```

顶层文件是平铺的，只有 `fs_win32/apps/` 保留目录结构——它就是模拟的
设备存储，程序从那里加载 JavaScript 应用。

`zip` 不是必须的：系统没有 `zip` 命令时，默认构建会打印一条警告并跳过 zip，
仍会生成 `tar.gz`（Windows 10/11 自带 `tar` 可直接解压）。

把 zip 拷到 Windows 机器解压即可使用。默认包含 LVGL 图形 demo 和 JS 引擎：

```bat
output\wsnOS.exe lvgl
output\wsnOS.exe fs
output\wsnOS.exe js
output\wsnOS.exe js apps/hello.js
```

只想编原来的命令行版本（不含 LVGL / 不含 JS，体积更小、编译更快）：

```bash
make -f Makefile.mingw LVGL=0
```

只要框架、不要 JS（手表只跑 C 内置主界面 / C 应用）：

```bash
make -f Makefile.mingw JS=0      # 系统框架照常，小程序与 JS 主界面不编
```

不要 GIF 动画（镜像小一点；`lv.gif()` / `sys_ui_gif()` 一起消失）：

```bash
make -f Makefile.mingw GIF=0     # 依赖 LVGL；LVGL=0 时自动按 GIF=0 编
```

LCD 像素格式（帧缓冲 / LVGL 绘制格式）：

```bash
make -f Makefile.mingw                  # 默认 LCD_DEPTH=16：RGB565，内存/带宽减半
make -f Makefile.mingw LCD_DEPTH=32     # ARGB8888，帧缓冲带逐像素 alpha
```

`LVGL= / JS= / GIF= / LCD_DEPTH=` 会改变 `CONFIG_*` 并编入每个目标文件。
Makefile 用 `output/list/.config-lvgl-<lvgl>-js-<js>-lcd-<depth>` 标记这些
组合：切换时旧标记被删除，所有目标文件自动重建，不再需要手工
`rm -rf output/list`。只有改编译器/工具链或手工改 CFLAGS 时才需要清理。

JerryScript 的详细说明（HAL、MCU 移植、看门狗、脚本 API）见
[JS_PORT.md](JS_PORT.md)；LVGL 见 [LVGL_PORT.md](LVGL_PORT.md)。

### 4.2.1 自检

```bash
make -f Makefile.mingw test     # 编出 exe 并跑 output/wsnOS.exe selftest
```

纯算术自检（环形槽位、松手落点），不开窗口、不建任务；失败返回码 1。

### 4.3 其他 target

```bash
make -f Makefile.mingw exe       # 只编 exe 不打包
make -f Makefile.mingw zip       # 只打 zip
make -f Makefile.mingw tar       # 只打 tar.gz
make -f Makefile.mingw srcpkg    # 打源码包 tools/dist/wsnOS-src.{tar.gz,zip}
make -f Makefile.mingw clean     # 清 output/list/ + .exe + 各打包产物
```

---

## 5. Windows 端原生编译（MSYS2，备选）

如果你只有 Windows 机器，可以装 MSYS2 编：

### 5.1 装 MSYS2

下载 https://www.msys2.org/ → 安装到默认路径 `C:\msys64\`。

启动 **MSYS2 MinGW 64-bit** shell（不是 MSYS shell，区别在 PATH）：

```bash
pacman -Syu                                       # 更新 pacman
pacman -S mingw-w64-x86_64-gcc make zip git       # 装编译工具
```

### 5.2 编译

```bash
cd /c/Users/You/Desktop/wsnOS-src
make -f Makefile.mingw MINGW_BIN=/mingw64/bin
```

`MINGW_BIN=/mingw64/bin` 覆盖默认 Linux 路径（WinLibs 等原生工具链同理，
指向含 `gcc.exe` 的目录即可）。

产物相同：`output/wsnOS.exe` + `tools/dist/wsnOS-windows.zip`。

LVGL 图形 demo 默认启用，运行：

```bat
output\wsnOS.exe lvgl
```

关闭：`make -f Makefile.mingw MINGW_BIN=/mingw64/bin LVGL=0`。
详见 [LVGL_PORT.md](LVGL_PORT.md)。

---

## 6. 测试方法

### 6.1 Linux 端

直接跑各 demo 看输出：

```bash
stdbuf -o0 ./output/wsnOS sleep | head -30
stdbuf -o0 ./output/wsnOS sem | head -30
# ...
```

预期看到任务调度、唤醒、同步原语等输出。详细预期参见 [TEST_PLAN.md](TEST_PLAN.md) 各 demo 的"预期关键字"列。

### 6.2 Windows 端（自动化测试套件）

把 `tools/dist/wsnOS-windows.zip` 拷到 Windows 机器，解压到任意目录，双击 `test_windows.bat`。

脚本会：
1. 顺序跑 10 个 demo，每个 6 秒后 taskkill 强杀
2. 每个 demo 跑到一半时**自动用 PowerShell 采集**：CPU% / RAM / 线程数 / 句柄数 → 写到 `test_logs/<demo>.metrics.txt`
3. 跑完打印 Summary + 写到 `test_logs/summary.txt`
4. **窗口不会自动关**，按任意键退出

参数：
```bat
test_windows.bat              REM 每 demo 6 秒
test_windows.bat 10           REM 每 demo 10 秒
test_windows.bat 8 mqueue     REM 只跑 mqueue 单 demo 8 秒
```

判定标准见 [TEST_PLAN.md](TEST_PLAN.md)（15 个用例，5 个系统级 + 10 个 demo）。

---

## 7. 源码包内容速查

```
wsnOS-src/
├── README.md                # 项目入口索引
├── makefile                 # Linux 编译入口
├── Makefile.mingw           # Windows 交叉编译入口 + dist + srcpkg
├── test_windows.bat         # Windows 自动测试套件
├── .gitignore
│
├── sys_framework/           # 系统框架层（框架 UI / 小程序宿主 / sys JS 对象 / 字体）
│                            # 对外只有 sys_interface.h；移植层 sys_os_hal.c
├── app/                     # main.c + wsn_test.h + watch/（手表产品入口）
│   └── test/                # 各 demo 与 RTOS 测试 (test_*.c / *_demo.c)
├── bdd/                     # 总线/设备/驱动 (bus-device-driver) 框架
├── kernel/                  # RTOS 核心 (任务/调度/同步原语/timer/内存)
│   ├── inc/                 # 头文件
│   └── src/                 # 实现
├── port/
│   ├── wsn_port.c           # 通用端口层 (含 Linux + Windows 分支)
│   ├── wsn_port.h
│   ├── wsn_platform.h       # 平台宏 WSN_PLATFORM_LINUX / WINDOWS
│   ├── irq_num_table.h
│   ├── bsp_linux/           # Linux BSP (ucontext + setitimer)
│   ├── bsp_win32/           # Windows BSP (Fibers + TimerQueue)
│   ├── bsp_stm32/           # STM32 BSP (供裸机移植参考, 不用于 PC)
│   ├── lvgl/                # LVGL 配置 + Win32 显示/输入端口层
│   ├── fs/                  # 文件系统抽象 (PC 后端 = fs_win32/，MCU FatFs 模板)
│   └── js/                  # JerryScript 端口层 (HAL / port / 引擎 / 绑定 / 应用加载)
│
├── third_party/
│   ├── lvgl/                # LVGL v9.6.0 官方源码 (MIT)
│   └── jerryscript/         # JerryScript v3.0.0 amalgamated (Apache-2.0)
│
├── fs_win32/                # 模拟的“设备存储”；apps/ 下放 JS 应用
│   └── apps/                # js_demo.js / ui.js / hello.js
├── tools/                   # 开发 / 构建辅助 (都不参与编译)
│   ├── video/               # mf_probe.c / mf_cut.c / mp4_to_ts.py
│   ├── scripts/             # 字体/素材生成、模拟器驱动、MinGW 部署
│   └── dist/                # make dist / srcpkg 的打包输出 (gitignore)
├── si_proj/                 # 源码索引 (历史项目文件, 可忽略)
└── docs/                    # 全部文档
    ├── BUILDING.md          # 本文档
    ├── LVGL_PORT.md         # LVGL 移植/开关/运行说明
    ├── README_WIN.md        # Windows 用户使用说明
    ├── TEST_PLAN.md         # 15 个测试用例 + 实测结果
    ├── LINUX_BUG_FIX.md     # 原版 Linux segfault 详细分析
    └── WINDOWS_PORT_OPTIONS.md  # 三种移植方案对比
```

构建产物（**不在源码包内**，编完才出现）：
```
output/       # 二进制 wsnOS / wsnOS.exe
output/list/  # 目标文件（Linux 版平铺；Windows 版按源码子目录存放）
tools/dist/   # 打好的 zip / tar.gz
test_logs/    # Windows 测试日志（由 test_windows.bat 产生）
```

---

## 8. 平台支持矩阵

| 维度 | Linux | Windows |
|---|---|---|
| 最低支持 OS | Linux 3.2+ | Windows Vista (`_WIN32_WINNT=0x0600`) |
| 主测 OS | Ubuntu 20.04 | Windows 10 22H2 / Windows 11 |
| 架构 | x86-64 | x86-64 |
| 编译器 | GCC 4.8+ | MinGW-w64 GCC 9.3+ |
| 上下文切换 | ucontext_t + makecontext/swapcontext | Win32 Fibers (CreateFiber/SwitchToFiber) |
| systick | setitimer + SIGALRM | CreateTimerQueueTimer + Event + QueryPerformanceCounter 墙钟 |
| 临界区 | irq enable/disable 标志 | CRITICAL_SECTION |
| 抢占 | SIGALRM 异步中断（真抢占） | 协作式 (主线程在 idle hook + 阻塞 API yield) |
| LVGL GUI | 不支持（端口层为 Win32） | 支持，`wsnOS.exe lvgl` |
| JerryScript JS | 默认关闭（`CONFIG_JS=0`） | 支持，`wsnOS.exe js` |

详细差异参见 [WINDOWS_PORT_OPTIONS.md](WINDOWS_PORT_OPTIONS.md)。

---

## 9. 常见问题

### Q1：Linux 跑 wsnOS 没输出？

原因：stdout 块缓冲，进程被 SIGTERM/Ctrl+C 杀掉时 buffer 没 flush。

解决：用 `stdbuf -o0 ./output/wsnOS` 或在 main.c 加 `setbuf(stdout, NULL)`（commit `1f00625` 已加）。

### Q2：Linux 跑 wsnOS 段错误？

**已修复**（commit `1f00625`）。原版 `port_stack_init` 把 `ucontext.ss_size` 当作 PORT_STACK 个数传给 makecontext，实际是 byte 数，idle task 只拿到 4 KB 栈在 printf 时溢栈。详见 [LINUX_BUG_FIX.md](LINUX_BUG_FIX.md)。

### Q3：Windows 跑 demo 看起来"卡住"了，没看到 sleep finish？

**已修复**（commit `e523368`）。Windows 10/11 对后台进程强制 timer 节流到 ~15.6 ms，`timeBeginPeriod(1)` 被忽略。现在改用 `QueryPerformanceCounter` 墙钟驱动 tick，不再依赖 timer 频率，sleep 行为按真实墙钟时间触发。

### Q4：Windows `slice` demo 输出只有 "1111..." 没看到 1234 轮转？

**已知预期行为**。Win32 fiber 是协作式调度，slice demo 4 个 task 都死循环不让 CPU，所以 task1 独占。Linux 版（SIGALRM 真抢占）才能看到 1234 轮转。这不算 bug，详见 [README_WIN.md](README_WIN.md) "已知限制"。

### Q5：编译时报 `gcc-mingw-w64-x86-64: command not found`？

装 MinGW-w64：`sudo apt install gcc-mingw-w64-x86-64`。或者用 portable 工具链 + `make -f Makefile.mingw MINGW_BIN=/path/to/mingw/bin`。

### Q6：编译时报 `wsn_api.h: No such file or directory`？

可能在子目录跑 `make`，需要在仓库根目录跑：

```bash
cd /path/to/wsnOS-src      # 进根目录
make                       # 不是 cd app && make
```

### Q7：双击 `test_windows.bat` 窗口一闪就关？

应该不会——脚本最后有 `pause >nul`。如果还是闪退，说明：
- `wsnOS.exe` 不在 bat 同目录也不在 `output\wsnOS.exe`（脚本会报错并 pause）
- 或者 bat 文件本身在 zip 内被 Windows Defender 截断了。重新解压一次

---

## 10. 进一步阅读

| 文档 | 内容 |
|---|---|
| [README_WIN.md](README_WIN.md) | Windows 用户使用指南（详） |
| [TEST_PLAN.md](TEST_PLAN.md) | 15 个测试用例 + 2026-05-12 实测结果 |
| [LINUX_BUG_FIX.md](LINUX_BUG_FIX.md) | 原 Linux ucontext bug 详细分析 |
| [WINDOWS_PORT_OPTIONS.md](WINDOWS_PORT_OPTIONS.md) | 三种移植方案对比（为什么选 MinGW + Fibers） |

源码内主要文件：
- `kernel/inc/wsn_config.h` — 内核配置开关
- `port/wsn_platform.h` — 平台宏定义
- `port/wsn_port.c` — 跨平台端口入口
- `port/bsp_win32/cpu_init.c` — Windows BSP（systick / fiber 切换 / 临界区）
- `port/bsp_linux/cpu_init.c` — Linux BSP
- `app/main.c` — 入口 + demo selector
