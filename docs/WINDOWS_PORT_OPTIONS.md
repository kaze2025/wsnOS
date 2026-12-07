# wsnOS Windows .exe 移植方案对比

## 背景

当前 `wsnOS_GCC-master` 是 Linux GCC emulate 版本，靠以下 POSIX-only API 实现 RTOS 行为：

| API | 用途 | 出现位置 |
|---|---|---|
| `ucontext_t` / `getcontext` / `makecontext` / `swapcontext` / `setcontext` | 协程式任务上下文切换 | `port/wsn_port.c:30-41`、`port/bsp_linux/cpu_init.c:66-78` |
| `setitimer(ITIMER_REAL)` + `SIGALRM` | 1ms systick 中断 | `port/bsp_linux/cpu_init.c:24-50` |
| `signal()` | 装 SysTick handler | `port/bsp_linux/cpu_init.c:36` |
| `<pthread.h>` | 仅头文件引入，未实际调用 | `kernel/inc/wsn_internal.h:95` |
| `<unistd.h>` / `<sys/select.h>` / `<sys/time.h>` | 标准 POSIX 头 | `kernel/inc/wsn_internal.h:94-99` |

Windows 原生（MinGW-w64 / MSVC）**没有** `ucontext`、`SIGALRM`、`setitimer`、`<sys/select.h>`。任何 Windows .exe 路径都绕不开"换实现"或"加兼容层"。

下面 3 个方案按"产物纯净度 / 改动量 / 工具链门槛"3 个维度展开。

---

## 方案 A：MinGW-w64 + Windows Fibers 原生移植

### 做法

新增 `port/bsp_win32/` 端口层，替换两件事：

**1. 上下文切换：ucontext → Windows Fibers**

| POSIX 版本 | Windows 版本 |
|---|---|
| `getcontext()` + `makecontext(fn)` | `CreateFiber(stack_size, fn, arg)` |
| `swapcontext(old, new)` | `SwitchToFiber(new_fiber)`（在主线程先 `ConvertThreadToFiber`） |
| `setcontext(new)` | `SwitchToFiber(new_fiber)` |
| `ucontext_t *` 存进 TCB | `LPVOID`（fiber handle）存进 TCB |

Fiber 是 Windows 标准协程 API，存在于 Windows 2000 起的每个版本。语义和 ucontext 一致：用户态、协作式切换、不抢占。

**2. systick：setitimer + SIGALRM → CreateTimerQueueTimer**

```c
HANDLE g_systick_timer;
VOID CALLBACK SysTick_Callback(PVOID arg, BOOLEAN unused) {
    // 等价原 SysTick_Handler 内容
    WSN_ENTER_INTERRUPT();
    systick_process(...);
    WSN_EXIT_INTERRUPT();
}

void timer_init(void) {
    CreateTimerQueueTimer(&g_systick_timer, NULL,
        SysTick_Callback, NULL,
        1 /*dueMs*/, 1 /*periodMs*/, WT_EXECUTEDEFAULT);
}
```

`CreateTimerQueueTimer` 在独立线程跑回调，需要在回调里加临界区保护（用 `EnterCriticalSection` / `LeaveCriticalSection`）。

**3. 编译方式（在当前 Linux 机器上交叉编译）**

需要 `gcc-mingw-w64-x86-64`，当前机器只有 `binutils-mingw-w64`：

```bash
sudo apt install gcc-mingw-w64-x86-64
# 或下 portable: https://www.mingw-w64.org/downloads/ → 解到 ~/claude-tools/mingw-w64/

x86_64-w64-mingw32-gcc -o wsnOS.exe <sources> -lwinmm
```

产物 `wsnOS.exe` 拷到 Windows 双击直接跑。

### 优点

- 产物**真·原生 .exe**，不带任何附加 DLL（只依赖系统的 kernel32.dll / winmm.dll）
- kernel/ 代码**零改动**，移植边界清晰，只动 port/
- Fiber 是 ucontext 标准对等物，语义直对，bug 风险低
- 在 Linux 机器上一键交叉编译，开发循环短
- 未来要加 Windows 特定外设模拟（Console、Socket、文件 IO）方便

### 缺点

- 当前 Linux 机器要装 `gcc-mingw-w64-x86-64`（需 sudo apt install，或下 portable 工具链放用户目录）
- 调试时不能直接在 Linux 上跑（要么 Wine，要么传 Windows）
- 移植代码量：约 200 行（端口层重写）+ Makefile.mingw

### 工作量

- 端口层重写：1-2 小时
- 测试 sleep/sem/mqueue 各 demo：1 小时
- 交叉编译 Makefile：30 分钟

---

## 方案 B：Cygwin 编译，带 cygwin1.dll 发布

### 做法

Cygwin 提供完整 POSIX 兼容层（含 `<ucontext.h>`、`setitimer`、`SIGALRM`），代码**几乎零改动**。

但 Cygwin 工具链不能在 Linux 上交叉编译 —— 它的 gcc 只在 Windows 上跑，编出的 .exe 链接到 `cygwin1.dll`。所以流程是：

1. Linux 上把代码准备好（理论上当前就能用）
2. 在 Windows 上装 Cygwin，选 gcc / make
3. Windows 端 `make` 编译
4. 发布时 `wsnOS.exe` + `cygwin1.dll`（约 3.5MB）一起拷贝

