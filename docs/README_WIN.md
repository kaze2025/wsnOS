# wsnOS Windows 版使用指南

## 这是什么

`output/wsnOS.exe` 是 wsnOS 的 Windows 原生 64-bit 版本。**双击或在 cmd 里跑都行**，**不依赖任何第三方运行时**（只用 Windows 自带的 kernel32.dll / winmm.dll；LVGL 版本额外使用 gdi32.dll / user32.dll，均为系统自带）。

## 系统要求

| 项 | 要求 |
|---|---|
| OS | Windows 10 / 11 64-bit（主测）；Windows 7 / 8 / 8.1 也兼容 |
| 架构 | x86-64 |
| 权限 | 普通用户，**不需要管理员** |
| 额外依赖 | 无 |

## 快速开始（用户端）

把以下文件从 Linux 机器（或 zip 包里）拷到 Windows 任意目录：

```
your-windows-folder\
├── output\
│   └── wsnOS.exe        ← 必备
├── fs_win32\            ← 模拟的设备存储
│   ├── apps\            ← JavaScript 应用 (js_demo.js / ui.js / hello.js)
│   └── watch\apps\      ← 智能手表的小程序 (微信 / 地图导航 / 美团 / 抖音 / 音乐 / 视频)
├── test_windows.bat      ← 自动化测试脚本
├── TEST_PLAN.md          ← 测试方案
├── SYS_FRAMEWORK.md      ← 系统框架层说明（以手表为例）
└── README_WIN.md         ← 本文档
```

最小情况只需 `wsnOS.exe` 一个文件就能跑（JS demo 会用内嵌脚本）。其他是
配套测试和示例应用。

### 跑单个 demo

打开 cmd（按 Win+R 输入 `cmd`），cd 到上面那个目录：

```bat
cd \path\to\your-windows-folder

REM 列出所有可用的 demo
output\wsnOS.exe list

REM 跑某个 demo (Ctrl-C 退出)
output\wsnOS.exe sleep
output\wsnOS.exe sem
output\wsnOS.exe mqueue
```

可用 demo 名：`sleep` / `slice` / `sem` / `eflags` / `signal` / `mqueue` / `mutex` / `timer` / `cqueue` / `mem` / `lvgl` / `fs` / `js` / `jsui` / `watch` / `speaker` / `video`

### 文件系统 demo

```bat
output\wsnOS.exe fs
```

挂载项目里的 `fs_win32/` 目录作为“设备存储”，列出根目录和 `apps/`，
读取一个应用文件并做一次写/读自检。JavaScript 应用就是从这里加载的：

```
fs_win32/
  apps/
    js_demo.js
    ui.js
    hello.js
  watch/
    apps/      智能手表的小程序，一个目录一个（weixin/main.js、music/main.js …）
    faces/     手表的 JS 主界面，同样一个目录一个（astronaut/main.js …）
```

往 `fs_win32/apps/` 里放一个新的 `.js`，`wsnOS.exe js 新应用.js` 即可运行，
不用重新编译。挂载/路径规则和后端移植见 [JS_PORT.md](JS_PORT.md) 5.1 节。

### LVGL 图形 demo

```bat
output\wsnOS.exe lvgl
```

会弹出一个 800x480 的窗口（客户区固定大小），演示：

- LVGL 9.6 主循环跑在 wsnOS 任务里（`lv_timer_handler` + `wsn_sleep`）
- LVGL 只调 wsnOS 通用接口：tick / 延时 / 内存分别是 `wsn_get_msec` /
  `wsn_sleep` / `wsn_mem_alloc`，显示走 BDD 设备 `/vbus/lcd`（窗口 + 模拟
  PSRAM 帧缓冲），输入走 `/vbus/touch`
- 窗口和消息泵是 LCD 驱动里的 wsnOS 任务（`lcd_pump`，
  `PeekMessage` + `wsn_sleep`），没有原生线程
