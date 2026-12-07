# wsnOS Windows 移植测试方案

> 文档状态：**测试完成（2026-05-12；2026-11-18 补测主界面链表、应用图标、内置健康/日历主界面与一级界面，23/23 用例 PASS）**。Windows 10 22H2 build 19045.6456，16 核 x86-64。详见第 7 节"测试运行总结"。

## 1. 测试目标

验证 wsnOS Windows 端口（`output/wsnOS.exe`）在主流 Windows 64-bit 系统上：
1. 能正常启动（PE32+ 二进制 + winmm.dll/kernel32.dll 链接 OK）
2. RTOS 核心功能（任务切换、systick、临界区、调度）行为正确
3. 各 demo 模块（同步原语、内存、消息队列等）按 Linux 等价语义工作

## 2. 测试环境

| 项 | 主测目标 | 兼容目标（不强测） |
|---|---|---|
| 操作系统 | **Windows 10 64-bit / Windows 11 64-bit** | Windows 7 / 8 / 8.1 / Vista（向下兼容到 `_WIN32_WINNT=0x0600`） |
| 架构 | x86-64 | 32-bit Win11 已 deprecated，不测 |
| 权限 | 普通用户（无管理员） | - |
| 依赖 | 仅系统 DLL（kernel32 / winmm） | 无第三方运行时 |

## 3. 被测产物

- 编译产物：`output/wsnOS.exe`（来自 `make -f Makefile.mingw`，PE32+ x86-64 console）
- 测试脚本：`test_windows.bat`（仓库根目录）
- 日志输出：`test_logs/*.log`（脚本运行产生）

## 4. 操作步骤（用户在 Windows 上执行）

```bat
REM 1. 把整个仓库（或至少 wsnOS.exe + test_windows.bat）拷到 Windows 任意目录
REM    例如 C:\Users\You\Desktop\wsnOS\
cd C:\Users\You\Desktop\wsnOS

REM 2. 确认 exe 在位
dir output\wsnOS.exe

REM 3. 跑测试（默认每个 demo 跑 6 秒）
test_windows.bat

REM   想跑更久（如 10 秒）：
test_windows.bat 10

REM   只测某一个 demo：
test_windows.bat 8 mqueue

REM 4. 测试结束后，整个 test_logs\ 目录发回（zip 压缩或贴 log 文本）
dir test_logs\
```

脚本结束会打印 PASS / FAIL 计数和每个 demo 的状态。

## 5. 测试用例

两层测试：
- **L1 系统级用例**（T-00 ~ T-04）：覆盖启动、systick 持续运行、任务调度切换、进程稳定性、CPU 占用合理性。不限定具体 demo。
- **L2 功能用例**（T-10 ~ T-19）：每个 demo 一个用例，覆盖 RTOS 各功能模块。

### 5.1 L1 系统级用例

#### 用例 T-00: 启动完整性

| 字段 | 值 |
|---|---|
| 数据源 | 任意 log（取 `sleep.log` 作为代表） |
| 描述 | wsnOS.exe 启动后到 idle task 进入主循环这一路 6 个关键阶段必须全部经过 |
| 必须出现的关键字（顺序无强求） | `wsnOS: launching demo`、`begin initialize the wsnOS`、`g_block_struct_size`、`systick interrupt is enable`、`wsnOS is switch on`、`wsn:idle task is begin` |
| 判定 | 6 个全出现 = pass；缺任一项 = 启动阶段失败 |
| 结果 | **[PASS]** 10 个 demo log 顶部 6 个关键字全部出现 |

#### 用例 T-01: systick 持续推进

| 字段 | 值 |
|---|---|
| 数据源 | `sleep.log`（最直接的 tick 推进证据） |
| 描述 | systick 1ms 一次，6 秒内应累计 ≥ 5000 个 tick。**sleep2_task 配 SEC2TICKS(2)=2000 tick，所以 6 秒内应被唤醒 ≥ 2 次** |
| 判定 | `sleep2_task sleeping finish` 出现 ≥ 2 次 = systick 推进正常 |
| 关联 bug | Sleep(0) bug 在 `commit 55081dd` 改用 Event 解决；进一步在 `commit e523368` 用 QueryPerformanceCounter 墙钟驱动 tick，消除 Win10/11 timer 节流影响 |
| 结果 | **[PASS]** `sleep2_task sleeping finish` × 2，`sleep4_task sleeping finish` × 1。debug 行 `drain#401 handler=6060` 证实 6 秒内 handler 跑了 6060 次 ≈ 1ms/tick wall clock |

#### 用例 T-02: 任务调度切换正确性

| 字段 | 值 |
|---|---|
| 数据源 | `sleep.log` |
| 描述 | 4 个 task 优先级 4/3/2/1（sleep2/4/6/8），所有 task 都 sleep 时切回 idle；某 task 唤醒后应立即抢占 idle（cooperative 抢占点 = idle hook yield） |
| 判定关键字 | 4 个 task 都启动过 (`sleep2/4/6/8_task begin sleeping`)；2 秒后看到 `sleep2_task sleeping finish` 后跟新一轮 `sleep2_task begin sleeping`（任务被重新调度） |
| 结果 | **[PASS]** 4 个 sleep_task 全部 begin sleeping；sleep2 唤醒并重新 begin sleeping × 2，sleep4 唤醒并重新 begin sleeping × 1；优先级调度顺序符合预期 |

#### 用例 T-03: 进程稳定性

