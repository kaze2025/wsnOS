# BDD 喇叭设备（Windows 模拟）

把 PC 的声卡当成手表上的喇叭：**设备从 BDD 总线进来，业务代码只调 `dev_*()`**。
内核、demo、手表 UI 都不包含 `<mmsystem.h>`，换一块板子只要换掉驱动文件里
的那几个函数。

```
            app / watch UI
                  │  dev_open("/vbus/speaker")
                  ▼
        kernel/src/wsn_bdd.c            （总线 / 绑定 / 打开计数）
                  │  ops->write / ops->ioctl
                  ▼
  bdd/bdd_speaker/*.c           （本文件描述的驱动）
                  │  waveOutOpen / waveOutWrite / waveOutReset
                  ▼
            Win32 waveOut 混音器（winmm）
```

## 1. 文件

| 文件 | 作用 |
|---|---|
| [bdd/bdd_speaker/bdd_speaker.h](../bdd/bdd_speaker/bdd_speaker.h) | 设备路径、ioctl 命令、`bdd_spk_*()` 封装 |
| [bdd/bdd_speaker/bdd_speaker.c](../bdd/bdd_speaker/bdd_speaker.c) | waveOut 驱动：安装/卸载 + open/close/write/ioctl |
| [bdd/bdd_init_table.h](../bdd/bdd_init_table.h) | `bdd_spk_register()` 的声明 |
| [port/wsn_port.c](../port/wsn_port.c) | `port_bdd_init()` 里注册到总线（仅 Windows 模拟器） |
| [app/test/speaker_demo.c](../app/test/speaker_demo.c) | `wsnOS.exe speaker` 自测 demo |
| [third_party/os_port/js/js_bindings_audio.c](../third_party/os_port/js/js_bindings_audio.c) | JS 侧的 `os.audio`：把脚本调用翻译成 `bdd_spk_*()`（见 §6） |
| [fs_win32/watch/apps/music/main.js](../fs_win32/watch/apps/music/main.js) | 第一个真实用户：音乐小程序，循环播放 `watch/apps/music/audio/*.wav` |

## 2. 设备模型

| 项 | 值 |
|---|---|
| 总线 | `/vbus`（`os_vbus_init()` 创建） |
| 设备路径 | `/vbus/speaker` |
| 设备名 / 驱动名 | 都是 `"speaker"` —— BDD 靠**名字相等**绑定，两者不能不同 |
| 设备 id | `~0`（与 `spi_sd` 一致，路径里不带 `-id`） |
| 打开模式 | `O_WRONLY`，**独占**：`open_count > 0` 时第二次 `dev_open()` 返回 `WSN_ERR_DEV_OCCUPY` |
| 驱动类型 | `TYPE_ONLY_ONCE`：第一个设备绑定时调用 install，最后一个解绑时 uninstall |

设备只有五个入口，和 `kernel/inc/wsn_bdd.h` 里的 `WSN_DEV_OPERATION` 一一对应：

| ops | 实现 |
|---|---|
| `open` | 只把音量设回默认 60%，**不打开声卡**（见 §3） |
| `close` | `waveOutReset` + 释放队列 + `waveOutClose` |
| `write` | 裸 PCM 流式播放（可阻塞） |
| `ioctl` | TONE / PLAY / PLAY_LOOP / VOLUME / STOP / BUSY |
| `read` | 不支持（`WSN_NULL`，`dev_read()` 返回 0） |

## 3. 声卡是"懒打开"的

`open` 不调用 `waveOutOpen`，第一次真正要发声时才打开。这样：

* 机器没有声卡 / 音频服务被禁用时，设备照样注册、照样能打开，
  只在**第一次发声**时报 `waveOutOpen failed (mmresult N)`；
* 平时不占着混音器，也不影响别的程序。

## 4. 三种喂数据的方式

### 4.1 蜂鸣音 `BDD_SPK_IOCTL_TONE`

```c
bdd_spk_tone(fid, 880, 150);          /* 880 Hz，150 ms */
```

驱动自己合成正弦波（默认格式 22050 Hz / 单声道 / s16），头尾各 8 ms 淡入淡出，
不会"哒"一声。

### 4.2 裸 PCM `dev_write()`

```c
dev_write(fid, (WSN_U8 *)pcm, bytes);  /* 当前格式的 little-endian PCM */
```

驱动把数据**复制**一份再交给声卡，所以函数返回后调用者的缓冲区可以马上复用/释放。
队列里已经排了约 3 秒（128 KB）音频时 `dev_write()` 会 `wsn_sleep()` 等待——
业务任务按自己的节奏一块一块写就行，不会把 8 MB 内核堆吃光。

