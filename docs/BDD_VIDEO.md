# BDD 视频设备（Windows · Media Foundation）

`/vbus/video` 是 wsnOS 虚拟总线上的一台**播放器设备**：给它一个文件路径或
流地址（MPEG-TS 直播流也行），它自己解码、自己保证音画同步，把画面按
RGB565 帧交给调用者，把声音按 PCM 交给调用者。它**不碰屏幕，也不碰声卡**——
画面画到哪儿、声音送给谁，由调用者决定。手表里调用者是 `os.video`
（`third_party/os_port/js/js_bindings_video.c`），画布是 LVGL 的 `lv.canvas`，
声音交给 `/vbus/speaker`。

![智能手表里的视频小程序](sys_video.png)

```
   MP4 / TS / http / rtsp
            |
     +------+-------+         两个 Win32 线程（解码 + 节拍）
     | bdd/video     |
     +--+--------+---+
        |        |
   RGB565       PCM 22050/mono/s16
        |        |
  lv.canvas   /vbus/speaker
```

## 1. 文件

| 文件 | 内容 |
|---|---|
| `bdd/bdd_video/bdd_video.h` | 设备注册、ioctl 编号、数据结构、`bdd_vid_*()` 包装 |
| `bdd/bdd_video/bdd_video.c` | Media Foundation 源读取器、画面缩放、节拍、PCM 环 |
| `bdd/bdd_init_table.h` | 开机时 `bdd_vid_register()` |
| `third_party/os_port/js/js_bindings_video.c` | `os.video`：把帧拷进画布，把 PCM 泵进喇叭 |
| `fs_win32/watch/apps/video/main.js` | 手表上的视频小程序（片单、进度条、手势） |
| `tools/video/mf_probe.c` / `tools/video/mf_cut.c` / `tools/video/mp4_to_ts.py` | 开发辅助（见第 8 节） |

## 2. 设备模型

```
设备路径   /vbus/video        驱动名  "video"
打开方式   O_RDONLY | O_WRONLY，独占（同一时刻只能有一个持有者）
```

和喇叭一样，**先注册、后懒打开**：开机时驱动把设备挂到 `/vbus`，真正
`dev_open()` 时才创建 Media Foundation 对象。所以没有视频文件、甚至
`MFStartup()` 失败的机器上，系统照样开机，只是 `dev_open()` 返回失败。

| ioctl | 参数 | 作用 |
|---|---|---|
| `BDD_VID_IOCTL_BOX` | `bdd_vid_box_t *` | 画面最大尺寸（画布大小），LOAD 之前设一次 |
| `BDD_VID_IOCTL_LOAD` | `const char *` | 打开容器 / 流，阻塞到拿到第一帧 |
| `BDD_VID_IOCTL_INFO` | `bdd_vid_info_t *` | 输出尺寸、源尺寸、时长、帧率、音轨 |
| `BDD_VID_IOCTL_PLAY` / `PAUSE` / `STOP` | `NULL` | 播放 / 停在当前位置 / 停并倒回 |
| `BDD_VID_IOCTL_SEEK` | `WSN_U32 *`（毫秒） | 跳转；直播流不支持 |
| `BDD_VID_IOCTL_GRAB` | `bdd_vid_grab_t *` | 把最新一帧拷进调用者的缓冲 |
| `BDD_VID_IOCTL_AUDIO` | `bdd_vid_audio_t *` | 取解码好的 PCM |
| `BDD_VID_IOCTL_STATUS` | `bdd_vid_status_t *` | 位置、是否在走、是否放完、帧数、PCM 字节数 |
| `BDD_VID_IOCTL_UNLOAD` | `NULL` | 关掉媒体，回到"只占了设备"的状态 |

`dev_read(fid, buf, len)` 等价于不做序号检查的 `GRAB`，只供 C 侧简单演示用。

## 3. 画面：box、fit、stride、seq

**box** 是"画面最大能占多大"：

```c
bdd_vid_box(fid, 400, 268);     /* 手表画布 */
bdd_vid_load(fid, "watch/apps/video/clips/demo.mp4");
bdd_vid_info(fid, &info);       /* info.width x info.height 才是实际尺寸 */
```