- 第二个 RTOS 任务每 120 ms 更新一次模拟传感器值
- 鼠标点击按钮、拖动滑条、键盘输入均可用
- 实时曲线、进度条和 LED 亮度联动

关闭窗口即退出 demo。该 demo 不参与 `test_windows.bat` 的自动测试
（自动化脚本按固定时长 kill 进程，不适合需要人工观察的 GUI）。
开关和移植细节见 [LVGL_PORT.md](LVGL_PORT.md)。

### JavaScript demo

```bat
output\wsnOS.exe js
```

在 wsnOS 任务里运行 JerryScript，挂载 `fs_win32/` 后加载并执行
`fs_win32/apps/js_demo.js`（找不到时用内嵌脚本），演示 `console.log` /
`os.uptime` / `os.sleep`，并带 5 秒看门狗防止死循环。也可以指定应用：

```bat
output\wsnOS.exe js apps/hello.js
```

开关、脚本 API 和 MCU 移植说明见 [JS_PORT.md](JS_PORT.md)。

### JavaScript 驱动 LVGL demo

```bat
output\wsnOS.exe jsui
```

弹出和 `lvgl` demo 一样的 800x480 窗口，但**界面完全由 JavaScript 创建和刷新**：
脚本用 `lv.label` / `lv.button` 建控件，`lv.on(btn, "click", fn)` 注册点击回调，
循环里 `lv.update()` + `os.sleep(16)` 驱动 LVGL。脚本位于
`fs_win32/apps/ui.js`，由文件系统加载。

![JS + LVGL](jsui_demo.png)

JS 与 LVGL 的绑定、看门狗协作方式见 [JS_PORT.md](JS_PORT.md) 第 10 节。

### 智能手表 demo

```bat
output\wsnOS.exe watch
```

仿 HUAWEI WATCH 6（42 mm，1.38" 466 × 466 圆屏）的智能手表：**可切换的主界面**
（长按选择，选择会记住）、**可增删调序的一级页面**（主界面右边的几页，左右滑动
切换，内置 C 应用页与 JS 小程序都能放进去；控制中心 →「设置」→「一级页面」里
配置）、三块边缘页面（右拉应用列表、上拉通知、下拉控制中心，都是 `app/watch/`
里注册进框架的普通页面），以及**从小程序文件系统安装的小程序**——微信、地图导航、
美团、抖音、音乐、视频。传感器数据是 `bdd/bdd_sensors/` 里的模拟任务。

主界面可以是**内置的 C UI**，也可以是文件系统里的 **JS 应用** —— 框架把它们串成
一条链表，永远显示第一个。手表注册了三个内置 C 主界面 —— 时钟（大号时间、日期、
步数、电量）、健康（实时心率 + 血氧/消耗/睡眠/压力四张卡片）、日历（大号日期 +
当月月历）—— 外加 `fs_win32/watch/faces/` 里的 7 个 JS 主界面：太空人、无极、
极光、经典、金表、极速，以及**点图标就能进应用**的“应用”主界面。长按主界面弹出
选择器，点一下就用它，重启还是它（记在 `fs_win32/watch/home.cfg`）。

主界面右边的**一级页面**是一条链表，表头永远是主界面（固定第一页，不可删、
不可移），后面按用户排的顺序挂着内置 C 应用页（手表给了一个「计时器」）和
已安装的常驻小程序。控制中心 →「设置」→「一级页面」里点一行添加 / 移除，
行里的 `上` / `下` 调序，改完立刻生效并写进 `home.cfg`（第 0 行主界面，
之后一行一个一级页面）。左右滑到某一页时会按两条规则处理：应用**本来就在
跑**（前台或后台）就把它显示出来，滑走只收回后台；**本来没在跑**就以这一页
为宿主启动它，滑走就结束它、不留在后台。从应用列表打开一级页面里的应用仍然
是**整屏直接打开**（带标题栏），和页里看到的是同一个实例、同一个播放进度。

