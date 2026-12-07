/**
 * @file bdd_video.h
 * wsnOS BDD 总线上的视频播放器。
 *
 * 该设备播放 MP4 文件和 MPEG-TS 流（包括实时的 HTTP/RTSP 传输流），并以
 * RGB565 帧的形式把画面交给调用方；这些帧发往何处由调用方决定。在本项目
 * 中，调用方是 `os.video` JavaScript 绑定，它把帧绘制到智能手表小程序内的
 * LVGL 画布上，不过 C 语言演示程序同样可以拉取这些帧。
 *
 *   设备路径    "/vbus/video"          （总线：/vbus，名称：video）
 *   驱动名称    "video"
 *   打开模式    O_RDONLY | O_WRONLY    （独占，一个属主任务）
 *
 * 设备接受什么
 * -----------------------
 *   dev_ioctl(fid, BDD_VID_IOCTL_BOX,   &bdd_vid_box_t)
 *       调用方能够显示的最大画面（手表画布为 400x400）。在 LOAD 之前设置；
 *       驱动按源分辨率解码，再等比缩小以适配这个框。默认值为 400。
 *
 *   dev_ioctl(fid, BDD_VID_IOCTL_LOAD,  "video/clips/demo.mp4")
 *       打开一个容器并读取其几何信息。接受设备卷路径（相对于已挂载的 fs
 *       根目录，例如 "watch/apps/video/clips/demo.mp4"）、宿主文件系统路径
 *       或 URL（"http://host/live.ts"、"rtsp://..."）。阻塞直到解复用器
 *       报告首帧或失败（通常为几十毫秒；网络流可能更久），随后设备保持
 *       停止状态。
 *
 *   dev_ioctl(fid, BDD_VID_IOCTL_INFO,  &bdd_vid_info_t)
 *       画布应使用的输出尺寸、源尺寸、时长（0 = 直播 / 未知）、帧率、
 *       音频布局。
 *
 *   dev_ioctl(fid, BDD_VID_IOCTL_PLAY,   NULL)      开始 / 继续
 *   dev_ioctl(fid, BDD_VID_IOCTL_PAUSE,  NULL)      在当前位置冻结
 *   dev_ioctl(fid, BDD_VID_IOCTL_SEEK,   &ms)       跳转（音频被丢弃）
 *   dev_ioctl(fid, BDD_VID_IOCTL_STOP,   NULL)      停止并倒回开头
 *   dev_ioctl(fid, BDD_VID_IOCTL_UNLOAD, NULL)      停止并关闭媒体
 *   dev_ioctl(fid, BDD_VID_IOCTL_STATUS, &bdd_vid_status_t)
 *
 *   dev_ioctl(fid, BDD_VID_IOCTL_GRAB,  &bdd_vid_grab_t)
 *       把最新的已解码帧复制到调用方的 RGB565 缓冲区。在 `grab.seq` 中传入
 *       你已经持有的帧序号；只有当存在更新帧时驱动才会复制（并递增 `seq`），
 *       因此以 60 Hz 运行在 30 fps 视频之上的 UI 循环每帧只会绘制一次。
 *       复制在驱动锁内进行，所以绝不会看到写了一半的帧。
 *
 *   dev_ioctl(fid, BDD_VID_IOCTL_AUDIO, &bdd_vid_audio_t)
 *       拉取已解码的 PCM（22050 Hz / 单声道 / 16 位，即扬声器的默认格式）。
 *       设备自身不播放音频：调用方把字节泵入 "/vbus/speaker"（os.video
 *       正是这样做的），因此唯一的扬声器设备始终是混音器的唯一所有者。
 *
 *   dev_read(fid, buf, len)
 *       与 GRAB 相同，但没有序号检查（仅支持整帧）。
 *
 * 实现方式
 * ---------------------
 * 解码是阻塞的、与平台相关的工作，因此在协作式调度器之外运行：实现文件
 * （bdd_video_<platform>.c）自行管理其解码器所需的线程或 DMA，只把已完成的
 * RGB565 帧和 PCM 发布给本设备。细节请参阅该文件。
 *
 * 在具备该硬件的目标平台上该设备存在：注册调用把本头文件的 API 绑定到
 * 该板卡的驱动上，在没有该硬件时为空操作，从而让 bdd_init_table.h 在
 * 任何平台上都能编译。
 */

#ifndef BDD_VIDEO_H_
#define BDD_VIDEO_H_

/* 与 bdd_speaker.h 相同的包含顺序说明：wsn_bdd.h 建立在基础类型之上，
 * 但并不包含它们。 */
#include "wsn_type.h"
#include "wsn_bdd.h"

/** 设备注册所用的路径。 */
#define BDD_VIDEO_PATH          "/vbus/video"

/** 设备 / 驱动名称（总线按名称完全相等进行绑定）。 */
#define BDD_VIDEO_NAME          "video"

/* ioctl 命令。其取值仅属于本驱动私有。 */
#define BDD_VID_IOCTL_LOAD      0x0001u   /**< const char *  路径或 URL        */
#define BDD_VID_IOCTL_INFO      0x0002u   /**< bdd_vid_info_t *                */
#define BDD_VID_IOCTL_BOX       0x0003u   /**< bdd_vid_box_t *                 */
#define BDD_VID_IOCTL_PLAY      0x0004u   /**< NULL                            */
#define BDD_VID_IOCTL_PAUSE     0x0005u   /**< NULL                            */
#define BDD_VID_IOCTL_SEEK      0x0006u   /**< WSN_U32 *  毫秒                 */
#define BDD_VID_IOCTL_STOP      0x0007u   /**< NULL                            */
#define BDD_VID_IOCTL_GRAB      0x0008u   /**< bdd_vid_grab_t *                */
#define BDD_VID_IOCTL_AUDIO     0x0009u   /**< bdd_vid_audio_t *               */
#define BDD_VID_IOCTL_STATUS    0x000Au   /**< bdd_vid_status_t *              */
#define BDD_VID_IOCTL_UNLOAD    0x000Bu   /**< NULL                            */

