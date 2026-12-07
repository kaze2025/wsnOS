# 内置 JavaScript 引擎（JerryScript）移植说明

本仓库内置 **JerryScript v3.0.0**（Apache-2.0），可以直接在 wsnOS 里运行
JavaScript 小程序：

```bat
output\wsnOS.exe js
```

```
[js] task started
[js] running apps/js_demo.js (1591 bytes)
hello from JerryScript 3.0.0 on wsnOS
tick 1  uptime=203 ms
...

脚本不是从宿主机硬编码路径读的，而是**从挂载的文件系统**读的：PC 模拟器把
项目里的 `fs_win32/` 目录当作设备存储，所以 JS 应用就放在
`fs_win32/apps/` 里（等同 MCU 上往 flash/SD 卡里拷应用）。详见 5.1 节。
```

- 引擎跑在一个 **wsnOS 任务**里，由 RTOS 调度
- `os.sleep()` 会调用 `wsn_sleep()`，把 CPU 让给其它任务
- **5 秒看门狗**：死循环脚本会被强制中止，不会卡死整个系统
- 移植层基于 HAL（`third_party/os_port/js/js_hal.h`），PC 与 MCU 共用同一套引擎/绑定代码
- 编译开关可以整体关闭，不影响内核和其它 demo

---

## 1. 快速开始

```bash
# 编译（JS 默认开启）
make -f Makefile.mingw
# 产物：output/wsnOS.exe   tools/dist/wsnOS-windows.{zip,tar.gz}

# 运行（在仓库根目录；系统挂载 fs_win32/，加载 fs_win32/apps/js_demo.js）
output\wsnOS.exe js

# 运行指定的应用（先在文件系统里找，再尝试 apps/<名字>）
output\wsnOS.exe js apps/hello.js
output\wsnOS.exe js hello.js
```

找不到脚本文件时会运行 `app/test/js_demo.c` 里的内嵌脚本，因此把 exe 单独拷走
也能跑。

不想要 JS 引擎、想恢复精简构建：

```bash
make -f Makefile.mingw JS=0
```

Linux 原生 `make` 目前默认 **不启用** JS（`CONFIG_JS=0`），内核和其它 demo
不受影响。

---

## 2. 开关

| 位置 | 默认值 | 作用 |
|---|---|---|
| `Makefile.mingw` 的 `JS` 变量 | `1` | 决定是否编译 JerryScript、端口层和 `js` demo |
| `kernel/inc/wsn_config.h` 的 `CONFIG_JS` | Windows 模拟默认 `1`，其它平台 `0` | 源码级开关：`app/test/js_demo.c`、`main.c` demo 表、`wsn_test.h` 用它包住 |
| `kernel/inc/wsn_config.h` 的 `CONFIG_FS` | PC 模拟默认 `1`（Linux makefile 也显式给 `-DCONFIG_FS=1`），裸机默认 `0` | 编译 `port/fs/` 和 `fs` demo；关掉时 `js_app.c` 不从任何地方读文件，只运行 demo 里的内嵌脚本 |

命令行优先级最高：

```bash
make -f Makefile.mingw JS=1
make -f Makefile.mingw JS=0
```

`Makefile.mingw` 用配置戳记录 `LVGL`/`JS` 的取值，切换时自动重建所有
受影响的目标文件（包括 7 MB 的 `jerryscript.c`），不需要手动 `clean`。

---

## 3. 代码结构

```
third_party/jerryscript/      JerryScript v3.0.0 amalgamated（Apache-2.0）
  jerryscript.c               引擎全部源码，单个编译单元
  jerryscript.h               公共 API（含 port API 声明）
  jerryscript-config.h        编译配置默认值，全部 #ifndef 可覆盖
  LICENSE

third_party/os_port/          第三方库的 wsnOS 适配层（与硬件无关，见其 README.md）
  js/
    js_hal.h                  HAL 接口（输出/时间/内存），全部是 wsnOS 服务的薄封装
    js_hal_pc.c               PC 实现：wsn_console_* / wsn_get_unix_msec /
                                wsn_sleep / wsn_mem_*（不碰 Win32 或 libc 文件）
    js_hal_mcu_example.c      MCU 实现模板（不参与编译）
    jerry_port.c              JerryScript port API → HAL；脚本文件一律经 fs_* 读取
    js_engine.h / .c          引擎生命周期（引用计数）、脚本执行、看门狗
    js_background_service.h/.c  帧应用服务端：应用槽位、帧调度、隐藏/恢复、
                               引擎引用计数、音频通道仲裁（只通过 host 钩子
                               认识框架，不依赖任何具体应用）
    js_bindings.h / .c        console / os 对象
    js_bindings_lvgl.h / .c   `lv` 对象（LVGL 控件 + 事件回调）
    js_app.h / .c             从挂载的文件系统加载应用（查找顺序见 5.1）

port/fs/
  fs.h                        文件系统 API + 后端函数表
  fs.c                        挂载管理、路径校验（拒绝 ".."）
  fs_backend_pc.c             PC 后端：fs_win32/ 宿主机目录
  fs_backend_fatfs_example.c  MCU 后端模板（FatFs，默认不参与编译）

port/wsn_services.h / .c     wsnOS 通用系统服务（控制台、墙钟、时区、退出）；
                             默认弱符号实现，BSP 用强符号覆盖
port/bsp_win32/              Win32 适配层：win_services.c（系统服务）
bdd/bdd_lcd/         LVGL 的显示设备 /vbus/lcd（窗口 + 模拟 PSRAM）
bdd/bdd_touch/       输入设备 /vbus/touch（窗口消息 → 指针/键盘事件）

app/test/js_demo.c                 `wsnOS.exe js` 入口：加载脚本、运行、清理
app/test/js_ui_demo.c              `wsnOS.exe jsui` 入口：JS 驱动 LVGL
app/test/fs_demo.c                 `wsnOS.exe fs` 入口：挂载/列目录/读写自检

fs_win32/apps/js_demo.js      模拟设备里的示例应用（`wsnOS.exe js`）
fs_win32/apps/ui.js           JS + LVGL 示例应用（`wsnOS.exe jsui`）
fs_win32/apps/hello.js        最小示例（`wsnOS.exe js apps/hello.js`）
```