「视频」小程序是真的在放视频：`os.video` 把 MP4 / MPEG-TS（本地文件或
http/rtsp 直播流）解码成 RGB565 帧，直接画进 LVGL 画布，声音进同一个喇叭。
素材是 `fs_win32\watch\apps\video\clips\` 里的 `demo.mp4` / `demo.ts`，点画面
播放 / 暂停，左右滑动快进快退，上下滑动换片，放完自动播下一段。设备本身见
[BDD_VIDEO.md](BDD_VIDEO.md)。

![视频小程序](sys_video.png)

触摸和手势都支持，而且**跟手划**：左右拖卡片、下拉控制中心、上拉通知时
页面跟着鼠标 / 手指走，松手时过半才翻过去 / 留下，不到就弹回（通知列表可以
上下滚动，点一条看详情、可删除）、主界面上长按选主界面、右滑进应用列表、应用内
右滑返回；亮度滑条、各种开关都可以直接拖 / 点。圆屏四个角（真人表上不存在的
区域）在模拟器里画成白色。

小程序和 JS 主界面都是普通 `.js` 文件，拷进去即可安装，不用重新编译：

```bat
xcopy /E /I 我的小程序  fs_win32\watch\apps\我的小程序
copy  我的主界面\main.js fs_win32\watch\faces\我的主界面\
```

**每个小程序目录都要有自己的图标 `res\logo.png`**（52×52、圆角方块）；少了它，
应用列表里就只有 `@icon` 字形加一块底色。图片素材也一律放这个 `res\` 目录。

![智能手表](sys_demo.png)

manifest 格式（`// @name` / `@color` / `@icon`）、小程序可用的 `lv.*` 与
`sys.*` API、返回键与看门狗机制、中文字体子集的生成方式，见
[SYS_FRAMEWORK.md](SYS_FRAMEWORK.md)。

不带参数默认跑 `sleep`：

```bat
output\wsnOS.exe
```

### 自动跑完整测试套件

```bat
test_windows.bat
```

会**逐个跑 10 个 demo**，每个 6 秒后自动 taskkill，输出存到 `test_logs\<demo>.log`。结束打印 pass/fail 计数。

参数：
- `test_windows.bat 10` —— 每个 demo 跑 10 秒
- `test_windows.bat 8 mqueue` —— 只跑 mqueue 一个 demo 8 秒

### 把测试结果发回

测试结束后把 `test_logs\` 整个目录发回（zip 压缩或直接发各个 .log 文件内容）。我会对照 `TEST_PLAN.md` 里每个 demo 的预期关键字判定 pass/fail，把结果填回测试方案文档。

## 输出示例（sleep demo）

```
> output\wsnOS.exe sleep
wsnOS: launching demo 'sleep'
wsn:-----------------begin initialize the wsnOS--------------------
g_block_struct_size = 24
 systick interrupt is enable...
wsn:-----------------wsnOS is switch on--------------------

---------------------free--------------------
|    addr    |     size    |  con_back_addr  |
   nnnnnnnnn |     10216   |           0