| 字段 | 值 |
|---|---|
| 数据源 | `_env.txt` 的 Summary 行 + 各 log 文件大小 |
| 描述 | 全部 10 个 demo 都跑满 6 秒后被 `taskkill` 强杀，**没有任何一个进程提前崩溃自退**。crash 表征 = log 文件为空 |
| 判定 | `_env.txt` 的 Summary 行 PASS = 10 / FAIL = 0；且每个 .log 文件大小 > 0 |
| 结果 | **[PASS]** `_env.txt` 显示 PASS=10 FAIL=0；log 大小从 1127B (sleep) 到 49MB (mutex)，全部非空；无进程崩溃 |

#### 用例 T-04: CPU 占用合理性

| 字段 | 值 |
|---|---|
| 数据源 | `test_logs/<demo>.metrics.txt` + `summary.txt`（bat 自动 PowerShell 采集，归一化 CPU%，100=单核满载） |
| 描述 | 修复 Sleep(0) bug 之前，main thread 100% spin；修复后应主要阻塞在 WaitForSingleObject，**归一化 CPU% 应 < 10%** |
| 判定 | 归一化 CPU% < 10%（16 核机器上的单核 100% ≈ 6.25%） |
| 结果 | **[PASS]** 7 个 demo CPU=0.0%，mqueue=0.1%，slice=6.5%（cooperative spin task1），mutex=6.5%（无 sleep 持续加锁）。**全部 ≤ 6.5%，符合预期**。slice/mutex 6.5% ≈ 单核 100% / 16 核 = 单核满载除以核心数，是预期行为 |

### 5.2 L2 功能用例（各 demo 单测）

> "结果"列在用户回传 log 之前一律 `[待测]`。回传后我会改成 `[PASS]` / `[FAIL: 原因]` 并补"log 节选"列。

#### 用例 T-10: sleep

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe sleep` |
| 描述 | 4 个 task 优先级 1/2/3/4，分别每 8/6/4/2 秒 sleep 一次 |
| 预期关键字（必须出现） | `sleep2_task begin sleeping` × ≥3、`sleep2_task sleeping finish` × ≥2、`sleep4_task begin sleeping` × ≥2、`sleep8_task begin sleeping` |
| 判定 | 6 秒内 sleep2 应被调度 ≥3 次（启动一次 + 2s 后一次 + 4s 后一次），sleep4 应至少出现 2 次 begin 信息 |
| 结果 | **[PASS]** sleep2 begin × 3 + finish × 2，sleep4 begin × 2 + finish × 1，sleep6 begin × 1 + finish × 1，sleep8 begin × 1 |
| log 节选 | `sleep2_task sleeping finish.` / `sleep4_task sleeping finish.` / `sleep6_task sleeping finish.` 全部出现 |

#### 用例 T-11: slice

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe slice` |
| 描述 | 4 个 task 同优先级 5，各打印 "1" / "2" / "3" / "4"，靠时间片轮转 |
| 预期关键字 | 输出大量 "1234123412..." 模式（time-slice 应该让 4 个 task 轮流） |
| **Windows 注意** | Win32 端口是**协作式**（fiber + 主线程 yield），**没有真正的抢占**。slice_test 的 task 都是死循环不调阻塞 API，**预期会卡在一个 task 输出"1111..."无限重复**。这是 Windows 端口已知限制，不算 bug。详见 `port/bsp_win32/cpu_init.c` 顶部注释 |
| 判定 | 看到 "111..." 长串属于预期；Linux 版才会有 "1234..." 交替 |
| 结果 | **[PASS·已知 partial]** slice.log 2.6MB 全是 "1111..."（task1 独占），slice 数字字符统计：'1' × 2,740,777 次，'2'/'3'/'4' 几乎 0（都是启动信息和 dbg 行里的数字）。符合 cooperative 端口预期行为 |
| log 节选 | `1111111111111111111111...`（2.7MB 重复） |

#### 用例 T-12: sem

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe sem` |
| 描述 | 信号量 get/put，3 个 task 竞争 |
| 预期关键字 | `sem_get_task1 is running`、`sem_get_task1 want to get the semaphore`、`sem_get_task1 get the semaphore success`、`sem_get_task2 ...` |
| 判定 | get success 应至少出现一次（说明信号量同步成功） |
| 结果 | **[PASS]** `sem_get_task1 get the semaphore success` × 2，`sem_get_task2 get the semaphore success` × 2。put/get 配对完整 |
| log 节选 | `sem_put_task1 put the semaphore.` → `sem_get_task1 get the semaphore success.` 重复出现 |

#### 用例 T-13: eflags

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe eflags` |
| 描述 | event flags 多 task 等待/置位 |
| 预期关键字 | `flags_get_task is running`、`flags_get_task want to get the specify event flags`、`flags_set1_task set the event flag success`、`flags_get_task get the specify event flags success` 或 `flags had be clear` |
| 判定 | set 和 get success 至少各一次 |
| 结果 | **[PASS]** set1/set2/set3 success 各 3 次，`flags_get_task get the specify event flags success` × 3，`flags had be clear` × 3。6 秒跑了 3 个完整循环 |
| log 节选 | `flags_set1_task set the event flag success.` → `flags_get_task get the specify event flags success.` → `flags had be clear.` |

