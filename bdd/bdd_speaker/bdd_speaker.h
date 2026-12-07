/**
 * @file bdd_speaker.h
 * wsnOS BDD 总线上的扬声器。
 *
 * 所有板卡都使用同一套“硬件”契约：内核通过设备在虚拟总线上的路径识别它，
 * 并通过 dev_open()/dev_write()/dev_ioctl()/dev_close() 与之通信。这些调用
 * 背后的实体是一路音频输出——I2S DAC、PWM 蜂鸣器或模拟器的混音器；究竟
 * 是哪一种只取决于被编译进来的实现文件 bdd_speaker_<platform>.c。调用方
 * 保持不变。
 *
 *   设备路径    "/vbus/speaker"        （总线：/vbus，名称：speaker）
 *   驱动名称    "speaker"              （必须与设备名称相等：总线正是这样
 *                                        把两者绑定起来的）
 *   打开模式    O_WRONLY               （设备独占打开，同一时刻只有一个
 *                                        属主任务）
 *
 * 设备接受什么
 * -----------------------
 *   dev_write(fid, pcm, len)
 *       以当前打开的格式（除非 WAV 文件改过，否则为 22050 Hz / 单声道 /
 *       有符号 16 位）写入原始小端 PCM。当队列中已有约 3 s 以上的音频时
 *       阻塞，因此调用方可以在自己的循环中一次写一个缓冲区。
 *
 *   dev_ioctl(fid, BDD_SPK_IOCTL_TONE, &bdd_spk_tone_t)
 *       合成一个正弦音，排入队列后立即返回。
 *
 *   dev_ioctl(fid, BDD_SPK_IOCTL_PLAY, "sounds/notify.wav")
 *       从设备文件系统（与手表小程序来源相同的 fs_* 卷）读取 RIFF/WAVE
 *       文件，把输出格式切换为文件所声明的格式并将其排入队列。
 *
 *   dev_ioctl(fid, BDD_SPK_IOCTL_PLAY_LOOP, "music/track.wav")
 *       反复播放一个 WAV（循环曲目）。每次 BDD_SPK_IOCTL_BUSY / STOP 调用
 *       都会补充队列，因此每帧轮询 BUSY 的调用方——任何 UI 循环，以及 JS
 *       侧的 os.audio.busy()——都能得到无缝的循环。STOP、TONE、PLAY 或
 *       原始写入都会终止循环。
 *
 *   dev_ioctl(fid, BDD_SPK_IOCTL_VOLUME, &percent)   0..100
 *   dev_ioctl(fid, BDD_SPK_IOCTL_BUSY,   &value)     音频未播完时为 1
 *   dev_ioctl(fid, BDD_SPK_IOCTL_STOP,   NULL)       丢弃所有排队内容
 *
 *   dev_ioctl(fid, BDD_SPK_IOCTL_SET_FORMAT, &bdd_spk_fmt_t)
 *       不经过 WAV 文件直接切换原始流的格式，这样解码器就可以按它产生的
 *       任何采样率/声道布局交付 PCM（os.video 请求 22050 Hz 单声道，与
 *       默认值相同）。
 *
 *   dev_ioctl(fid, BDD_SPK_IOCTL_QUEUE, &bytes)
 *       已排队但尚未播放的字节数。流式生产者轮询它，把队列维持在几百
 *       毫秒左右，而不是一直调用 dev_write() 直到阻塞。
 *
 * 同一时刻只有一个声音
 * -------------------
 * TONE 和 PLAY 会*替换*当前正在播放的内容，因此手表可以在播放音乐的同时
 * 响铃，而不必等它结束。要串接声音，可在每个声音之后查询
 * BDD_SPK_IOCTL_BUSY（见 app/speaker_demo.c）：
 *
 *     bdd_spk_tone(fid, 880, 150);
 *     while (bdd_spk_busy(fid)) { wsn_sleep(10); }
 *
 * 在具备该硬件的目标平台上该设备存在：注册调用把本头文件的 API 绑定到
 * 该板卡的驱动上，在没有该硬件时为空操作，从而让 bdd_init_table.h 在
 * 任何平台上都能编译。
 */

#ifndef BDD_SPEAKER_H_
#define BDD_SPEAKER_H_

/* wsn_bdd.h 建立在基础类型（WSN_U32、WSN_ERR_NO 等）之上，但并不自行包含
 * 它们；先引入 wsn_type.h，这样本头文件可以从任何位置包含，而不依赖调用方
 * 的包含顺序。 */
#include "wsn_type.h"
#include "wsn_bdd.h"

/** 设备注册所用的路径。 */
#define BDD_SPEAKER_PATH        "/vbus/speaker"

/** 设备 / 驱动名称（总线按名称完全相等进行绑定）。 */
#define BDD_SPEAKER_NAME        "speaker"