驱动按源分辨率解码，再按比例缩到 box 里：`2096x1560` 的素材放进 `400x268`
得到 `360x268`，左右各留 20 px（画布仍是 400 宽，调用者不用改）。box 是
**全局设置**，LOAD 时才真正生效；想在同一个设备上换画布尺寸，重新设 box
再 LOAD 一遍。

**GRAB** 把最新一帧拷进调用者的缓冲：

```c
bdd_vid_grab_t g = { 0 };
g.dst    = canvas_pixels;              /* RGB565 */
g.stride = canvas_stride;              /* 一行多少字节，LVGL 画布自己的 stride */
g.dst_len = g.stride * (h - 1) + w * 2; /* 最后一行只算有效像素 */
g.seq    = last_seq;                   /* 我手上那一帧的序号 */
bdd_vid_grab(fid, &g);                 /* g.copied == 0 表示没有新帧 */
last_seq = g.seq;
```

* `stride == 0` 表示紧凑排列（等于 `w * 2`）；
* `seq` 是"我已经画过哪一帧"：30 fps 的片子在 60 Hz 的 UI 循环里，每帧只会
  被拷一次（多余的 `GRAB` 什么都不做）；
* 拷贝在驱动锁里完成，不会拿到写了一半的帧。

## 4. 线程模型（为什么必须这样）

Media Foundation 的 `ReadSample()` 是阻塞的，而 PC 模拟器里**每个 wsnOS 任务
都是主线程上的一条 fiber**——任务一阻塞，整个系统就停住。所以驱动自己开
两个真正的 Win32 线程，每个流一个 `IMFSourceReader`：

```
视频线程: ReadSample -> 等这帧的 PTS 到点 -> RGB32->RGB565 缩放 -> 槽位
音频线程: ReadSample -> 等这段的 PTS 到点 -> PCM 环
```

两个线程共用**一个以 QPC 为基准的时钟**（PLAY / SEEK 时重新锚定），所以
30 fps 的画面和 22050 Hz 的声音靠同一个时基对齐，不需要"以谁为主"的策略。

线程只碰驱动自己的状态（`CRITICAL_SECTION`），**不调用 `wsn_mem_*` /
`wsn_printf`**（RTOS 堆和控制台不是线程安全的），用的是 `malloc`/`free`，
并且保持安静。任务侧的 ioctl 只负责拷贝和翻标志，不会长时间持锁。

Media Foundation 在这类机器上**不做缩放**（源读取器会拒绝带缩放的 RGB32
输出类型），所以颜色转换和缩小都放在驱动里做，对解码后的整帧扫一遍
（最近邻），一个像素一次。

## 5. 支持的容器与编码

| 输入 | 说明 |
|---|---|
| MP4 / MOV（`H.264 + AAC`） | 最常用，`MF_PD_DURATION` 给出准确时长 |
| MPEG-TS 文件 | 同一条源读取器通道；**没有时长**（`info.duration_ms == 0`），进度条要按"直播流"处理 |
| `http://host/live.ts`、`rtsp://...` | 协议由 MF 的源解析器处理，和本地文件走同一个 `LOAD`；`SEEK` 无效 |
| HEVC | 需要系统装了"HEVC 视频扩展"，否则 `LOAD` 失败并打印 `HRESULT` |

`info.audio_rate == 0` 表示流里没有音轨（纯视频也能播）。

## 6. 声音：设备不发声

`BDD_VID_IOCTL_AUDIO` 只把 PCM 交出来（**22050 Hz / 单声道 / 16 bit**，正好是
喇叭设备的默认格式），播不播由调用者决定。这样做的好处是**整个系统只有
一个混音器持有者**：

```
os.video.tick()
   +-> 从 video 设备取 PCM -> bdd_spk_set_format(22050,1,16)
   +-> bdd_spk_queue() 还短 -> bdd_spk_write() 排队
```

`os.audio` 和 `os.video` 用的是同一个 `/vbus/speaker` 句柄（`os.audio` 的绑定
把句柄借给视频绑定），所以音乐小程序和视频小程序不会各开一台喇叭设备，
也不会互相抢混音器——后写的那个就是正在响的那个。

`PAUSE` 停住时钟，音频线程不再产数据；`SEEK` 会丢弃环里的旧 PCM（否则跳转
后会先响一段旧声音）。

## 7. 在 C 里直接用