构建时额外加入的源文件（`JS=1`）：

- `third_party/jerryscript/jerryscript.c`
- `third_party/os_port/js/jerry_port.c`、`js_hal_pc.c`、`js_engine.c`、`js_app.c`、
  `js_background_service.c`（非 LVGL 构建里是空实现）、`js_bindings.c`、
  `js_bindings_lvgl.c`（`LVGL=0` 时该文件编译为空实现）
- `port/fs/fs.c`、`port/fs/fs_backend_pc.c`
- `app/test/js_demo.c`、`app/test/js_ui_demo.c`、`app/test/fs_demo.c`（对应开关关闭时内容为空）

引擎编译宏（见 `Makefile.mingw`）：

| 宏 | 值 | 说明 |
|---|---|---|
| `JERRY_GLOBAL_HEAP_SIZE` | 512 | 引擎固定堆，单位 KB |
| `JERRY_MODULE_SYSTEM` | 0 | 不加载 ES module（无文件系统依赖） |
| `JERRY_VM_HALT` | 1 | 启用 `jerry_halt_handler`，实现看门狗 |
| `JERRY_ERROR_MESSAGES` | 1 | 异常信息带可读文本 |
| `JERRY_NDEBUG` | 1 | 发布版：关闭引擎断言 |

---

## 4. 运行模型

```
                 wsnOS 调度器（Windows 上用 Fiber 实现）
 ┌──────────────────────────────────────────────────────────┐
 │  js_task (prio 5)                                        │
 │    js_engine_init()      jerry_init + 绑定 console/os    │
 │    js_engine_run(src, 5000)                              │
 │      jerry_parse() → jerry_run()                         │
 │      os.sleep() → HAL sleep_ms() → wsn_sleep()           │
 │    js_engine_deinit()    jerry_cleanup，释放 512 KB 堆    │
 │    while (1) wsn_sleep(1 s);                             │
 └──────────────────────────────────────────────────────────┘
```

要点：

1. **单任务、同步执行**。引擎不可重入，所有调用都在 `js_task` 里。
2. **看门狗**。`jerry_halt_handler()` 每 1000 个 VM tick 回调一次，用
   `wsn_get_msec()` 检查是否超过 `JS_TIMEOUT_MS`（默认 5000）。超时后引擎抛出
   `script execution timed out`，脚本停止，任务继续存活。
   裸机上 SysTick 中断保证 `wsn_get_msec()` 在脚本死循环时照常前进；Windows
   模拟器是协作式调度，tick 只在 idle 排空时才走，所以
   `port/bsp_win32/cpu_init.c` 里把 `wsn_get_msec()` 适配成了基于
   `QueryPerformanceCounter` 的墙钟实现（与 tick 泵同一个时基），接口和调用方
   保持一致，没有引入 PC 专用时钟。
3. **`os.sleep()` 是协作点**。Windows 端口是协作式调度，脚本如果长时间
   纯计算，其它任务得不到 CPU；看门狗会兜底。需要让出 CPU 时在脚本里
   调用 `os.sleep(ms)`。它也是宿主唯一能插进脚本循环的钩子：
   `js_bindings_set_tick_cb(cb)` 注册的回调每次 `os.sleep()` 之后都会被调用。
   手表用它跑 `sys_sessions_tick()`（旧式后台会话的音频阶梯）和
   `js_bg_pump()`（帧应用调度，见 4.1）——脚本运行期间主循环被它占着。
4. **帧应用（`js_background_service.c`）**。一个进程只有一个引擎，所以“多个应用
   同时运行”是协作式的：每个应用在顶层注册 `sys.frame(fn, periodMs)`，服务在主
   循环和上一条的 tick 里按各自的周期 `jerry_call()` 它们的回调，调用前后做上下文
   切换（句柄表、回调表、音频/视频的脚本级状态都按 owner 分开）。隐藏的应用只是
   不再加载它的屏幕，帧照跑。
5. **错误隔离**。语法错误、未捕获异常只打印到控制台并返回 -1，不会影响
   RTOS；引擎致命错误（堆损坏等）走 `wsn_system_exit(1)`：PC BSP 的实现是
   刷新控制台后 `exit(1)`，MCU 上的默认实现是停住当前任务。