流式生产者（视频解码线程那种自己按节拍出数据的）不希望被写阻塞，可以先用
`bdd_spk_queue()` 看队列还有多长，短了再写：

```c
bdd_spk_set_format(fid, 22050, 1, 16);      /* 采样率 / 声道 / 位深 */
for (;;) {
    WSN_U32 queued;
    bdd_spk_queue(fid, &queued);
    if (queued < 8192) {                    /* 队列短于一秒才补 */
        bdd_spk_write(fid, pcm, got);       /* 同 dev_write()，不会阻塞太久 */
    }
    wsn_sleep(MSEC2TICKS(16));
}
```

* `bdd_spk_set_format()` 换采样率/声道/位深；**格式一变，队列里旧格式的样本
  直接丢弃**（和 PLAY WAV 时换格式的处理一样），所以只在开播时调一次。
* `bdd_spk_queue()` 是"已经排进去还没播完"的字节数，和 `BUSY` 的区别是它给
  一个量，能按码率算。
* 这三个函数和 `dev_write()`/`BUSY` 是同一套队列，谁先写谁先响。

### 4.3 WAV 文件 `BDD_SPK_IOCTL_PLAY`

```c
bdd_spk_play(fid, "sounds/notify.wav");   /* 相对设备文件系统根目录 */
```

驱动用 `fs_read_file()` 读文件（和手表小程序同一套 `fs_*` 接口，PC 上就是
`fs_win32/`），解析 RIFF/WAVE：

* 只接受整数 PCM（`WAVE_FORMAT_PCM`，以及 `WAVE_FORMAT_EXTENSIBLE` 包着的 PCM）；
* 找到 `fmt ` 就把 `waveOut` 切换成文件里的采样率/声道/位深
  （格式一变，**队列里旧格式的样本直接丢弃**，否则全是噪音）；
* 找到 `data` 就整段排进队列，然后立即返回（异步播放）。

上限 2 MB（约 24 秒 44.1k 立体声 / 95 秒 22k 单声道），超过部分按整帧截断并打日志。

### 4.4 循环播放 `BDD_SPK_IOCTL_PLAY_LOOP`

```c
bdd_spk_play_loop(fid, "watch/apps/music/audio/star.wav");   /* 一直循环 */
```

和 `PLAY` 完全一样地解析文件、切格式、排第一段，不同之处是**队列快空时把同一段
WAV 数据重新排进去**，所以是无缝循环（WAV 最后一个样本回到第一个，没有停顿）。

“队列快空”这个事件在这个协作式驱动里没有中断，驱动只能在自己的调用里检查：
任何一次 `BUSY` 或 `STOP` 都会顺手补数据（`spk_service()`）。也就是说

```c
while (1) {
    WSN_U32 busy;
    dev_ioctl(fid, BDD_SPK_IOCTL_BUSY, &busy);
    wsn_sleep(10);
    ...                            /* 画 UI、处理输入 */
}
```

这样的 UI 循环天然就是循环播放的“喂数据者”，而**只调一次 `PLAY_LOOP` 就再也不
碰设备**的脚本只会听到一遍（剩下一遍的缓冲播完即止）。`STOP` / `TONE` /
`PLAY` / `dev_write()` 都会结束循环模式。

## 5. 播放语义：一次一个声音

`TONE`、`PLAY` 和 `PLAY_LOOP` 都会**先停掉当前声音**再排新的。理由：手表要在放音乐的时候响闹钟，
新提示音不应该排在一首歌后面。要连播几个音，用 `BUSY` 串起来：

```c
bdd_spk_tone(fid, 660, 120);
while (bdd_spk_busy(fid)) {
    wsn_sleep(10);
}
bdd_spk_tone(fid, 990, 200);
```

其他 ioctl：

| 命令 | 参数 | 说明 |
|---|---|---|
| `BDD_SPK_IOCTL_VOLUME` | `WSN_U32 *`，0..100 | `waveOutSetVolume()`，左右声道同值；设备没打开时先记下来 |
| `BDD_SPK_IOCTL_BUSY` | `WSN_U32 *` | 队列里还有没播完的音频时为 1 |
| `BDD_SPK_IOCTL_STOP` | `NULL` | `waveOutReset()` + 释放队列，同时结束循环播放 |

## 6. 从 JS 调用：`os.audio`

音乐小程序不写 `dev_open`，也不认识任何 ioctl —— 它拿到的是一层很薄的 JS 对象。
中间没有协议：`js_bindings_audio.c` 直接调本文档里的 `bdd_spk_*()` 封装。