```bash
# Cygwin 终端里
$ make
$ ./output/wsnOS.exe
```

### 优点

- **代码零改动**，连 Makefile 都能复用
- 出问题时排查路径短（错误信息和 Linux 几乎一致）
- 开发者熟悉 POSIX 直接上手

### 缺点

- **不是纯净 .exe**：必须连 `cygwin1.dll` 一起发布，单独双击 exe 会报 "找不到 cygwin1.dll"
- 用户机器要么装 Cygwin，要么收到的是 exe + dll 一坨
- `cygwin1.dll` 有 GPL+exception 许可证条款，商用发布要看清楚
- 不能在 Linux 这边交叉编译，工具链装在 Windows 端
- Cygwin 的 `setitimer` + 信号在 Windows 上是模拟的，时序精度比方案 A 的多媒体定时器差

### 工作量

- 代码改动：0
- Windows 端装 Cygwin + 编译：30 分钟（首次装 Cygwin 慢）
- 发布打包脚本（exe + dll 合并）：15 分钟

---

## 方案 C：Linux 端只做代码移植，Windows 端 MSYS2 编译

### 做法

和方案 A 用同一套 Windows Fibers 端口代码，但**不在 Linux 上交叉编译**。我在当前 Linux 仓库里完成：

1. 写好 `port/bsp_win32/` Win32 端口实现
2. 写好 `Makefile.mingw`（用 mingw-w64 风格的工具名）
3. 写好 `README_WIN.md` 教 Windows 端怎么编

然后用户在 Windows 上：

1. 装 MSYS2（https://www.msys2.org/，~300MB）
2. `pacman -S mingw-w64-x86_64-gcc make`
3. 在 MSYS2 MinGW64 shell 里 `make -f Makefile.mingw`
4. 出 `wsnOS.exe`，双击跑

### 优点

- **不动 Linux 系统环境**（不用装 `gcc-mingw-w64`，不用 sudo）
- 产物和方案 A **完全一样**：纯净 .exe，无附加 DLL
- MSYS2 是当前 Windows 上最流行的 MinGW 发行方式，社区活跃
- 代码同样只动 port/，kernel/ 不动

### 缺点

- Linux 端**不能直接验证**编译是否真过得了，要等 Windows 反馈
- 开发循环长：改一次 → push → Windows 拉 → 编 → 反馈
- Windows 用户首次装 MSYS2 + pacman 工具链有学习成本（~30 分钟）

### 工作量

- 端口层重写：1-2 小时
- Makefile.mingw + README_WIN.md：30 分钟
- Windows 端首次环境搭建（用户）：30 分钟

---

## 三方对比表

| 维度 | A：MinGW 交叉编译 | B：Cygwin | C：MSYS2（Windows 端编译） |
|---|---|---|---|
| **产物** | wsnOS.exe（纯净） | wsnOS.exe + cygwin1.dll (~3.5MB) | wsnOS.exe（纯净） |
| **运行依赖** | 仅系统 DLL | cygwin1.dll | 仅系统 DLL |
| **代码改动量** | port/ 重写约 200 行 | 0 | port/ 重写约 200 行 |
| **Linux 端装包** | 需 gcc-mingw-w64（sudo）或 portable | 不需要 | 不需要 |
| **Windows 端装包** | 不需要 | 装 Cygwin + gcc | 装 MSYS2 + gcc |
| **开发循环** | Linux 一键编 | Windows 端编 | Windows 端编 |
| **systick 精度** | 多媒体定时器（高） | 信号模拟（低） | 多媒体定时器（高） |
| **kernel 代码动不动** | 不动 | 不动 | 不动 |
| **许可证风险** | 无 | cygwin1.dll GPL+exception | 无 |
| **首次落地时间** | 当天 | 半天（含 Cygwin 安装） | 1 天（含 MSYS2 安装） |

---

## 推荐

**首选方案 A**：产物纯净、开发循环短、和当前 Linux 工作流一致。

只有当你**不能在 Linux 机器上安装 gcc-mingw-w64**（无 sudo 权限、不愿动系统包、不愿放 portable 工具链）时，再降级到 **方案 C**。两者代码层面完全一致，区别只在编译机器。

**不推荐方案 B**，除非你确实想保持代码零改动且能接受拖个 DLL 一起发布。

---

## 移植代码影响范围（A/C 通用）

新增文件（不影响现有 Linux 构建）：

```
port/bsp_win32/
├── cpu.h             # 和 bsp_linux/cpu.h 接口一致
├── cpu_init.c        # Fibers + CreateTimerQueueTimer
└── wsn_port_win.c    # port_stack_init() 用 CreateFiber
Makefile.mingw        # 顶层 mingw 编译入口
README_WIN.md         # Windows 编译说明
```

修改文件（兼容性宏，不破坏 Linux）：

```
kernel/inc/wsn_internal.h  # GCC_EMULATE 分支下再判 _WIN32
kernel/inc/wsn_config.h    # 加 WIN32_EMULATE 开关（可选）
```

Linux 原版本 `make` 仍能正常编译，互不干扰。

---

## 待你决定

1. 选 A、B、C 哪个？
2. 如果选 A：你跑 `sudo apt install gcc-mingw-w64-x86-64`，还是让我下 portable 工具链到 `~/claude-tools/mingw-w64/`？
3. main.c 入口：保持只跑 `wsn_sleep_test()`，还是改成命令行参数选 demo？