/* ioctl 命令。其取值仅属于本驱动私有。 */
#define BDD_SPK_IOCTL_STOP      0x0001u   /**< NULL                          */
#define BDD_SPK_IOCTL_VOLUME    0x0002u   /**< WSN_U32 *  0..100             */
#define BDD_SPK_IOCTL_TONE      0x0003u   /**< bdd_spk_tone_t *              */
#define BDD_SPK_IOCTL_PLAY      0x0004u   /**< const char *  WAV 文件的 fs 路径 */
#define BDD_SPK_IOCTL_BUSY      0x0005u   /**< WSN_U32 *   1 = 仍在播放      */
#define BDD_SPK_IOCTL_PLAY_LOOP 0x0006u   /**< const char *  同上，但循环播放 */
#define BDD_SPK_IOCTL_SET_FORMAT 0x0007u  /**< bdd_spk_fmt_t *  原始 PCM 格式 */
#define BDD_SPK_IOCTL_QUEUE     0x0008u   /**< WSN_U32 *  尚未播放的字节数   */
#define BDD_SPK_IOCTL_SEEK      0x0009u   /**< WSN_U32 *  跳到第几毫秒（仅循环播放的
                                       *   WAV；下一轮循环仍从文件开头开始） */

/** BDD_SPK_IOCTL_TONE 的参数。 */
typedef struct bdd_spk_tone_s
{
    WSN_U32 freq_hz;        /**< 20 .. 20000 */
    WSN_U32 duration_ms;    /**< 1 .. 10000  */
} bdd_spk_tone_t;

/** BDD_SPK_IOCTL_SET_FORMAT 的参数：此后 dev_write() 所发送 PCM 的布局。
 *  修改它会丢弃所有已排队内容，就像开始播放一个格式不同的 WAV 文件一样。 */
typedef struct bdd_spk_fmt_s
{
    WSN_U32 samples_per_sec;    /**< 8000 .. 192000 */
    WSN_U32 channels;           /**< 1 或 2       */
    WSN_U32 bits_per_sample;    /**< 8 或 16      */
} bdd_spk_fmt_t;

/** 在虚拟总线上注册驱动 + 设备。
 *
 *  启动时由 port_bdd_init() 调用；此后演示程序和手表 UI 只需要路径即可。
 *  只能安全地调用一次。 */
extern WSN_VOID bdd_spk_register( WSN_VOID );

/* dev_open()/dev_ioctl() 的薄封装：它们的存在是为了让调用方不必自行拼写
 * 路径和 ioctl 参数类型。它们所做的一切都经由 BDD 框架。 */
extern WSN_ERR_NO bdd_spk_open( DEV_OPEN_ID *fid );
extern WSN_ERR_NO bdd_spk_close( DEV_OPEN_ID fid );
extern WSN_ERR_NO bdd_spk_set_volume( DEV_OPEN_ID fid, WSN_U32 percent );
extern WSN_ERR_NO bdd_spk_tone( DEV_OPEN_ID fid, WSN_U32 freq_hz, WSN_U32 duration_ms );
extern WSN_ERR_NO bdd_spk_play( DEV_OPEN_ID fid, const char *wav_path );
extern WSN_ERR_NO bdd_spk_play_loop( DEV_OPEN_ID fid, const char *wav_path );
/** 把正在循环播放的 WAV 跳到第 @p ms 毫秒继续放。只在 begin 之后、并且
 *  该 WAV 是以 bdd_spk_play_loop() 播放时有效；下一轮循环从文件开头重来。 */
extern WSN_ERR_NO bdd_spk_seek( DEV_OPEN_ID fid, WSN_U32 ms );
extern WSN_ERR_NO bdd_spk_stop( DEV_OPEN_ID fid );
/** 设备仍有音频排队时返回非零值。 */
extern WSN_U32    bdd_spk_busy( DEV_OPEN_ID fid );
/** 选择原始 dev_write() PCM 的格式（解码器的输出格式）。 */
extern WSN_ERR_NO bdd_spk_set_format( DEV_OPEN_ID fid, WSN_U32 samples_per_sec,
                                      WSN_U32 channels, WSN_U32 bits_per_sample );
/** 以 bdd_spk_set_format() 所设的格式排队原始 PCM。
 *
 *  队列较长（约 3 s 音频）时会阻塞，因此比实时更慢的生产者可以只管写入；
 *  而用 bdd_spk_queue() 把队列维持得很短的生产者则从不阻塞。等同于
 *  dev_write(fid, ...)，这里完整写出，调用方就不必包含内核的设备头文件。 */
extern WSN_ERR_NO bdd_spk_write( DEV_OPEN_ID fid, const WSN_U8 *data, WSN_U32 len );
/** 已排队但尚未播放的字节数（供考虑码率的流式生产者使用）。 */
extern WSN_ERR_NO bdd_spk_queue( DEV_OPEN_ID fid, WSN_U32 *bytes );

#endif /* BDD_SPEAKER_H_ */