```
  music/main.js
     │  os.audio.play('watch/apps/music/audio/star.wav', true)
     ▼
  third_party/os_port/js/js_bindings_audio.c   （jerry_external_handler_t）
     │  bdd_spk_open / bdd_spk_play_loop / bdd_spk_busy / bdd_spk_stop
     ▼
  bdd/bdd_speaker/                     （本文档的设备）
```

| JS | 对应的设备操作 |
|---|---|
| `os.audio.available()` | 首次 `dev_open("/vbus/speaker", O_WRONLY)`，之后恒返回 `true` |
| `os.audio.play(path)` | `BDD_SPK_IOCTL_PLAY` |
| `os.audio.play(path, true)` | `BDD_SPK_IOCTL_PLAY_LOOP` |
| `os.audio.stop()` | `BDD_SPK_IOCTL_STOP` |
| `os.audio.tone(hz, ms)` | `BDD_SPK_IOCTL_TONE` |
| `os.audio.busy()` | `BDD_SPK_IOCTL_BUSY`（**同时是循环播放的补数据点**） |
| `os.audio.volume(p)` | `BDD_SPK_IOCTL_VOLUME`，新音量在下次 open 时自动恢复 |

设计上的几个约定：

* **整个引擎共用一个打开句柄**，第一次用到时才 `bdd_spk_open()`，
  `js_bindings_deinit()` 里停止并关闭。脚本把设备当“喇叭”用，不当资源用，
  所以不需要也不提供 `open/close`。
* **失败只返回 `false`**：没有声卡、文件不存在、格式不支持都不抛异常，
  小程序在手表上照常运行（音乐只是没声音）。
* **路径是设备文件系统的路径**，和 `fs_*`、手表小程序同一套卷；
  PC 上就是 `fs_win32/watch/apps/music/audio/star.wav`。
* 曲目是 `tools/scripts/gen_music_audio.py` 生成的两小节循环（16 kHz 单声道 s16，
  3.7–6.7 秒），首尾样本都是 0，所以 `PLAY_LOOP` 接缝处不会“咔”。

### 6.1 视频也用它：`os.video` 借的是同一个句柄

视频设备（`/vbus/video`）自己**不发声**，只把解码好的 PCM（22050 Hz / 单声道
/ s16）交出来。`js_bindings_video.c` 在 `os.video.open()` 里通过
`js_bindings_audio_device()` 借到 `os.audio` 已经打开（或现在打开）的那个
`DEV_OPEN_ID`，先 `bdd_spk_set_format(22050, 1, 16)`，之后每帧
`bdd_spk_queue()` + `bdd_spk_write()` 按流量补数据。

这样做的理由只有一个：**混音器只能有一个持有者**。`/vbus/speaker` 是独占
设备，如果视频再 `dev_open()` 一次就会失败；而两个各自维护队列的持有者也
做不到"谁在响"的一致语义。

带来的约定：

* 视频开播会把喇叭切到 22050/单声道/16 bit——音乐小程序再 `PLAY` 一首 WAV 时
  会自动切回文件里的格式。反过来也得有人切回来：被 `os.audio` 改过格式以后，
  视频只要往喇叭写数据（完整 `open()`、`open(canvas)` 采纳已有片源、后台换段、
  解冻），都会先 `bdd_spk_set_format(22050, 1, 16)`，`video_pump_audio()` 每次写
  之前也确认一遍——格式相同时 `spk_use_format()` 直接返回，不丢队列，所以这
  不是只在开播时调一次的事；
* `os.video.close()`（小程序退出时自动调）只是停止送数据，**不关闭**喇叭
  句柄，那个句柄仍归 `os.audio` 管，引擎销毁时统一关闭。

`music/main.js` 里的用法（完整代码见该文件）：

```js
if (!os.audio.play(AUD + song().f + '.wav', true)) {
  audioOk = false;                 /* 静音运行，别每帧重试 */
}

while (!sys.exited()) {
  if (playing) {
    os.audio.busy();               /* 循环播放靠这一行续命 */
  }
  lv.update();
  os.sleep(33);
}

os.audio.stop();
```

## 7. 队列与内存

音频队列是单链表，每个节点一个 `WAVEHDR` + 一个 32 KB 的缓冲区：

```
head ─► seg ─► seg ─► seg ─► NULL
        32K    32K     剩余
```

* `WHDR_DONE` 由驱动在 `wsn_sleep()` 的间隙轮询（**没有回调、没有新线程**）——
  Windows 模拟器的调度是协作式的，多一个线程只会让时序更难推理；