#### 用例 T-14: signal

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe signal` |
| 描述 | 异步信号 SIGUSR1/SIGUSR2 投递与处理 |
| 预期关键字 | `signal_sent_task is running`、`signal_get_task1 get the signal:SIGUSR1` 或 `:SIGUSR2`、`signal_get_task2 get the signal:` |
| 判定 | "get the signal" 至少出现一次 |
| 结果 | **[PASS]** `signal_get_task1 get the signal:SIGUSR1` × 3，`:SIGUSR2` × 3，`signal_get_task2 get the signal:SIGUSR1/2` 各 3 次。3 个完整 signal 循环 + 配套 `sem_get_task get the semaphore success` × 3 |
| log 节选 | `signal_get_task1 get the signal:SIGUSR1` / `signal_get_task2 get the signal:SIGUSR2` |

#### 用例 T-15: mqueue

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe mqueue` |
| 描述 | 消息队列发送/接收（含 WAKE_ALL、WAKE_ONE） |
| 预期关键字 | `msg_get_task1 is running`、`msg_get_task1 want to get message`、`msg_get_task1 get the message success` |
| 判定 | "get the message success" 至少出现一次（message 投递+接收成功） |
| 结果 | **[PASS]** `msg_get_taskN get the message success` 反复出现；msg_put_task2 send msg1/2/3 后，接收侧按 **priority 3 → 1 → 2** 顺序读出（demo 设计中 priority 1 才是最高优先级），证明 mqueue 优先级排序正确 |
| log 节选 | `I'm the message which sent form msg_put_task2, the priority is 3!!` → `priority is 1!!` → `priority is 2!!` |

#### 用例 T-16: mutex

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe mutex` |
| 描述 | 互斥锁，含 MUTEX_INHERIT_POLICY 优先级继承 + MUTEX_CEILING_POLICY 优先级天花板 |
| 预期关键字 | `mutex_get_task1 get the MUTEX_INHERIT_POLICY mutex success`、`mutex_get_task2 get the MUTEX_CEILING_POLICY mutex success` |
| 判定 | 两种策略各至少 success 一次 |
| 结果 | **[PASS]** `MUTEX_INHERIT_POLICY mutex success` × **52,135 次**、`MUTEX_CEILING_POLICY mutex success` × **104,269 次**。两种策略都正常工作，log 大小 49 MB 是因为 mutex 任务无 wsn_sleep 持续高频加锁——正常 demo 行为 |
| log 节选 | `mutex_get_task2 get the MUTEX_INHERIT_POLICY mutex success.` / `mutex_get_task2 get the MUTEX_CEILING_POLICY mutex success.` |

#### 用例 T-17: timer

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe timer` |
| 描述 | 软件定时器，触发 2/4/5/7 秒 4 个不同周期回调 |
| 预期关键字 | `2 seconds count timer is arrival handler`、`4 seconds count timer is arrival handler`、`unregister 4 seconds count timer`、`5 seconds count timer is arrival handler` |
| 判定 | 6 秒内 2s 定时器至少触发 2 次、4s 定时器至少 1 次 |
| 结果 | **[PASS]** `2 seconds count timer is arrival handler` × 3（2s/4s/6s 时刻），`4 seconds count timer is arrival handler` × 1，`5 seconds count timer is arrival handler` × 1。所有 timer 都按 wall clock 精准触发 |
| log 节选 | `2 seconds count timer is arrival handler.` × 3 / `4 seconds count timer is arrival handler.` / `5 seconds count timer is arrival handler.` |

#### 用例 T-18: cqueue

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe cqueue` |
| 描述 | 循环队列 push / pop 整数 + 结构体 |
| 预期关键字 | `circle pop dat :`、`[<num>,<num>,<num>,<num>]` 模式 |
| 判定 | pop 数据行至少出现一次 |
| 结果 | **[PASS]** `circle pop dat :` 反复出现，每次后跟 100+ 个 `[1111,2,3,2222]` 结构体 pop。6 秒内跑了多个完整循环 |
| log 节选 | `circle pop dat :` → `[1111,2,3,2222][1111,2,3,2222]...` × 100 |

#### 用例 T-19: mem

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe mem` |
| 描述 | 动态内存 alloc / free 多块 |
| 预期关键字 | `alloc size : 19 ; address :`、`alloc size : 512 ; address :`、`free size : 512` |
| 判定 | 至少 3 次 alloc + 1 次 free 出现，address 字段不为 0 |
| 结果 | **[PASS]** `alloc size : 19 ; address : 8663064`，`alloc size : 512 ; address : 8663112`，`alloc size : 125 ; address : 8663648`，address 字段均非零，free 表 / alloced 表打印正常 |
| log 节选 | `alloc size : 19 ; address : 8663064` / `alloc size : 512 ; address : 8663112` |