------------------alloced--------------------
|    addr    |     size    |  con_back_addr  |
---------------------------------------------
wsn:idle task is begin ...
sleep8_task begin sleeping.
sleep6_task begin sleeping.
sleep4_task begin sleeping.
sleep2_task begin sleeping.
start wsn_int_btm_task...
sleep2_task sleeping finish.
sleep2_task begin sleeping.
sleep2_task sleeping finish.
sleep2_task begin sleeping.
sleep4_task sleeping finish.
...
```

按 Ctrl+C 退出。

## 运行时监控（每 10 秒一次）

系统默认创建一个最低优先级的 `monitor` 任务，每 10 秒打印一次所有任务的运行状态、堆栈峰值和内核堆使用情况：

```
[mon] ===== wsnOS monitor: uptime 20217 ms, 7 task(s), last interval 10004 ms =====
[mon]  id name           pri state         block  stack(peak/size)   cpu%
[mon] ------------------------------------------------------------------------------
[mon]   0 idle            31 READY         -      8.8K/32.0K 27%    82.0
[mon]   1 task0            0 READY         -            n/a      0.0
[mon]   2 btm_task        -1 READY         -      9.7K/256.0K  3%     0.0
[mon]   3 monitor         30 READY         -      9.8K/32.0K 30%     0.0
[mon]   4 watch            6 SLEEP         -      19.9K/320.0K  6%    16.7
[mon]   5 lcd_pump         2 SLEEP         -      6.3K/128.0K  4%     0.0
[mon]   6 watch_sensor     4 SLEEP         -      2.3K/32.0K  7%     0.0
[mon] peak stack: monitor 9.8K / 32.0K (30% of its stack)
[mon] heap: total 8192.0K, used 261.1K (3%), free 7930.8K, largest free 7295.3K, frag 8%, blocks: 2318 alloc / 928 free
[mon] ==============================================================================
```

各列含义：

| 列 | 含义 |
|---|---|
| `id` / `name` / `pri` | 任务号、任务名、优先级（`btm_task` 是中断下半部任务，优先级最高，显示为 `-1`） |
| `state` | `READY` 就绪、`SLEEP` 睡眠中、`BLOCK` 阻塞、`BLOCK-TO` 阻塞+超时、`PEND`、`BLOCK+PEND` 等 |
| `block` | 阻塞在什么对象上：`SEM` 信号量、`MQUEUE` 消息队列、`MUTEX` 互斥量、`EFLAGS` 事件标志 |
| `stack(peak/size)` | 堆栈历史峰值 / 堆栈总量，以及占用百分比 |
| `cpu%` | 上一个 10 秒周期内该任务占用 CPU 的比例 |
| `peak stack` | 按**占用百分比**选出的最紧张的那个任务（最先需要调大栈的任务） |
| `heap` | 内核堆：总量、已用、剩余、最大可用连续块、碎片率（剩余内存中不在最大块里的比例）、已分配块数 / 空闲块数 |

`stack` 显示 `n/a` 表示该任务还没被调度过（例如没用到的 `task0`），此时栈还没被写过、无法测量。

堆栈峰值是**高水位**：任务创建时用 `0xA5` 填满它整段栈，字节写下去就不会「写回去」，所以从栈底往上找到第一个不是 `0xA5` 的字节，就是该任务历史最深的位置。它不受打印时刻的瞬时状态影响。

### 配置

在 `kernel/inc/wsn_config.h` 里：

```c
#define CONFIG_TASK_MONITOR            0   /* 0 = 关闭：不创建 monitor 任务、不填栈 */
#define CONFIG_MONITOR_INTERVAL_MS     10000u
#define CONFIG_MONITOR_MAX_TASKS       24
#define CONFIG_MONITOR_TASK_PRIO       ( CONFIG_TASK_PRIORITY_MAX - 1 )
/* PC 模拟器 4096，MCU 上是 256 */
#define CONFIG_MONITOR_STACK_SIZE      256u
```

注意：
- 打开监控会给每个 TCB 增加 `task_list` / `stack_low` / `stack_high` / `stack_size` / `run_ms` 等字段（PC 上是 152 字节，原来 104 字节），MCU 上请留意 RAM 开销；关闭后这些字段和填栈动作都不存在。
- `CONFIG_MONITOR_MAX_TASKS` 要大于系统里同时存在的任务数（含 idle / task0 / btm_task / monitor），超出的任务不会被列出。
- 填栈只在任务创建时做一次。若在运行中改小 `CONFIG_MONITOR_STACK_SIZE`，高水位不会被重置。

## 日志窗口

`wsnOS.exe` 启动时会额外弹出一个「wsnOS 日志」窗口，把程序里所有 `wsn_printf()` / `wsn_console_write()` 的输出实时显示出来，同时 **仍然原样输出到 stdout**（cmd 窗口、`test_windows.bat` 的结果不受影响）。

每一行前面自动加上本地时间 `[HH:MM:SS.mmm]`。

| 控件 | 作用 |
|---|---|
| 暂停 / 继续 | 冻结窗口显示（后台仍继续缓冲）；再次点击补齐暂停期间的全部日志 |
| 清空 | 清掉窗口里的显示内容 |
| 保存... | 另存为 `.log` 文件，默认文件名 `wsnOS_YYYYMMDD_HHMMSS.log`，内容为 UTF-8（带 BOM），一行一条，方便用记事本 / VSCode 打开 |
| 查找 | 输入关键字后回车或点「下一个」；「上一个」反向查找；到尾部自动回绕 |
| 区分大小写 | 查找时是否区分大小写 |
| 过滤显示 | 只显示包含关键字的行（历史记录不丢，取消勾选即恢复全部） |
| 自动滚动 | 勾选时始终跟随最新日志；取消后可以往上翻看，新日志不会把视图拉回去 |

说明：

- 窗口显示不会拖慢 RTOS 任务：写日志只是把字符串投递到缓冲区，由独立的 UI 线程负责显示；即使把窗口关掉（或最小化），程序也照常跑，日志只是不再显示。
- 关闭日志窗口不影响程序运行，也不会丢 stdout 输出。
- 想彻底关掉这个窗口（例如自动化测试时）：
  ```bat
  set WSN_LOGWIN=0
  ```
  或者
  ```bat
  set WSN_NO_LOGWIN=1
  ```
- 日志视图最多保留 10 万行 / 16 MB，超出后自动丢弃最旧的行。
- 窗口按系统 DPI 缩放，150% / 200% 缩放比例下控件不会错位。

## 已知限制

| 限制 | 说明 | 影响 |
|---|---|---|
| **不抢占** | Windows fiber 不能跨线程切换。所有 task 跑在主线程上靠协作式 yield | task 不调阻塞 API 永远不让 CPU |
| `slice` demo 表现异常 | 4 个 task 死循环打印 1/2/3/4，没有阻塞点 = 第一个 task 独占 | 看到 "11111..." 是预期；Linux 版才有 "1234..." 轮转 |
| systick 精度 1ms | `timeBeginPeriod(1)` + TimerQueue，不适合亚毫秒级硬实时 | demo 测试足够 |

详见 `port/bsp_win32/cpu_init.c` 顶部注释。

## 怎么再编译一份新 exe（如果改了代码）

**Linux 端交叉编译**（推荐）：

```bash
cd /path/to/wsnOS_GCC-master
make -f Makefile.mingw clean
make -f Makefile.mingw
# 出 output/wsnOS.exe (1.3 MB)，scp 到 Windows
```

需要先在 `~/claude-tools/mingw-w64/usr/bin/` 下有 MinGW-w64 工具链。

**Windows 端原生编译**（备选）：

1. 装 MSYS2（https://www.msys2.org/）
2. 打开 MSYS2 MinGW64 shell：
   ```bash
   pacman -S mingw-w64-x86_64-gcc make
   cd /path/to/wsnOS_GCC-master
   make -f Makefile.mingw MINGW_BIN=/mingw64/bin
   ```

## 如果出错

| 现象 | 排查 |
|---|---|
| 双击 .exe 一闪就没 | 在 cmd 里跑看错误信息（直接双击窗口自动关掉） |
| "找不到 winmm.dll" 之类 | 不应该出现 —— 这些都是 Windows 自带。检查系统是否完整 |
| exe 启动但 1 秒内 crash | 把 cmd 输出发回 |
| log 为空 | 见 `TEST_PLAN.md` 第 9 节排查步骤 |

## 相关文档

| 文档 | 用途 |
|---|---|
| `README_WIN.md`（本文） | Windows 用户怎么用 |
| `TEST_PLAN.md` | 测试用例 / 预期 / 结果回填 |
| `LINUX_BUG_FIX.md` | 原版 Linux 段错误 bug 修复说明 |
| `WINDOWS_PORT_OPTIONS.md` | 移植方案对比（为什么选 MinGW + Fibers） |