* 播完的节点立刻 `waveOutUnprepareHeader()` + `wsn_mem_free()`，所以
  `[mon] heap: used 0.0K` 就是队列干净的证据；
* WAV 整段共用一份 `fs_read_file()` 缓冲区，队列排空时才 `fs_free()`。

## 8. 注册

三步，和 `spi_sd` 完全一样的套路：

```c
/* bdd/bdd_init_table.h */
extern WSN_VOID bdd_spk_register( WSN_VOID );

/* port/wsn_port.c -> port_bdd_init() */
#if ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )
    bdd_spk_register();
#endif

/* bdd/bdd_speaker/bdd_speaker.c */
wsn_drv_init( &speaker_drv, TYPE_ONLY_ONCE, speaker_install, speaker_uninstall,
              (WSN_U8 *)"speaker" );
wsn_drv_register( &speaker_drv, (WSN_U8 *)"/vbus" );
wsn_dev_init( &speaker_dev, (WSN_U8 *)"speaker", ~0, WSN_NULL );
wsn_ops_init( &speaker_ops, speaker_open, speaker_close,
              WSN_NULL, speaker_write, speaker_ioctl );
wsn_dev_register( &speaker_dev, &speaker_ops, (WSN_U8 *)"/vbus" );
```

`port_bdd_init()` 由 `kernel/src/wsn_system.c` 在启动阶段调用一次，所以
**每个 demo（含 `watch`）启动时喇叭都在总线上**。

编译接入（`Makefile.mingw`）：

```make
INCDIRS += $(TOPDIR)/bdd/bdd_speaker
SRCS    += $(wildcard $(TOPDIR)/bdd/bdd_speaker/*.c) \
           $(TOPDIR)/app/test/speaker_demo.c \
           $(TOPDIR)/third_party/os_port/js/js_bindings_audio.c
```

`-lwinmm` 原本就在链接行里（BSP 用它做 `timeBeginPeriod`）。

## 9. 跑一下

```bash
make -f Makefile.mingw exe
./output/wsnOS.exe speaker
```

日志：

```
[speaker] Win32 waveOut speaker installed on the virtual bus
[speaker] BDD device /vbus/speaker
[speaker] volume 70%
[speaker] tone 523 Hz / 160 ms
[speaker] tone 659 Hz / 160 ms
[speaker] tone 880 Hz / 160 ms
[speaker] dev_write: 0.6 s of 220 Hz PCM (26460 bytes)
[speaker] playing speaker_demo.wav (55484 bytes) through BDD_SPK_IOCTL_PLAY
[speaker] done - every step played
```

demo 依次走完三条路径：三个蜂鸣音 → `dev_write()` 流式 0.6 s →
把合成出来的 `speaker_demo.wav` 写进设备文件系统再回放。**总耗时约 2.4 秒**，
正好等于音频本身的长度，说明声卡真的是按实时在播（如果声卡不工作，
每次等待会跑满 4 秒超时）。

`fs_win32/speaker_demo.wav` 是 demo 生成的音频（和 `fs` demo 写的 `selftest.txt` 一样），
可以删掉，也可以拷出来用播放器验证。

第二个入口是手表本身：

```bash
./output/wsnOS.exe watch      # 打开「音乐」小程序，它会循环播放 audio/ 下的 WAV
```

小程序日志里能看到 `[speaker] ... watch/apps/music/audio/star.wav`，退出小程序
时 `os.audio.stop()` 会把声音停掉。

## 10. 移植到板子

驱动里只有 §3–§5 的逻辑绑死了 Windows，其余都可复用：

| 现在 | 板子上 |
|---|---|
| `waveOutOpen/Write/Reset/Close` | I2S + DMA 打开/写入/停止/关闭 |
| `WAVEFORMATEX` | 采样率/声道/位深三个参数 |
| `WHDR_DONE` 轮询 | DMA 半满/全满中断或 DMA 计数器轮询 |
| `waveOutSetVolume` | 外部 PA 的 I2C 音量寄存器（或没有） |
| `fs_read_file()` | 同一套 `fs_*`（FatFs 后端） |

`bdd_spk_*()` 这层封装和所有调用方都不用改；`bdd_init_table.h` 里再挂一个
`bdd_xxx_speaker_init()` 即可。

## 11. 已知限制

* 一次一个声音，没有混音（游戏/多路提示音需要自己混 PCM 后用 `dev_write()`）；
* WAV 一次全部读进内存，最长 2 MB，不支持流式解析大文件；
* 只支持整数 PCM，不解压 MP3/ADPCM；
* `TONE` 固定使用 22050/mono/s16，若当前格式是被 WAV 改过的，会先切回来（队列清空）。