```c
DEV_OPEN_ID fid;

if (bdd_vid_open(&fid) == WSN_ERR_NON) {
    bdd_vid_box(fid, 400, 268);
    bdd_vid_load(fid, "watch/apps/video/clips/demo.ts");
    bdd_vid_play(fid);

    for (;;) {
        bdd_vid_grab_t g = { 0 };
        bdd_vid_audio_t a;
        bdd_vid_status_t st;
        WSN_U8 pcm[2048];

        g.dst = my_rgb565;  g.stride = 800;  g.dst_len = 800 * 267 + 800;
        bdd_vid_grab(fid, &g);              /* copied > 0: 新画面 */
        a.dst = pcm;  a.len = sizeof(pcm);
        if (bdd_vid_audio(fid, &a) == WSN_ERR_NON && a.got > 0) {
            bdd_spk_write(spk, pcm, a.got);
        }
        bdd_vid_status(fid, &st);
        wsn_sleep(MSEC2TICKS(16));
    }
}
```

注意 `PLAY` 之后必须**持续** `GRAB` 和 `AUDIO`：槽位和 PCM 环都很短（几帧 /
几十毫秒），不取的话解码线程会丢掉旧数据等新的（画面不会积压，声音会断）。

## 8. 开发辅助工具

`clips/` 下要放一段真实的 H.264/AAC 素材，但仓库里不该塞一段 20 MB 的录屏。

```bash
# 1. 先看看这台机器能解什么（容器、编码、输出 stride）
gcc -O2 -o tools/video/mf_probe.exe tools/video/mf_probe.c \
    -lmfplat -lmfreadwrite -lmfuuid -lole32 -luuid
tools/video/mf_probe.exe clip.mp4

# 2. 从长视频里剪几秒出来（不重编码，压缩数据原样拷贝）
gcc -O2 -Wall -o tools/video/mf_cut.exe tools/video/mf_cut.c \
    -lmfplat -lmfreadwrite -lmfuuid -lole32 -luuid
tools/video/mf_cut.exe long.mp4 fs_win32/watch/apps/video/clips/demo.mp4 3

# 3. 再做成一个真的 MPEG-TS（MF 没有 TS sink，脚本自己封包）
python -I tools/video/mp4_to_ts.py fs_win32/watch/apps/video/clips/demo.mp4 \
        fs_win32/watch/apps/video/clips/demo.ts 3
```

`mp4_to_ts.py` 写的是标准传输流（PAT/PMT、带 PCR 的包、ADTS 音频、Annex-B
视频），只认非分片 MP4 的常规 `stbl` 表——也就是 `mf_cut.exe` 的产物。

## 9. 从脚本调用

脚本里用 `os.video`，画布用 `lv.canvas`：

```js
var canvas = lv.canvas(33, 76, 400, 268);       /* RGB565，尺寸随便定 */
os.video.open(canvas, 'watch/apps/video/clips/demo.mp4');

while (!sys.exited()) {
    os.video.tick();                            /* 拷帧 + 给画布打脏标记 + 泵声音 */
    lv.update();
    os.sleep(16);
}
os.video.close();
```

完整的小程序见 `fs_win32/watch/apps/video/main.js`，API 表见
[JS_PORT.md](JS_PORT.md) 的第 5.3 节。

> **画布会盖住压在它上面的控件。** 有帧在流动的时候，画布把整块矩形合成在
> 所有兄弟控件之上（暂停之后它们才又露出来），所以片名、状态这类文字要放在
> 画布**外面**——视频小程序就是把片名行放在画布上方那一行。

## 10. 已知限制

| 限制 | 说明 |
|---|---|
| 只有 Windows | 驱动是 Media Foundation 的实现；其它平台 `bdd_vid_register()` 是空函数，`/vbus/video` 不存在 |
| 硬件解码 | 走 MF 的默认解码器（通常是 DXVA），驱动只做缩放和颜色转换，没有自己的 SIMD |
| 帧率是"跟上就走" | 慢机器上解码跟不上时按墙钟丢帧，不会越播越晚 |
| 直播流的暂停/跳转 | `PAUSE` 会把网络读取停住，恢复后从当前直播位置继续；`SEEK` 无效 |
| 无音频时 | 视频照常播，`status.audio_bytes` 一直是 0 |
| 一个持有者 | 设备独占：小程序退出前必须 `close()`（`os.video` 在引擎销毁时会替你做） |