---

## 5. 脚本里能用什么

| API | 说明 |
|---|---|
| `console.log(...)` | 打印任意个值，值之间空格分隔，结尾换行 |
| `os.uptime()` | 开机以来的毫秒数（`wsn_get_msec()`） |
| `os.sleep(ms)` | 睡眠 ms 毫秒，让出 CPU；参数非法抛 `TypeError` |
| `os.engine()` | 引擎版本字符串，如 `"JerryScript 3.0.0"` |
| `os.audio.available()` | 喇叭设备 `/vbus/speaker` 是否可用（首次调用时才打开设备） |
| `os.audio.play(path[, loop])` | 播放设备文件系统里的 WAV，返回 `true/false`；`loop` 为 `true` 时循环播放 |
| `os.audio.stop()` | 停掉当前声音，丢弃已排队的缓冲 |
| `os.audio.seek(ms)` | 把正在循环播放的 WAV 挪到第 `ms` 毫秒（按文件长度取模 —— 几秒的循环素材也能对应上播放器里的长曲目位置）；返回 `true/false`。只在 `play(path, true)` 之后有效，下一轮循环仍从曲目开头开始 |
| `os.audio.tone(hz[, ms])` | 蜂鸣音，默认 150 ms |
| `os.audio.busy()` | 还有声音在播时返回 `true`；**循环播放要靠每帧调用它来补数据** |
| `os.audio.volume([percent])` | 读 / 设音量（0..100），返回当前值 |
| `os.video.available()` | 视频设备 `/vbus/video` 是否可用（首次调用时才打开设备） |
| `os.video.open(canvas, path[, autoplay])` | 把画面缩放进 `lv.canvas` 的尺寸，打开并播放；`autoplay === false` 时解出第一帧就停在暂停（不占音频通道）；返回 `true/false` |
| `os.video.open(canvas)` | 只换画布，不重开片源（接管后台还在放的那一段） |
| `os.video.tick()` | 播放循环里每帧调一次：拷新帧 + 给画布打脏标记 + 把 PCM 泵进喇叭 |
| `os.video.play()` / `pause()` / `seek(ms)` / `stop()` | 播放控制 |
| `os.video.info()` | `{ width, height, srcWidth, srcHeight, duration, fps, audio }`，每次现问设备 |
| `os.video.status()` | `{ position, duration, playing, eos, frames, audioBytes }` |
| `os.video.playlist([paths])` | 隐藏后台时由宿主照着连播的顺序；`[]` 清空 |
| `os.video.path()` | 设备里现在放的那一段（没有则 `""`） |
| `os.video.close()` | 卸载片源，把设备交还 |