/** BDD_VID_IOCTL_BOX 的参数：调用方能够显示的最大画面。
 *  驱动从不修改它；适配在下次 LOAD 时计算。 */
typedef struct bdd_vid_box_s
{
    WSN_U32 width;
    WSN_U32 height;
} bdd_vid_box_t;

/** BDD_VID_IOCTL_INFO 的参数。 */
typedef struct bdd_vid_info_s
{
    WSN_U32 width;          /**< 输出（画布）宽度，单位像素         */
    WSN_U32 height;         /**< 输出（画布）高度，单位像素         */
    WSN_U32 src_width;      /**< 解码后的画面宽度                   */
    WSN_U32 src_height;     /**< 解码后的画面高度                   */
    WSN_U32 duration_ms;    /**< 未知时为 0（直播流）               */
    WSN_U32 fps;            /**< 四舍五入为整数帧 / 秒              */
    WSN_U32 audio_rate;     /**< 流中无音频时为 0                   */
    WSN_U32 audio_channels;
    WSN_U32 has_video;      /**< 0 = 纯音频流                       */
} bdd_vid_info_t;

/** BDD_VID_IOCTL_GRAB 的参数。
 *
 *  输入：dst / dst_len 描述调用方的 RGB565 缓冲区，seq 是调用方已见过的
 *       最后一个序号，stride 是两行之间的字节距离。
 *       stride 为 0（或 width * 2）表示行紧密排列：此时 dst_len 必须能容纳
 *       width * height * 2 字节。更大的 stride 对显示或 LVGL 画布缓冲区是
 *       常见情形，它们会把行填充到自己的对齐方式；此时 dst_len 必须能容纳
 *       stride * (height - 1) + width * 2。
 *       缓冲区小于画面并不算错误：能放下的左上部分会被复制，放不下的行和
 *       列会被丢弃。LOAD 之后输出尺寸可能略有增大（解复用器先猜测帧几何，
 *       真实媒体类型随后才确定），因此按较早的 INFO 设定的画布通常少一两行
 *       ——被裁掉一个像素远好过出现黑边。
 *  输出：seq 是当前位于缓冲区中的帧的序号，copied 是写入的字节数
 *       （0 = 没有新内容）。
 */
typedef struct bdd_vid_grab_s
{
    WSN_U8  *dst;
    WSN_U32  dst_len;
    WSN_U32  stride;
    WSN_U32  seq;
    WSN_U32  copied;
} bdd_vid_grab_t;

/** BDD_VID_IOCTL_AUDIO 的参数：最多拉取 len 字节的 PCM。 */
typedef struct bdd_vid_audio_s
{
    WSN_U8  *dst;
    WSN_U32  len;
    WSN_U32  got;
} bdd_vid_audio_t;

/** BDD_VID_IOCTL_STATUS 的参数。 */
typedef struct bdd_vid_status_s
{
    WSN_U32 position_ms;
    WSN_U32 playing;        /**< 1 = 时钟运行中                     */
    WSN_U32 eos;            /**< 1 = 流已结束                       */
    WSN_U32 frames;         /**< 自 LOAD 以来已发布的帧数           */
    WSN_U32 audio_bytes;    /**< 自 LOAD 以来产生的 PCM 字节数      */
} bdd_vid_status_t;

/** 在虚拟总线上注册驱动 + 设备（启动时调用一次）。 */
extern WSN_VOID bdd_vid_register( WSN_VOID );

/* dev_open()/dev_ioctl() 的薄封装，调用方无需自行拼写路径和参数类型。 */
extern WSN_ERR_NO bdd_vid_open( DEV_OPEN_ID *fid );
extern WSN_ERR_NO bdd_vid_close( DEV_OPEN_ID fid );
extern WSN_ERR_NO bdd_vid_box( DEV_OPEN_ID fid, WSN_U32 width, WSN_U32 height );
extern WSN_ERR_NO bdd_vid_load( DEV_OPEN_ID fid, const char *path );
extern WSN_ERR_NO bdd_vid_info( DEV_OPEN_ID fid, bdd_vid_info_t *info );
extern WSN_ERR_NO bdd_vid_play( DEV_OPEN_ID fid );
extern WSN_ERR_NO bdd_vid_pause( DEV_OPEN_ID fid );
extern WSN_ERR_NO bdd_vid_seek( DEV_OPEN_ID fid, WSN_U32 position_ms );
extern WSN_ERR_NO bdd_vid_stop( DEV_OPEN_ID fid );
extern WSN_ERR_NO bdd_vid_unload( DEV_OPEN_ID fid );
extern WSN_ERR_NO bdd_vid_status( DEV_OPEN_ID fid, bdd_vid_status_t *status );
extern WSN_ERR_NO bdd_vid_grab( DEV_OPEN_ID fid, bdd_vid_grab_t *grab );
extern WSN_ERR_NO bdd_vid_audio( DEV_OPEN_ID fid, bdd_vid_audio_t *pcm );

#endif /* BDD_VIDEO_H_ */