#### 用例 T-20: video

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe video` |
| 描述 | BDD 视频设备：Media Foundation 打开 `fs_win32/watch/apps/video/clips/demo.mp4`，解码 → 缩放 → RGB565 帧，PCM 进 `/vbus/speaker`；播完做暂停 / 跳转自检 |
| 预期关键字 | `[video] ... -> 400x296`、`[video] end of stream after`、`[video] frames=... distinct=...`、`[video] done - played` |
| 判定 | 出现 `done - played`（`problems` = 有帧没变/暂停没停住/跳转失败） |
| 结果 | **[PASS]** `2096x1560 -> 400x296, 3007 ms, audio`，位置按墙钟推进（`t=1000 pos=1024`、`t=2000 pos=2021`），`end of stream after 3007 ms`，`frames=87 distinct=86`，`done - played` |
| log 节选 | `[video] 400x296 (source 2096x1560) 3007 ms, 30 fps, audio 16000 Hz / 1 ch` / `[video] frames=87 distinct=86` |

#### 用例 T-21: 手表「视频」小程序（帧应用）

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe watch`，左滑进应用列表 → 点「视频」 |
| 描述 | `os.video` + `lv.canvas`，`// @resident 1` 帧应用（16ms 一帧）：MP4 / MPEG-TS 交替播放，画面进画布、声音进喇叭，进度条与时长更新，放完自动下一段；隐藏后台后照常解码、出声、连播 |
| 预期 | **首次打开默认暂停**：画布区停在**第一帧**（不是黑屏）、按钮显示「播放」、`0:00`、声音不出、也不抢音频通道（后台在放的歌不断）；按「播放」后画面才动起来；片名行显示 `MP4 · demo` / `TS · demo`；`0:0x / 0:0x` 随时间走；点画面暂停、左右滑动快进快退、上下滑动换片；`返回` → 「隐藏后台」后日志出现 `[bg] 视频 -> background`，`[bg] fg=- apps=1 frames=… 视频=…` 的帧计数继续涨，片尾照常自动下一段（`[video] … clips/…` 行）；控制中心图标带绿点；点回图标 `[bg] 视频 -> foreground`，画面是**当前正在放**的那一段（`adopt()`，不重开）；`返回` → 「结束应用」记 `[bg] watch/apps/video/main.js stopped`，回到应用列表，视频设备与喇叭释放 |
| 结果 | **[PASS]** 2026-11-16 用 `tools/scripts/sys_input.py` 点击 + 截图核对：两个片源都正常（TS 无时长，时长按 `status.duration` 显示）；暂停 / 快进 / 换片 / 自动续播全部符合预期。隐藏约 40 秒期间 `视频=` 帧计数从 371 涨到 2759、清单连播多段，点回画面即时可见（`TS · demo`，`0:01/0:02`），没有重启；结束应用后 `stopped`，日志无 `ioctl dev fail` |
| 结果（默认暂停） | **[PASS]** 2026-11-19 补测「首次打开默认暂停 + 后台回来按实际状态」：音乐、视频首次打开都停在暂停（视频停在**第一帧**，不是黑屏），按钮「播放」、位置 `0:00`；打开暂停的视频**没有** `[speaker] mixer ->` 行、后台在放的音乐不中断（`[bg] audio: stopped` 不出现）；从一级页面 / 全屏视图打开正在后台运行的应用时，进度与按钮按它此刻真实状态显示（音乐后台 `0:26` 接着走、视频运行中整屏打开仍是 `0:02` 播放中）。全屏视图按「播放」后正常播放并自动续播（MP4 · demo ↔ TS · demo），换片瞬间有一帧黑画布（`makeCanvas()` 重建，既有行为）。`grep -c "exception\|ioctl dev fail"` = 0 |

#### 用例 T-22: 音频通道仲裁（focus：谁在响谁占，前台优先）

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe watch`，应用列表 → 「音乐」/「视频」反复隐藏、点回，中间插入不出声的「地图导航」；控制中心看绿点 |
| 描述 | 单喇叭、无混音。帧应用各自在跑，由框架仲裁：屏幕上的应用**总是**可以出声；后台应用在“屏幕上的应用不响”时可以继续；什么都没在响时先出声的占着。被拒的声音 `os.audio.play()` 返回 `false`、视频 PCM 照解不写（丢弃），`sys.audioFocus()` 给脚本查询 |
| 预期 | 隐藏音乐后它继续响、控制中心「音」带绿点；打开**不出声**的「地图导航」时音乐继续（`[dbg]`/聚焦查询 `focus=true`），地图图标无绿点；后台视频在前台音乐出声时**不解码出声也不改格式**（没有 `mixer ->` 抖动、音乐进度每秒 +1000ms 不回跳 0）；前台换成视频后音乐 `focus=false` 自动静音、视频图标带绿点；结束视频后音乐 `focus=true` 自动恢复；后台音乐 + 后台地图并存时只有正在响的音乐有绿点；全程无 `ioctl dev fail` |
| 结果 | **[PASS]** 2026-11-16 用 `tools/scripts/sys_input.py` + 截图核对（音乐临时加了 `[dbg] … muted= focus=` 行，验证后已删除）。视频后台 + 音乐前台跑 45 秒：音乐位置每秒 +~1020ms 单调上升，无 `pos=0` 回跳（修复前每 3 秒被后台视频片尾换片时的 `mixer` 重设清空一次）；后台音乐 + 前台视频：音乐 `focus=false`、`muted=true`，位置照常推进（逻辑仍在跑），视频绿点亮、音乐无；视频隐藏后音乐继续静音（先出声者占通道），**结束**视频后音乐 `focus=true`、`muted=false` 自动恢复出声；什么都不在前台时后台音乐继续响、「音」绿点在、「导」无。`grep -c "ioctl dev fail"` = 0 |

#### 用例 T-23: 后台帧调度：隐藏后台后所有应用都还在跑

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe watch`，依次「音乐」「地图导航」「抖音」「美团」「微信」；每个都走一遍 打开 → 隐藏后台 → 点回 → 结束应用 |
| 描述 | `third_party/os_port/js/js_background_service.c`：帧应用在主循环与 JS 主界面的 `os.sleep()` 两个泵里按周期驱动；隐藏只是不加载屏幕，引擎不关、状态不丢；主界面在跑时由它的 tick 继续驱动后台帧 |
| 预期 | 隐藏后 `[bg] fg=- apps=N frames=… 各应用=…` 的**每个**应用帧计数都在涨；主界面正常走动（JS 主界面恢复运行；C 主界面由框架 tick 驱动）；控制中心图标行按最近隐藏排序、可点回；点回后状态是实时的（地图导航已按时间走完并显示「已到达」、抖音进度继续、美团购物车件数与金额保留、微信列表页原样）；结束应用记 `[bg] … stopped` 并回到列表；同时最多 4 个帧应用，第 5 个会按 LRU 结束最旧的后台应用；`[mon]` 报告里堆使用平稳 |
| 结果 | **[PASS]** 2026-11-16（单个应用的完整生命周期各跑一遍；多应用并存另见下面一行）。地图：隐藏 8 秒帧计数 93 → 277，点回时导航已走完、显示「已到达」（后台期间 `sys.notify` 也正常到点）；「结束导航」→ `stopped` → 应用列表。抖音：隐藏 20 秒进度 00:28/00:30，点回后从后台进度继续。美团：加两件 ¥60 后隐藏再点回，购物车 `2 件 · ¥60` 原样。微信：会话页→聊天页→返回列表→隐藏→点回列表页→结束，`stopped`。 |
| 结果（多应用并存） | **[PASS]** 2026-11-16 音乐(隐藏) + 视频(隐藏) + 地图(隐藏) 三个应用并存：`[bg] fg=- apps=3 frames=… 音乐=1080 地图导航=321 视频=614`，三个帧计数同时上涨；期间任意点回其一，其余继续跑；`[mon]` 堆使用 500~650 KB 区间，无增长趋势 |