`sys` 对象不在这里：它由系统框架（`sys_framework/sys_bindings.c`）在引擎启动
时注入，是**宿主自己的** API（时间、toast、返回键、应用生命周期、`sys.frame()` 等）。
心率这类产品数据不在框架里，是产品用 `sys_bindings_add_number("hr", fn)` 注册进
`sys` 对象的（手表见 `app/watch/watch_sensors.c`）。帧应用、
隐藏后台、音频 focus 仲裁的完整说明见
[SYS_FRAMEWORK.md 2.3](SYS_FRAMEWORK.md#23-后台运行结束应用还是隐藏后台)。

语言层面是 **ES5.1 完整支持 + 大部分 ES2025**（`let/const`、箭头函数、
`Promise`、模板字符串、`Map/Set`、TypedArray、`JSON`、正则等），受
`JERRY_GLOBAL_HEAP_SIZE` 限制。

### 5.1 应用从文件系统加载

脚本不是按宿主机路径直接 `fopen` 的，而是统一走 `port/fs/` 的 `fs_*()` 接口。
PC 模拟器的后端（`fs_backend_pc.c`）把**项目根目录下的 `fs_win32/`** 当作设备
卷挂载：

```
fs_win32/                     <- 模拟的设备存储（可整个拷到 SD 卡 / flash）
  apps/
    js_demo.js                <- wsnOS.exe js
    ui.js                     <- wsnOS.exe jsui
    hello.js                  <- wsnOS.exe js apps/hello.js
```

`js_app_load()`（`third_party/os_port/js/js_app.c`）的查找顺序：

1. 命令行给的路径，如 `apps/hello.js`；不含 `/` 时再试 `apps/<名字>`
2. 该 demo 的默认应用：`apps/js_demo.js`（`js`）或 `apps/ui.js`（`jsui`）
3. `apps/` 里按名字排序的第一个 `*.js`
4. 挂载卷根目录下的扁平文件（`js_demo.js` / `ui.js`，兼容旧的分发包）
5. 调用方内嵌的脚本（`app/test/js_demo.c` / `app/test/js_ui_demo.c`，仅在 1~4 都失败时）

所以往 `fs_win32/apps/` 里丢一个新 `.js`，直接
`wsnOS.exe js my_app.js` 就能运行，不需要改 C 代码、不需要重新编译。
路径里的 `..` 会被 `fs.c` 拒绝，脚本跑不出挂载根目录。

`wsnOS.exe fs` 可以查看卷内容和读写自检：

```
[fs] root: fs_win32
  /apps (3 entries)
    - hello.js                     531 bytes
    - js_demo.js                  1591 bytes
    - ui.js                       2451 bytes
[fs] write/read round trip: OK (26 bytes)
```

MCU 上把 `fs_backend_pc.c` 换成基于 FatFs 的后端
（`fs_backend_fatfs_example.c` 是模板），上层 `js_app.c`、demo 都不用改。

### 5.2 声音：`os.audio`

`os.audio` 是脚本里唯一直接摸硬件的 API，但脚本自己也看不见硬件：它只给一个
**设备文件系统里的路径**，`js_bindings_audio.c` 把这个对象翻译成对 BDD 设备
`/vbus/speaker` 的 `bdd_spk_*()` 调用。设备在第一次用到时才打开，整个引擎
会话共用；引擎销毁时（`js_bindings_deinit()`）自动停止并关闭。

```js
/* 循环播放一首曲子，UI 循环里每帧问一次 busy() */
if (!os.audio.play('watch/apps/music/audio/star.wav', true)) {
  console.log('没有声卡或文件缺失，静音运行');
}

while (!sys.exited()) {
  os.audio.busy();          /* 循环播放的“DMA 半满中断”：不调就只有一遍 */
  lv.update();
  os.sleep(33);
}

os.audio.stop();
```

要点：

- **异步**：`play()` 在混音器还在播的时候就返回了。要等播完就轮询
  `busy()`；`tone()` 同一次只响一个，新的声音会顶掉旧的。
- **循环要有人喂**：`play(path, true)` 由驱动在队列快空时重新排队，而“什么时候
  快空”只有 `busy()`/`stop()` 这类调用进来时才检查。纯 UI 小程序无所谓（本来
  就每帧刷新），没有循环的脚本不要指望它自己一直响。
- **后台归宿主调度**：隐藏之后谁用喇叭由 `sys_sessions_tick()` 决定——前台
  应用**正在出声**时后台静音，只是在屏幕上、不出声的应用不算，其余按“最近隐藏”
  排序，队首的那个响。曲目路径记在会话里（`js_bindings_audio_track()`），被挤
  下去的会话停在原处但保留 claim，轮到它时 `js_bindings_audio_play_track()` 从头
  重放；一次性音效不重放。前台第一次出声时，`play()`/`tone()` 先回调
  `js_bindings_audio_claim()`，宿主在声音入队之前就把后台停掉（claim 保留）。
  脚本再启动时，设备还在放自己的曲子就 `js_bindings_audio_adopt()`（`busy()` 为
  真），否则它看到的是已经静音的喇叭，该重新 `play()`。
- **失败不抛异常**：没有声卡、文件不存在、格式不支持都只是返回 `false`，
  脚本照常跑（手表上这一点很重要）。唯一的异常是参数类型错（`TypeError`）。
- 路径越界（`..`）由 `fs.c` 拒绝；超过 `FS_MAX_PATH` 的字符串直接判失败。

### 5.3 视频：`os.video`

`os.video` 和 `os.audio` 是同一种结构：脚本只说"播哪个文件"，参数翻译成对
BDD 设备 `/vbus/video` 的 `bdd_vid_*()` 调用（设备细节见
[BDD_VIDEO.md](BDD_VIDEO.md)）。**它只往 `lv.canvas` 里写像素**，没有画布就
什么也看不见；声音则借 `os.audio` 的喇叭句柄送进 `/vbus/speaker`，所以同一
时刻只有一个混音器持有者。

```js
if (!os.video.available()) {
  console.log('这台机器没有视频设备，静音运行');
}

var canvas = lv.canvas(33, 76, 400, 268);   /* RGB565，宽高随你 */
/* 第三参 false：打开后停在首帧（默认暂停），用户按播放才动 */
if (!os.video.open(canvas, 'watch/apps/video/clips/demo.mp4', false)) {
  console.log('打不开');
}
var info = os.video.info();                 /* 实际输出尺寸要开了才知道 */

while (!sys.exited()) {
  os.video.tick();                          /* 拷帧 + 打脏标记 + 泵 PCM */
  var st = os.video.status();
  if (st && st.eos) {
    os.video.seek(0);                       /* 或者换下一个片源 */
    os.video.play();
  }
  lv.update();
  os.sleep(16);
}
os.video.close();                           /* 交还设备 */
```

要点：

- **画布尺寸决定画面尺寸**：`open()` 把画布大小当作"框"交给设备，设备按源
  分辨率解码、按比例缩进框里（`info.width × info.height` 才是真正用到的
  像素，可能比画布小，余下是黑的）。想换尺寸就重建画布再 `open()`。
- **`info()` 要现问、画布宁大勿小**：设备在 LOAD 之后可能因为真正的媒体类型
  到了再微调几像素（MPEG-TS 常见），`info()` 每次都向设备现问，拿到的才是
  当前值；`GRAB` 遇到装不下的画布会裁掉放不下的行列（不报错），但差太多时
  画面就只剩一角。别拿 LOAD 时的快照去建画布。
- **每帧都要 `tick()`**：它一次做完三件事，少调一次就少一帧、也会断声音；
  解码在设备自己的线程里跑，`tick()` 本身只是两次内存拷贝。
- **后台由宿主代喂**：小程序被隐藏后引擎销毁，但如果之前
  `js_bindings_video_keep_alive(1)` 被置位，`js_bindings_video_deinit()` 只忘掉
  画布、保留设备和片源；`sys_sessions_tick()` 每圈调
  `js_bindings_video_tick_bg()` 只泵 PCM，
  并拿设备状态（`eos` / `playing`）判断片子是否还活着——**不能**用“喇叭忙不忙”
  判断，因为后台的 PCM 就是 tick 自己喂的，队列一空就会误判为播完。片尾或会话
  被移除时 `js_bindings_video_halt()` 卸载并关闭设备。
- **后台连播靠 `playlist()`**：脚本被停掉以后没人开下一段，所以 `tick_bg()`
  看到 `eos` 就按 `os.video.playlist([...])` 的顺序自己 `LOAD` + `PLAY`
  （单条清单 = 单片循环，全部打不开 = 收摊并摘绿点）。清单不是脚本状态，
  要跨引擎留着，因此存在 C 侧，`halt()` 时清空。
- **优先级会冻结片源**：前台应用在出声、或者别的后台会话排在前面时，tick 不泵
  PCM，而是 `js_bindings_video_suspend_bg()` 把片源暂停（画面和声音一起停在
  原位，清单也不前进），轮到自己时 `resume_bg()` 解冻继续。点回视频图标时
  `prepare_open()` 先解冻，所以脚本 `adopt()` 看到的是真实播放状态。
- **喇叭格式归视频调**：混音器同一时刻只有一种格式，`os.audio` 放 WAV 会把它
  切到文件自己的采样率。`video_use_audio_format()` 在完整 `open()`、`open(canvas)`
  采纳、后台换段和 `resume_bg()` 解冻时把格式调回解码器的 22050 Hz，
  `video_pump_audio()` 每次写之前也确认一遍（相同格式驱动直接返回）。否则被
  `os.audio` 改过格式以后再回来，PCM 会按错误的速度播出。切换格式会清掉混音器
  里排着的样本（包括后台的曲目），所以 `video_pump_audio()` 在写第一批 PCM 之前
  先 `js_bindings_audio_claim()`：前台把通道连同后台的 claim 一起接过来，后台
  不会因为队列被清空而被误判成“播完了”。没有 PCM 可写的片源（暂停、放完）不
  调格式、也不 claim，后台可以照常放着。
- **回来时先看 `path()`**：后台可能已经换过片源，`sys.background()` 记下的
  片号/位置不一定对。先 `os.video.path()`，还有片源就直接
  `open(canvas)`（只交画布、不重开），音画不断；`path()` 为空才按记录重开
  并 `seek()`。`video/main.js` 里的 `adopt()` 就是这段。
- **`tick()` 返回布尔**：有新帧拷进画布时为 `true`（60 Hz 的循环里播 30 fps
  的片子时一半是 `false`，这是正常的）。
- **打开即暂停（`autoplay === false`）**：设备要真正解码才能吐出第一帧，所以
  打开后先让它跑几帧；这期间 `video_pump_audio()` 只把 PCM 抽出来丢掉、**不占
  音频通道、不重调混音器**，免得一个还没出声的片段把后台正在放的音乐打断。
  第一帧拷进画布之后立刻 `bdd_vid_pause()`，画面停住、位置停在 0。之后
  `play()` 才 claim 通道并按解码器格式重调混音器。
- **直播流**：`info().duration == 0`，`status().duration` 可能一直是 0，
  进度条要按"直播"处理；`seek()` 返回 `false`。
- **失败不抛异常**：设备不存在、文件打不开、格式不支持都只是 `false`。
- **画布会盖住压在它上面的控件**（第 10.5 节），片名之类的文字放在画布外面。

`fs_win32/watch/apps/video/main.js` 是一个完整的小程序：片单、进度条、点击
播放/暂停、左右滑动快进快退、上下滑动换片、放完自动下一段。

在脚本里新增/修改 API 见 `third_party/os_port/js/js_bindings.c` 的 `js_bindings_init()`
（`console` / `os` 本身），设备类 API 放在自己的文件里，如
`js_bindings_audio.c`、`js_bindings_lvgl.c`，照着 `os_uptime` 的模式注册即可。

---

## 6. 移植到 MCU

第一版的目标是"PC 验证 + MCU 预留"。移植时只需要：
1. 用板级代码替换 `js_hal_pc.c`（下面是模板）；
2. 在 BSP 里提供 `port/wsn_services.h` 的强符号实现（控制台 / 墙钟 / 时区 / 退出）；
3. 把 `fs_backend_pc.c` 换成 FatFs 后端。

### 6.1 替换 HAL

以 `third_party/os_port/js/js_hal_mcu_example.c` 为模板（例如
`port/bsp_stm32/js_hal_stm32.c`），实现 7 个函数。它们全部是 wsnOS 通用
接口的薄封装，**不需要也不允许**直接操作 UART 寄存器、RTC 或 malloc：

| 函数 | 裸机建议实现 |
|---|---|
| `write` | `wsn_console_write(data, len)`；BSP 里把它接到 UART / RTT，按长度输出，不要假设字符串以 `\0` 结尾 |
| `sleep_ms` | `wsn_sleep(MSEC2TICKS(ms))`，必须让出 CPU |
| `uptime_ms` | `wsn_get_msec()`（SysTick 中断保证脚本死循环时它仍在前进，看门狗才有可能触发） |
| `unix_time_ms` | `wsn_get_unix_msec()`；BSP 有 RTC 就用 RTC，没有就返回 0（Date 从 1970 开始） |
| `local_tza_min` | `wsn_get_tz_offset_min()`，或固定时区偏移（如东八区返回 480） |
| `mem_alloc/free` | `wsn_mem_alloc` / `wsn_mem_free`（记得放大 `CONFIG_MEM_SIZE`） |

脚本文件**不经过 HAL**：`js_app.c` 和 `jerry_port.c` 统一用 `fs_*()` 从挂载卷
读取，把 `fs_backend_pc.c` 换成 FatFs 后端即可。

同时 **不要再编译 `js_hal_pc.c`**，并在 `third_party/os_port/js/` 之外提供
`js_hal_get()`（模板文件里有完整示例）。

> PC 模拟器的 `js_hal_pc.c` 已经是这个思路：`write` → `wsn_console_write`，
> 时间 → `wsn_get_unix_msec` / `wsn_get_tz_offset_min`，内存 →
> `wsn_mem_alloc/free`，脚本文件缓冲也走同一个池（模拟器下
> `CONFIG_MEM_SIZE` = 8 MB，裸机仍是 10 KB）。

### 6.2 引擎配置

```c
-DJERRY_GLOBAL_HEAP_SIZE=64      /* 按 RAM 调整，单位 KB */
-DJERRY_MODULE_SYSTEM=0
-DJERRY_VM_HALT=1
-DJERRY_NDEBUG=1
/* 空间紧张时按需关闭： */
-DJERRY_BUILTIN_REGEXP=0
-DJERRY_BUILTIN_TYPEDARRAY=0
-DJERRY_BUILTIN_DATE=0
-DJERRY_BUILTIN_JSON=0
```

- 默认完整 builtins：约 **150–200 KB Flash**、**64–512 KB RAM**（含引擎堆）
- 引擎堆大小决定能创建多少对象；不够时表现为 `JERRY_FATAL_OUT_OF_MEMORY`
- `jerry_port_fatal()` 调用 `wsn_system_exit(1)`；默认实现（无 BSP 覆盖时）
  停住当前任务，PC BSP 则是 `exit(1)`。产品里可在 BSP 中改为看门狗复位

### 6.3 任务栈

`app/test/js_demo.c` 给 JS 任务分配 256 KB fiber 栈（PC）。裸机上按解析器递归
深度给 **8–16 KB** 起步，用高水位/栈填充检查后再收紧；不要只给 1–2 KB。

### 6.4 预编译脚本（可选）

JerryScript 支持把脚本编译成 snapshot，省去启动时的解析时间和解析器代码：

```bash
jerry-snapshot generate -o demo.snapshot demo.js
```

引擎侧用 `jerry_parse_and_snapshot()` / `jerry_exec_snapshot()` 加载。
本移植暂未接入，属于后续优化项。

---

## 7. 限制与注意事项

| 限制 | 说明 |
|---|---|
| 单实例、单线程 | 引擎全局状态；不要从多个任务同时调用。“多个应用同时运行”靠帧应用服务协作式调度（§4 第 4 条），同一瞬间仍只有一个脚本在执行 |
| 同步执行 | 一个脚本跑完才返回；没有事件循环/定时器回调（需要可加 `os.setTimeout` 绑定）。手表框架用 `sys.frame()` 提供了等价的帧回调 |
| 帧应用上限 | 6 个槽位（`JS_BG_MAX_APPS`）；超出时先结束最久没用的**预加载**应用（一级页面给你备着界面的那些），没有才动真正的后台应用。常驻应用占内存（屏幕、画布），堆要留余量 |
| 后台 UI | 后台期间 `lv.*` 的写操作由框架旁路（创建/删除/回调照常）；声音按通道仲裁，被拒的 `os.audio.play()` 返回 `false` |
| 无 ES module | `JERRY_MODULE_SYSTEM=0`，`import/export` 不可用 |
| 无文件系统 API | 脚本只能访问 `console` / `os`；脚本文件由 demo 经 `fs_*()` 加载后交给引擎 |
| 无网络 | 未提供 socket 绑定 |
| 看门狗依赖 VM 回调 | 只检查**反向跳转**；极少数无循环的长直线代码不会触发，属于可接受误差 |
| PC 上不会"热重载" | 修改脚本后重新运行 `wsnOS.exe js` 即可；引擎每次启动重新解析 |

安全提示：JerryScript 不是安全沙箱。只运行可信脚本；不要把任意用户输入
直接交给引擎，除非你能接受脚本耗尽 CPU/RAM（看门狗只处理 CPU 时间）。

---

## 8. 更新 JerryScript

见 [third_party/jerryscript/README.md](../third_party/jerryscript/README.md)。
要点：用官方 `tools/amalgam.py` 生成单文件版本，然后对照新版
`jerryscript-port.h` 检查 `third_party/os_port/js/jerry_port.c`（port API 跨大版本会变）。

---

## 9. 许可证

JerryScript 采用 Apache License 2.0，见
[third_party/jerryscript/LICENSE](../third_party/jerryscript/LICENSE)。
本仓库对引擎源码未做修改，只新增 HAL、port、绑定和 demo。

---

## 10. 与 LVGL 结合（`jsui` demo）

`wsnOS.exe jsui` 把 LVGL 交给 JavaScript：界面控件由脚本创建、刷新，
点击事件回调也是 JavaScript 函数。需要 `LVGL=1` 且 `JS=1`（默认即是）。

```bat
output\wsnOS.exe jsui
```

![JS + LVGL](jsui_demo.png)

脚本 `fs_win32/apps/ui.js`（由 `wsnOS.exe jsui` 通过文件系统加载）的核心就是
这样一段：

```js
lv.init();                                   /* demo 已经初始化过，幂等 */
var title = lv.label("JavaScript + LVGL", 40, 26);
lv.set_text_color(title, 0x0891b2);

var clicks = 0;
var btn = lv.button("Click me", 40, 130);
lv.on(btn, "click", function () {            /* LVGL 事件 → JS 回调 */
    clicks++;
    lv.set_text(btn, "Clicks: " + clicks);
});

while (true) {
    lv.update();                              /* 一次 lv_timer_handler */
    os.sleep(16);                             /* 把 CPU 让给其它任务 */
}
```

### 10.1 脚本 API

| API | 说明 |
|---|---|
| `lv.init()` | 初始化 LVGL + 800x480 窗口；重复调用无副作用 |
| `lv.update()` | 跑一次 `lv_timer_handler()`，返回下次建议的等待毫秒数；顺带给看门狗续期 |
| `lv.label(text, x, y)` | 在活动屏幕上建标签，返回句柄（`x/y` 可省略） |
| `lv.button(text, x, y)` | 建按钮（内含居中标签），返回按钮句柄 |
| `lv.panel(x, y, w, hgt, rgb[, radius])` | 纯色圆角方块；默认**不接收点击**，只当图形用 |
| `lv.image(path, x, y[, w, hgt[, radius]])` | 从设备文件系统加载位图（`lv.set_image(h, path)` 换图） |
| `lv.canvas(x, y, w, hgt)` | RGB565 画布，`os.video` 的帧就画在里面（见 5.3 / 10.5） |
| `lv.scroll(x, y, w, hgt[, rgb[, radius]])` | 可拖动滚动的容器；之后 `lv.parent(h)` 建的控件放进去 |
| `lv.arc(x, y, size, width, rgb, rgb_bg)` | 圆环进度（`lv.set_value(h, 0..1000)`） |
| `lv.parent(h)` | 下一个控件建在哪个父对象里（`0` = 活动屏幕） |
| `lv.screen()` | 活动屏幕的句柄 |
| `lv.set_text(h, text)` | 改标签文字；对按钮会自动改它里面的标签 |
| `lv.set_pos(h, x, y)` | 移动控件 |
| `lv.set_size(h, w, hgt)` | 设置控件尺寸 |
| `lv.align(h, "center" \| "top_mid" \| "left_mid" \| …, [dx, dy])` | 相对父对象对齐，省得自己算坐标 |
| `lv.set_color(h, 0xRRGGBB)` | 背景色 |
| `lv.set_gradient(h, 0xRRGGBB[, "ver" \| "hor"])` | 双色渐变，另一种颜色来自 `set_color` |
| `lv.set_text_color(h, 0xRRGGBB)` | 文字颜色 |
| `lv.set_border(h, width, 0xRRGGBB)` | 描边 |
| `lv.set_radius(h, r)` | 圆角 |
| `lv.set_opa(h, 0..255)` | 整个控件的透明度 |
| `lv.set_scale(h, percent)` | 绕中心缩放（`94` / `100` 做按压反馈） |
| `lv.set_hidden(h, on)` | 隐藏但不删除 |
| `lv.set_value(h, v)` | 圆环进度 0..1000（`lv.arc()` 默认只显示、不吃触摸；要交互请 `lv.set_clickable(h, true)`） |
| `lv.scroll_to(h, x, y)` | 直接跳到某个滚动位置 |
| `lv.set_font(h, px)` | 字号，主界面里可用 14 / 20 / 28 / 48（Montserrat）；手表另有命名 CJK 字体 `"cjk16"` / `"cjk22"` |
| `lv.gesture()` | 在 `"gesture"` 回调里取方向：`"up"` / `"down"` / `"left"` / `"right"` |
| `lv.set_angle(h, deg[, px, py])` | 顺时针旋转 `deg` 度，绕控件内的 `(px, py)` 点（默认中心）旋转；`deg` 可为小数（0.1° 分辨率） |
| `lv.set_clickable(h, on)` | 让 `lv.panel()` 的图形接收点击，配合 `lv.on(h, "click", fn)` |
| `lv.on(h, event, fn)` | 注册事件：`"click"` / `"press"` / `"release"` / `"move"` / `"long"` / `"change"` / `"gesture"`。`"click"` 只在按下到松开几乎没动（≤ 10 px）时触发，滑动不会被当成点击；`"move"` 在按住并移动期间连续触发。**`"press"` / `"move"` / `"release"` 必须返回布尔值**（硬性规范）：`true` = 交给外层（父控件 → 页面 → 框架），`false` = 归我，外层不再处理。不返回按 `false` 处理并打印提醒 —— "不表态"会让框架和应用同时处理同一下。回调参数是 `(x, y)`（手指当前位置，屏幕坐标），和 `lv.pointer_x()/pointer_y()` 返回的是同一个点 |
| `lv.pointer_x()` / `lv.pointer_y()` | 手指此刻的屏幕坐标；在 `"press"` / `"move"` 回调里用它算拖动位置 |
| `lv.del(h)` | 删除控件 |
| `lv.clear()` | 删除脚本在活动屏幕上建的所有控件 |

句柄是普通数字（指向内部 128 项的表），可以存在变量、数组里。

### 10.2 运行模型

```
js_ui_task（优先级 5，256 KB fiber 栈）
  js_bindings_lvgl_setup()   lv_init() + 打开 /vbus/lcd（建窗口并启动 lcd_pump）
                             + 打开 /vbus/touch
  js_engine_init()           注册 console / os / lv
  js_engine_run(script)      ← 脚本自己的 while 循环驱动 lv.update()
  js_engine_deinit()         释放引擎堆和 JS 回调
  lv_timer_handler() 循环     脚本结束后窗口仍然可交互
```

- **LVGL 只在这一个任务里被调用**，和 `lvgl` demo 的约束相同；窗口消息由
  `/vbus/lcd` 驱动的 `lcd_pump` 这个 wsnOS 任务处理
  （`bdd/bdd_lcd/`，不启动原生线程），渲染和控件逻辑仍在 RTOS 任务里。
  tick/延时/内存同样是 wsnOS 接口
  （`wsn_get_msec` / `wsn_sleep` / `wsn_mem_alloc`）。
- **事件回调在 `lv.update()` 内部被调用**，也就是脚本正在执行的同一个任务，
  不需要加锁；回调里再调用 `lv.set_text()` 等 API 是安全的。
- **看门狗续期**：`os.sleep()` 和 `lv.update()` 都会把 5 秒窗口重新拉满，
  所以 UI 事件循环可以一直跑；只有真正不让出 CPU 的脚本（比如
  `while (true) {}`）才会在 5 秒后被中止，任务继续存活。
- **关窗即退出**：`lv.update()` 轮询 `lv_port_display_closed()`，窗口关闭后
  打印 `[js] LVGL window closed, exiting`，经 `wsn_console_flush()` +
  `wsn_system_exit(0)` 退出（与 `lvgl` demo 一致）。

### 10.3 扩展绑定

照 `third_party/os_port/js/js_bindings_lvgl.c` 里 `lvjs_set_color` / `set_fn` 的模式加函数，
再用 `js_bindings_lvgl_init()` 里的 `set_fn(lv, "名字", 函数)` 注册即可。
新增的控件句柄必须走 `handle_value()` 登记，删除时走 `obj_forget()`，
否则句柄表或事件表会泄漏。

### 10.4 限制

| 限制 | 说明 |
|---|---|
| 同步事件循环 | 没有 `lv.timer` / `lv.anim` 绑定；动画自己用 `os.sleep` + `lv.set_pos` 做 |
| 控件种类 | label / button / panel / image / canvas / scroll / arc；slider、chart 等按 10.3 自行添加 |
| 句柄上限 | 控件句柄 384 个（`LVJS_MAX_OBJS`）；JS 事件回调按需增长，没有固定上限 |
| 只能用于 `jsui` | `js` demo 不初始化 LVGL，脚本里的 `lv` 不存在 |
| 关闭窗口会退出进程 | 与 `lvgl` demo 相同，这是 Win32 驱动销毁显示后的安全做法 |

### 10.5 画布与其它控件的关系

`lv.canvas()` 建的是一个 RGB565 的 `lv_image`，`os.video` 每帧把解码结果直接
拷进它的缓冲，然后 `lv_obj_invalidate()` 一下。实测有两点和直觉不一样，写
视频界面时要记住：

1. **有帧在流动时，画布盖在兄弟控件上面。** 创建顺序、`lv.parent()` 的归属、
   之后再怎么 invalidate 都不影响——只要画布每帧重绘，它那块矩形就把别的
   控件压住了。暂停（不再 `tick()`）之后再 invalidate 一次，被盖住的控件就
   回来了。当前的做法是把片名、状态这类文字放在画布**外面**，不要在画布里
   叠控件。
2. **画布大小 = 画面大小的上限。** 设备按画布尺寸做等比缩放，`os.video.info()`
   返回真正用到的 `width × height`，可能比画布小（比如 400x268 的画布放 4:3
   素材，实际用 360x268）。

画布缓冲是 `lv_draw_buf_create()` 分配的，归绑定自己管：`lv.del(canvas)` 时
会一起释放，脚本不要自己碰像素。