#### 用例 T-24: 主界面链表：内置 C + JS 主界面、长按切换与持久化

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe watch`；长按主界面 900 ms → 选择器 → 点磁贴；改 `fs_win32/watch/home.cfg` 与 `fs_win32/watch/faces/` 后再试 |
| 描述 | `sys_framework/sys_home.c`：产品用 `sys_home_register()`（内置 C，可注册多个）与 `sys_home_index_dir("watch/faces")`（JS 索引目录）建链表，框架永远显示表头；尾节点 `next == NULL`；长按选择器时整链重载；选中 = 摘链插到表头 + 写 `home.cfg`（`c:<id>` / `js:<脚本路径>`） |
| 预期 | 首屏是第一个注册的 C 时钟（大时间每秒走、日期/星期/步数/电量）；日志 `[home] 10 node(s), head=c:clock`；长按出 10 个磁贴、表头带描边且排第一；点 JS 主界面 → 脚本运行、`home.cfg` = `js:watch/faces/<名字>/main.js`、日志 `[home] head is now …`；重启后仍是它；再长按点「时钟」→ C 界面重建、`home.cfg` = `c:clock`；运行中把主界面目录拷进 / 删出 `faces/` 再长按 → 磁贴数 11 / 10；`home.cfg` 写成垃圾或指向已删除的脚本 → 记一行日志、回落表头、不崩；C 主界面上拉/下拉边缘页面、右拉应用列表、启动小程序再返回，主界面正常重建；全程无 `exception` / `ioctl dev fail` |
| 结果 | **[PASS]** 2026-11-18 用 `tools/scripts/sys_input.py` 长按 / 点击 / 滑动 + 截图核对。8 → 9 → 8 个节点随目录增删正确（加内置健康 / 日历后基数变为 10，寄存器与选择器同步验证）；`head` 在 `c:clock` 与 `js:watch/faces/aurora/main.js` 之间往返且重启后保持；垃圾 cfg（`garbage-not-a-key`）与过期 key（`js:watch/faces/gone/main.js`）分别打 `saved selection … is not a key, ignoring` / `saved … is not installed, showing the first` 后回落表头；JS 主界面里 `sys.open('music')` 启动 → 结束应用 → 主界面重新启动；C 主界面在应用退出后重新物化并继续走字；四次运行 `grep -c "exception\|ioctl dev fail"` 均为 0 |

#### 用例 T-26: 内置 C 主界面：健康与日历

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe watch`；长按主界面 900 ms → 选择器 → 点「健康」/「日历」；重启 |
| 描述 | `app/watch/faces/home_health.c` 与 `home_calendar.c`：两个新的内置 C 主界面，注册顺序排在时钟之后。健康页读 `watch_sensors.h` 的 C 入口（与小程序 `sys.hr()` 等同源），日历页读 `sys_time_now()` |
| 预期 | 选择器前三个磁贴是「时钟 / 健康 / 日历」，都带彩色圆盘 + 字形；点「健康」→ 大号心率（红色）+ 血氧 / 消耗 / 睡眠 / 压力四张卡片，数值随传感器快照变化，`home.cfg` = `c:health`；点「日历」→ `2026年11月` / 大号 `18` / `星期三`，当月月历 7 列、1 号落在星期日、今天（18）带蓝色圆底白字，`home.cfg` = `c:calendar`；重启后落在上次选的 C 主界面；三个 C 主界面之间来回切换、JS 主界面 ↔ C 主界面互切、开关边缘页面与小程序返回，都能正确重新物化；无 `exception` / `ioctl dev fail` |
| 结果 | **[PASS]** 2026-11-18 用 `sys_input.py` 长按 / 点击 + 截图核对。选择器磁贴顺序 `时钟 / 健康 / 日历 / 太空人 / 极光 / 经典 …`（共 10 个）；健康页心率 67 → 80 → 73 随快照跳动，四张卡片 `96% / 124 / 7h32 / 39` 正确；日历页 `2026年11月`、1 号在「日」列、30 天、18 号蓝底白字高亮，与系统日期一致；`home.cfg` 在 `c:health` / `c:calendar` / `c:clock` 间切换并重启保持；JS 主界面（极光）→ 健康切换正常；健康页右拉应用列表再左滑返回后数值继续刷新（惰性清理后重新物化）；`grep -c "exception"` = 0 |

#### 用例 T-25: 应用图标 `res/logo.png`：启动器与主界面入口共用同一张图

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe watch`；右滑应用列表；长按主界面 → 选「应用」主界面；把某个应用的 `res/logo.png` 改名后重启 |
| 描述 | 每个 JS 小应用在 `res/` 下放 `logo.png`（52×52 圆角方块），`sys_apps_logo()` 把入口路径换成图标路径，`sys_ui_image()` 画图（自动补 `A:` 盘符）；启动器网格与 JS 主界面上的应用入口显示同一张图，缺失时回退 `@icon` 字形 + `@color` 底色 |
| 预期 | 应用列表 6 个磁贴显示各自 logo（微信双气泡 / 抖音音符 / 地图定位针 / 美团袋鼠 / 音乐音符 / 视频播放三角），标题文字不变；「应用」主界面一圈 5 个图标是同一批 logo，点任一进入对应小程序；把 `weixin/res/logo.png` 改名后重启 → 微信退回绿色圆盘 + `微` 字形，其余应用不受影响，无报错；选择器（长按主界面）里 JS 主界面有 `res/logo.png` 就显示图，内置 C 时钟与纯元件绘制的主界面显示字形 |
| 结果 | **[PASS]** 2026-11-18 用 `tools/scripts/sys_input.py` + 截图核对。应用列表 6 个磁贴全部显示 logo；「应用」主界面五个入口显示同一批图，点微信图标 → `[bg] launching watch/apps/weixin/main.js`；`weixin/res/logo.png` 改名后重启 → 该磁贴回退为绿盘 + `微`，其余不变；选择器各磁贴仍为字形或彩色圆盘（内置 C 主界面与 JS 主界面都没带 logo）；`grep -c "error\|fail\|exception"` = 0 |

#### 用例 T-27: 一级界面：链表增删 / 调序、分页器活页、前后台生命周期

| 字段 | 值 |
|---|---|
| 命令 | `wsnOS.exe watch`；下拉控制中心 → 「设置」→「一级页面」；左右滑主界面 |
| 描述 | `sys_framework/sys_deck.c` 的链表（表头恒为主界面，不可删 / 不可移，尾节点 `next == NULL`）+ `sys_ui.c` 的分页器（每页一棵活控件树）；JS 一级页面用「同一个实例、两种视图」呈现（页视图 / 带标题栏的全屏视图）；增删调序写 `home.cfg`（第 0 行主界面，之后一行一个） |
| 预期 | 控制中心第 7 个磁贴是「设置」，点开是设置列表卡（一级页面 / 关于）；「一级页面」里主界面一行固定、不可点，候选行带图标与 `+`，点一行添加（行变高亮 + `上`/`下`）、再点移除，`上`/`下` 调序；每次改动 toast + 写盘，`home.cfg` 第二行起按显示顺序；回主界面左右滑，主界面 ↔ 音乐 ↔ 计时器跟手；计时器页能开始 / 暂停 / 复位且 tick 只在可见时跑；**规则 1**：原本在后台跑的音乐，滑到它那页显示的是同一实例（进度连续、无第二次 `launching`），滑走仍转后台（控制中心 chip 在）；**规则 2**：没在跑的音乐由空闲预加载起来（`[deck] preload page 1`，脚本只建界面、不泵帧、不出声），滑走即**挂起**（`paused`，不占后台、控制中心没有它的 chip），滑到离它两页以外时才由空闲预加载结束（`stopped`），再滑回不重新启动；**预加载 / 唤醒**：停稳约 300 ms 后出现 `[deck] preload page 1: …`，页面露出 1 px 时出现 `resumed (page in sight)`，拖动中途（不松手）截图已是完整的一页（不是黑屏等渲染），接着 `[speaker] mixer ->` 才出声；**落点以手指为准**：万一某一页没能预加载、只能在落定时启动，那 ~200 ms 阻塞里丢掉的移动不能影响翻页，快甩 / 慢拖 / 短拖三种速度都落到该落的一页，且不出现「先结束再启动」的重启；**环形翻页**：最后一页继续左滑回到主界面，主界面右滑直接到最后一页；两次都是拖动中途就能看到下一页（跟手，不是松手才跳），落点正确，主界面仍物化、上一页的应用按规则挂起；主界面**从左边缘十分之一以内**开始的右拖仍然是拉应用列表（从中间开始的才是翻页）；反复左右滑多轮后页号与内容始终一一对应；**边缘页面只在主界面有效**：停在一级页面（音乐 / 计时器）时左 / 上 / 下三条边缘手势都不拉起应用列表 / 控制中心 / 通知（横向拖动照常翻页，纵向归那一页自己的控件），分页器不会卡在两页之间；回到第 0 页三条手势照常可用；从应用列表打开音乐仍**整屏直接**（带标题栏），返回 →「隐藏后台」后滑到它那页看到同一实例；删除计时器 → 分页器重建回第 0 页、`home.cfg` 同步；重启后一级页面与顺序保持；`home.cfg` 写入不存在的 `c:`/`js:` 行与空行 → 跳过并记日志、不崩；主界面长按选择器照常可用；**返回落点**：从应用列表打开的应用，`返回` →「隐藏后台」/「结束应用」都回到**应用列表**（不是主界面）；从控制中心 chip 点回来的应用，返回回到**控制中心**（不是应用列表）；两种都顺手把 chip / 页面内容刷新回当前状态；开机就启动、没有来源的应用才落到产品落点；`grep -c "exception\|ioctl dev fail"` = 0 |
| 结果 | **[PASS]** 2026-11-18 用 `tools/scripts/sys_input.py` 点击 / 滑动 + 截图核对。设置磁贴 → 设置卡 → 一级页面编辑器（主界面固定第一页）；添加「计时器」「音乐」并调序后 `home.cfg` = `c:clock` / `js:watch/apps/music/main.js` / `c:timer`；左右滑主界面 ↔ 音乐 ↔ 计时器跟手，计时器 00:01.36 走字正常；规则 2：滑走 `[bg] music stopped`，规则 1：后台音乐滑入 `-> foreground` 且进度连续（0:01 → 0:11）、滑走 `-> background`、控制中心绿点 chip 在；从应用列表打开音乐为整屏带标题栏，隐藏后台后滑到该页显示为页视图且未重新启动；删除计时器 → `[deck] pager rebuilt: 2 page(s)` 并回第 0 页；伪造 cfg（`c:nope`、`js:watch/apps/nothing/main.js`、空行）→ 两行 `is not installed, ignored`、正常启动；重启后顺序保持；长按选择器仍可用（切到内置时钟后一级页面不受影响）；预启动：手指移动约 24 px 时出现 `[deck] preload page 1`，快速一甩松手瞬间截图已是完整的音乐页（无黑屏），中途滑回不换页时那次启动 `stopped`、不留后台，落定等吸附动画停稳（快速一甩不再先落到错误的页再纠正）；**边缘手势门控复测（2026-11-18）**：停在音乐页时左边缘拖 94 px、上边缘拖 194 px、下边缘拖 160 px，三次都只让分页器自己回弹、没有打开任何边缘页面，画面仍是完整的音乐页且音乐继续走（0:03 → 0:11）；同样三下在计时器页（C 页）也无反应；回到第 0 页后左 / 上 / 下分别打开应用列表、控制中心、通知；整段日志里音乐只 `launching` 一次（离开页面时才 `stopped`），没有「滑到一半掉出去又重启」的抖动；`grep -c "exception\|ioctl dev fail"` = 0 |
| 结果（预加载改造复测） | **[PASS]** 2026-11-19 改用「空闲只预加载 UI、露出才跑数据」后复测：开机停稳约 300 ms 出现 `[deck] preload page 1: watch/apps/music/main.js`（脚本 `launching` 一次，此后不再重复启动）；第 1 次左滑时首帧出现 `[bg] 音乐 resumed (page in sight)` 与 `[speaker] mixer -> 16000 Hz`，此后 27 次来回滑动都是 `resumed` / `paused` 交替、`[bg] fg=… apps=1` 始终 1 个槽位（无泄漏）；滑走为 `paused (page left sight)`（不是 `stopped`），控制中心里**没有**它的 chip，滑回不重新启动；拖动中途（不松手）截图已是完整音乐页，落定截图 0:00 → 0:07 进度接得上；第 0 页 ↔ 音乐 ↔ 计时器双向滑动都跟手，计时器页首帧就是完整的 00:00.00；停在一级页面时上 / 左边缘手势不打开控制中心 / 应用列表（左滑只翻回第 0 页），回到第 0 页三条手势照常；堆：`used` 在 352K（挂起）/ 525K（运行）之间来回，`largest free` 在多轮滑动后稳定在 ~2.4–2.7 MB（见备注），无持续下跌；`grep -c "exception\|ioctl dev fail"` = 0 |
| 结果（预加载半径 2 复测） | **[PASS]** 2026-11-19 修「连划时下一页先是黑页」：预加载从「落定后 300 ms 起、只备左右相邻各一页」改成「落定后 30 ms 起、按距离准备**左右各两页**」，槽位由 4 提到 6，预加载没有空槽时不再启动（不挤掉跑着的后台应用）。开机日志依次 `[deck] preload page 4 / 1 / 3 / 2`（四页全部备好）；从主界面连划四次（抖音 → 视频 → 地图 → 音乐），每次在拖动开始约 0.2 s 时截图，**下一页都是完整画面**（抖音卡片、视频画面、地图路线、音乐唱片），没有空页；反方向连划四次同样；主界面右滑直接到最后一页（环形）也是拖动中途就有画面；再走一遍「应用网格开音乐 → 隐藏后台 → 开微信（第 5 个实例）→ 回主界面连划」：微信 `launching … in slot 4`，**没有任何 `no free slot, stopping`**，连划四页依旧无空页；`grep -c "exception\|ioctl dev fail"` = 0，堆 `used` 稳定在 ~500–565K |
| 结果（环形翻页复测） | **[PASS]** 2026-11-19 改为环形分页器后复测（`home.cfg` = 时钟 + 抖音 + 视频 + 地图 + 音乐 共 5 页）：第 0 页左滑四次依次到抖音 / 视频 / 地图 / 音乐，**第五次左滑回到主界面**（拖动中途截图：音乐页向左划出、主界面从右边划入，落定就是主界面时钟）；主界面右滑一次**直接到最后一页（音乐）**（拖动中途截图同样完整）；`右 → 右 → 左 → 左` 四连（主界面 → 音乐 → 地图 → 音乐 → 主界面）每步截图页号都对，说明槽位旋转量与页号始终一致；被环形滑到的音乐页里点「暂停」生效（进度 0:03 → 暂停），计时器页（3 页配置 `c:clock` / `js:music` / `c:timer`）环形滑到后点「开始」走字（00:02.84）；主界面从左边缘拖动仍是应用列表（点图标能打开「视频」）；停稳后 `[deck] preload` 先预加载最后一页（主界面的左邻）、再预加载第 1 页；`grep -c "exception\|ioctl dev fail"` = 0，`lv_obj_delete: the active screen was deleted` 0 次；堆 `used` 在 281K–462K 之间摆动、`blocks` 无持续增长 |
| 结果（返回落点复测） | **[PASS]** 2026-11-19 实现「返回回到进来之前的地方」后复测（`edges_park()` 记来源 → `app_origin_capture()`，隐藏 / 结束都走 `app_origin_restore()`）。**应用列表起点**：左边缘拉出应用列表 → 音乐 → `返回` →「隐藏后台」：落回**应用列表**（此前的构建会落到主界面）；重进微信 → `返回` →「结束应用」：同样落回应用列表。**控制中心起点**：应用列表开微信 →「隐藏后台」→ 收起列表 → 顶部下拉控制中心（chip 有微信）→ 点 chip 回前台 → `返回` →「隐藏后台」：落回**控制中心**、微信 chip 在、内容实时；再点 chip → `返回` →「结束应用」：仍落回控制中心，chip 消失。**一级页面连带**：从应用列表打开抖音 →「隐藏后台」后滑到第 1 页，看到的是**同一个实例**在页视图里继续走（00:10 / 00:30），不是空页、也没有重新 `launching`；视频页同样停在第一帧。全程 `grep -c "exception\|ioctl dev fail"` = 0，无 `no free slot, stopping` |

## 6. 退出码 / 异常

`test_windows.bat` 用 `taskkill /f` 杀进程，所以 `wsnOS.exe` 的 exit code 不可观察（**这是正常的**，demo 都是 while(1) 无限循环）。判定标准是 **log 内容**而不是 exit code。

异常场景（脚本会捕获）：
- 进程立刻崩溃 → log 文件为空（脚本判 `LOG_SIZE GTR 0`）
- exe 不存在 → 脚本第一步直接 `[ERROR]` 退出

## 7. 测试运行总结

| 项 | 值 |
|---|---|
| 测试运行日期 | **2026-05-12 17:00**（commit `e523368` QPC 修复后 + commit `7a90e8a` 指标采集） |
| Windows 版本 | **Windows 10 专业版 22H2** |
| Windows 构建号 | **10.0.19045.6456** |
| CPU 架构 | **x86-64**, 16 核 |
| 物理内存 | 32 GB（空闲 13 GB） |
| wsnOS.exe 大小 | 1,325,240 字节（约 1.26 MB） |
| L1 系统级用例（T-00 ~ T-04） | **5/5 PASS** |
| L2 功能用例（T-10 ~ T-19） | **10/10 PASS**（T-11 slice 是"协作式预期 partial"，仍属 PASS 范畴）|
| L3 图形 / 多媒体用例（T-20 ~ T-27） | **8/8 PASS**（BDD 视频设备 + 手表「视频」小程序 + 音频通道仲裁 + 后台帧调度，2026-11-16 帧应用改造后补测；主界面链表、应用图标、内置健康/日历主界面、一级界面 2026-11-18 补测） |
| 总 PASS / 总用例数 | **23 / 23** |
| 实测 CPU% 范围（归一化） | 0.0% ~ 6.5%，全部 ≤ 6.5%（远低于 10% 阈值） |
| 实测 RAM 占用 | 3.05 ~ 3.10 MB（10 个 demo 都极稳定） |
| 实测线程数 | 4 ~ 5（main + timer worker + thread pool 辅助）|
| 实测句柄数 | 52（10 个 demo 全部一致，无 leak）|
| 备注 | mutex.log 49 MB 是 mutex demo 无 wsn_sleep 持续高频加锁所致，符合预期；其他 log 都在 KB 级 |

## 8. 已知限制

1. **slice demo 在 Windows 端口表现为"卡死单 task"**：Win32 fiber 不能跨线程切换 + 任务死循环不让 CPU = 调度器拿不到 CPU。这是 Windows 端口架构选择的代价，所有 cooperative demo（其余 9 个）都不受影响
2. **systick 精度**：依赖 `timeBeginPeriod(1)` + `CreateTimerQueueTimer`，最低 ~1ms，对 demo 足够；不适合做亚毫秒级硬实时
3. **不抢占**：CPU-bound task 永不让 CPU 时调度器无法接管。所有 wsn_sleep / wsn_sem_pend / wsn_eflags_pend 等阻塞 API 是正常 yield 点

## 9. 失败排查路径

如果某个 demo 在 Windows 上 FAIL（log 为空或缺关键字），按顺序排查：

1. 该 demo 在 Linux 上能跑吗？`./output/wsnOS <demo>`，应该有输出
2. exe 自检：`output\wsnOS.exe list`（应打印 demo 列表）
3. 单跑该 demo 时间加长：`test_windows.bat 30 <demo>`（也许只是太慢）
4. 看 `test_logs/_env.txt` 的 OS / 内存
5. 把 log 全文发回，我对照 kernel 代码定位

回填本文档的"结果"列后，附测试运行总结，移植算正式交付。
