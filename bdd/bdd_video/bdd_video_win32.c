/**
 * @file bdd_video_win32.c
 * Windows 模拟器上的 BDD "video" 设备：经由 Windows Media Foundation 播放
 * MP4 / MPEG-TS，并通过 dev_ioctl(GRAB) 输出 RGB565 帧。
 *
 * 为什么这里会有真实线程
 * ----------------------------------
 * wsnOS 把每个任务都作为进程主线程上的 fiber 运行，因此任务绝不能阻塞：
 * 整个系统都会随之停摆。Media Foundation 在阻塞调用中解码
 * （IMFSourceReader::ReadSample 会等待下一帧）。因此本驱动启动两个 Win32
 * 线程——一个负责视频流，一个负责音频流——而 RTOS 一侧只从槽位中复制一个
 * 已完成的帧，或从环形缓冲区中取走 PCM。
 *
 * 这些线程从头到尾独占各自的 IMFSourceReader（创建、定位、读取和释放都在
 * 使用它的那个线程上完成）。它们只共享 VID_CTX 中的少量状态，由
 * CRITICAL_SECTION 保护，并且从不调用 wsnOS：不调用 wsn_mem_alloc()，不
 * 调用 wsn_printf()——RTOS 的堆和控制台不是线程安全的。malloc()/free()
 * 来自 CRT，是线程安全的。
 *
 * 时钟
 * -----
 * 播放由同一个墙钟（QueryPerformanceCounter）锚定：`anchor_ms` 是 `t0`
 * 时刻的媒体位置。满足下式时显示一个样本
 *
 *     anchor_ms + (now - t0) >= anchor_ms + (sample_pts - origin)
 *
 * 其中 `origin` 是上次 seek 之后第一个样本的 PTS（因此时间戳从任意值开始的
 * 流——捕获的 TS 常常如此——播放起来与从零开始的 MP4 完全一样）。两路流
 * 使用同一个 origin，所以画面和声音能保持同步。seek 会重置 origin，暂停
 * 会把锚点向前移动。
 *
 * 画面通路
 * ------------
 * 源读取器被要求以*原生*尺寸输出 RGB32，MF 总能提供这种格式（它会插入
 * 一个视频处理器做颜色转换）。在这类机器上 MF 无法缩放（源读取器会以
 * MF_E_INVALIDMEDIATYPE 拒绝缩放的 RGB32 输出类型），因此适配到调用方
 * 框内的工作在这里一趟完成：直接从 RGB32 各行最近邻采样到 RGB565 像素，
 * 源列偏移按输出宽度预先计算。400x300 的一帧约 12 万像素——远不到
 * 一毫秒。
 *
 * 音频通路
 * ----------
 * 音频读取器被要求输出 22050 Hz / 单声道 / 16 位 PCM——即扬声器自己的
 * 默认格式——字节进入一个小环形缓冲区，调用方用 ioctl(AUDIO) 取走并写入
 * "/vbus/speaker"。本设备有意不打开扬声器：同一时刻只能有一个 BDD 设备
 * 持有它，os.video 正是以这种方式与 os.audio 共用它的。
 */

#include "wsn_internal.h"
#include "wsn_platform.h"

#include "bdd_video.h"

#if ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )

#define COBJMACROS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fs.h"

/*----------------------------------------------------------------------------
 * 可调参数
 *--------------------------------------------------------------------------*/
#define VID_SLOTS           3u      /* 在途的已解码帧数                   */
#define VID_DEF_BOX         400u    /* 默认输出框（手表面板）             */
#define VID_AUDIO_PCM_RATE  22050u  /* 要求 MF 把音频转换成的采样率       */
#define VID_RING_BYTES      ( 16u * 1024u )   /* 约 0.37 s 的 PCM      */
#define VID_LOAD_TIMEOUT_MS 8000u
#define VID_AUDIO_TIMEOUT_MS 2000u
#define VID_JOIN_TIMEOUT_MS 5000u

#define VID_STOPPED         0
#define VID_PLAYING         1
#define VID_PAUSED          2

/*----------------------------------------------------------------------------
 * 状态
 *--------------------------------------------------------------------------*/
typedef struct VID_CTX
{
    wchar_t        *url;
    IMFAttributes  *attrs;
    bdd_vid_box_t   box;

    CRITICAL_SECTION lock;
    HANDLE           wake;        /* 播放 / 暂停 / seek / 退出          */
    HANDLE           info_evt;    /* 几何信息已解析（或加载失败）       */
    HANDLE           audio_evt;   /* 音频流已配置                      */
    HANDLE           vth;
    HANDLE           ath;

    volatile LONG    quit;
    volatile LONG    state;       /* VID_STOPPED / PLAYING / PAUSED      */
    volatile LONG    seek_gen;    /* 由 SEEK / STOP 递增                */
    LONG             seek_ms;
    volatile LONG    seek_seen_v;
    volatile LONG    seek_seen_a;
    volatile LONG    eos;

    /* 加载握手 */
    volatile LONG    load_state;  /* 0 加载中，1 就绪，2 失败          */
    LONG             load_err;    /* load_state == 2 时的 HRESULT       */
    LONG             has_video;
    LONG             src_w, src_h;
    LONG             out_w, out_h;
    LONG             fps;
    LONG             duration_ms;
    LONG             audio_rate;  /* 源布局，0 = 无音频流              */
    LONG             audio_ch;
    LONG             audio_ok;    /* PCM 确实可用                      */

    /* 画面 */
    WSN_U8          *slot[VID_SLOTS];
    LONG             latest;      /* 最新帧的槽位下标                  */
    LONG             seq;         /* 发布计数器                        */
    LONG             frames;
    UINT32          *xmap;        /* 每个输出列对应的源字节偏移        */
    LONG             stride;      /* 当前类型的 RGB32 stride           */
    LONG             img_bytes;

    /* 时钟 */
    LONGLONG         anchor_ms;   /* t0 时刻的媒体位置                 */
    LONGLONG         t0;          /* QPC 计数                          */
    LONGLONG         freq;
    LONGLONG         origin_ms;   /* seek 之后第一个样本的 PTS         */
    LONG             origin_gen;  /* origin 所属的 seek 代数           */

    /* 声音 */
    WSN_U8          *ring;
    LONG             ring_cap;
    LONG             ring_len;
    LONG             ring_tail;
    LONGLONG         audio_bytes;
} VID_CTX;

static VID_CTX      *g_vid;
static int           g_mf_started;
static bdd_vid_box_t g_vid_box = { VID_DEF_BOX, VID_DEF_BOX };

static WSN_DRIVER        video_drv;
static WSN_DEVICE        video_dev;
static WSN_DEV_OPERATION video_ops;

/*----------------------------------------------------------------------------
 * 小型辅助函数
 *--------------------------------------------------------------------------*/
static LONGLONG vid_qpc( WSN_VOID )
{
    LARGE_INTEGER q;

    QueryPerformanceCounter( &q );
    return q.QuadPart;
}

static LONGLONG vid_elapsed_ms( VID_CTX *c, LONGLONG since )
{
    if( c->freq <= 0 ) {
        return 0;
    }
    return ( ( vid_qpc() - since ) * 1000 ) / c->freq;
}

/* 播放时钟的媒体位置，单位为毫秒。 */
static LONGLONG vid_position_ms( VID_CTX *c )
{
    LONGLONG p = c->anchor_ms;

    if( c->state == VID_PLAYING ) {
        p += vid_elapsed_ms( c, c->t0 );
    }
    return p;
}

/* 重置时钟，使 `media_ms` 成为“现在”。 */
static WSN_VOID vid_clock_reset_locked( VID_CTX *c, LONGLONG media_ms )
{
    c->anchor_ms = media_ms;
    c->t0        = vid_qpc();
}

static void vid_set_u64( IMFMediaType *mt, const GUID *key, UINT32 hi, UINT32 lo )
{
    IMFMediaType_SetUINT64( mt, key, ( (UINT64)hi << 32 ) | lo );
}

static void vid_get_u64( IMFMediaType *mt, const GUID *key, UINT32 *hi, UINT32 *lo )
{
    UINT64 v = 0;

    *hi = 0;
    *lo = 0;
    if( SUCCEEDED( IMFMediaType_GetUINT64( mt, key, &v ) ) ) {
        *hi = (UINT32)( v >> 32 );
        *lo = (UINT32)( v & 0xFFFFFFFFu );
    }
}

/* 把脚本/驱动传来的路径映射成 MFCreateSourceReaderFromURL 能接受的形式。
 *   "http://", "https://", "rtsp://", ...   原样透传
 *   "C:/clips/a.ts", "\\\\server\\share"    原样透传
 *   其他                                    设备卷：fs_root() + path */
static int vid_make_url( const char *path, wchar_t *out, int cap )
{
    char        buf[FS_MAX_PATH * 2];
    const char *p = path;
    const char *root;
    int         n;

    if( path == NULL || path[0] == '\0' || cap < 8 ) {
        return 0;
    }
    if( strstr( p, "://" ) != NULL ||
        ( p[1] == ':' && ( ( p[0] >= 'A' && p[0] <= 'Z' ) ||
                           ( p[0] >= 'a' && p[0] <= 'z' ) ) ) ||
        ( p[0] == '\\' && p[1] == '\\' ) ) {
        n = snprintf( buf, sizeof( buf ), "%s", p );
    } else {
        root = fs_root();
        if( p[0] == '/' ) {
            p++;
        }
        if( root != NULL && root[0] != '\0' ) {
            n = snprintf( buf, sizeof( buf ), "%s/%s", root, p );
        } else {
            n = snprintf( buf, sizeof( buf ), "%s", p );
        }
    }
    if( n <= 0 || (size_t)n >= sizeof( buf ) ) {
        return 0;
    }
    return MultiByteToWideChar( CP_UTF8, 0, buf, -1, out, cap ) > 0;
}

/*----------------------------------------------------------------------------
 * 画面
 *--------------------------------------------------------------------------*/
/* 把 RGB32 各行最近邻复制成 RGB565 画面。对于自底向上的缓冲区，MF 会报告
 * 负的 stride，此时内存中的第一个字节是左下角像素。 */
static WSN_VOID vid_blit( const WSN_U8 *src, LONG stride, LONG sw, LONG sh,
                          WSN_U8 *dst, LONG ow, LONG oh, const UINT32 *xmap )
{
    LONG y;

    for( y = 0; y < oh; y++ ) {

        LONG          sy = (LONG)( ( (LONGLONG)y * sh ) / oh );
        const WSN_U8 *row;
        WSN_U16      *d = (WSN_U16 *)( dst + (size_t)y * (size_t)ow * 2u );
        LONG          x;

        if( sy >= sh ) {
            sy = sh - 1;
        }
        if( stride >= 0 ) {
            row = src + (size_t)sy * (size_t)stride;
        } else {
            row = src + (size_t)( sh - 1 - sy ) * (size_t)( -stride );
        }
        for( x = 0; x < ow; x++ ) {
            const WSN_U8 *p = row + xmap[x];      /* B, G, R, A */
            d[x] = (WSN_U16)( ( (WSN_U16)( p[2] & 0xF8u ) << 8 ) |
                              ( (WSN_U16)( p[1] & 0xFCu ) << 3 ) |
                                (WSN_U16)( p[0] >> 3 ) );
        }
    }
}

/* blit 会访问的源字节数：最后一行加上它的最后一个像素。 */
static WSN_U32 vid_src_need( LONG stride, LONG sw, LONG sh )
{
    LONG mag = ( stride >= 0 ) ? stride : -stride;

    return (WSN_U32)( (size_t)( sh - 1 ) * (size_t)mag + (size_t)sw * 4u );
}

/* 读取读取器当前的视频类型并让帧存储与之匹配。流开始时使用一次，之后每当
 * MF 报告类型改变（例如自适应流切换分辨率）时再次使用。 */
static WSN_U32 vid_apply_video_type( VID_CTX *c, IMFSourceReader *rd )
{
    IMFMediaType *cur = NULL;
    IMFMediaType *out = NULL;
    HRESULT       hr;
    UINT32        sw = 0, sh = 0, num = 0, den = 0, stride = 0;
    LONG          bw, bh, ow, oh, i;
    WSN_U8       *new_slot[VID_SLOTS];
    UINT32       *new_xmap;

    hr = IMFSourceReader_GetCurrentMediaType( rd, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur );
    if( cur != NULL ) {
        vid_get_u64( cur, &MF_MT_FRAME_SIZE, &sw, &sh );
        vid_get_u64( cur, &MF_MT_FRAME_RATE, &num, &den );
        IMFMediaType_Release( cur );
        cur = NULL;
    }
    if( FAILED( hr ) || sw == 0 || sh == 0 ) {
        return (WSN_U32)WSN_ERR_DEV_OPEN;      /* 没有画面流 */
    }

    /* 要求以原生尺寸输出 RGB32。改变缩放的请求会被 MF 拒绝，因此这里只
     * 指定格式。 */
    hr = MFCreateMediaType( &out );
    if( FAILED( hr ) ) {
        return (WSN_U32)WSN_ERR_MEM_SIZE;
    }
    IMFMediaType_SetGUID( out, &MF_MT_MAJOR_TYPE, &MFMediaType_Video );
    IMFMediaType_SetGUID( out, &MF_MT_SUBTYPE, &MFVideoFormat_RGB32 );
    vid_set_u64( out, &MF_MT_FRAME_SIZE, sw, sh );
    if( num != 0 && den != 0 ) {
        vid_set_u64( out, &MF_MT_FRAME_RATE, num, den );
    }
    vid_set_u64( out, &MF_MT_PIXEL_ASPECT_RATIO, 1, 1 );
    IMFMediaType_SetUINT32( out, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive );

    hr = IMFSourceReader_SetCurrentMediaType( rd, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                              NULL, out );
    IMFMediaType_Release( out );
    if( FAILED( hr ) ) {
        c->load_err = (LONG)hr;
        return (WSN_U32)WSN_ERR_DEV_IOCTL;
    }

    /* 读取器会告诉我们它实际产生的 stride 和方向。 */
    if( SUCCEEDED( IMFSourceReader_GetCurrentMediaType( rd,
                        (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur ) ) && cur != NULL ) {
        IMFMediaType_GetUINT32( cur, &MF_MT_DEFAULT_STRIDE, &stride );
        {
            UINT32 w2 = 0, h2 = 0;

            vid_get_u64( cur, &MF_MT_FRAME_SIZE, &w2, &h2 );
            if( w2 != 0 && h2 != 0 ) {
                sw = w2;
                sh = h2;
            }
        }
        IMFMediaType_Release( cur );
        cur = NULL;
    }
    if( (LONG)stride == 0 || ( (LONG)stride < (LONG)( sw * 4u ) &&
                               (LONG)stride > -(LONG)( sw * 4u ) ) ) {
        stride = sw * 4u;                   /* 紧密排列，自顶向下 */
    }

    /* 在保持宽高比的前提下把源适配到调用方的框中。 */
    bw = ( c->box.width  != 0 ) ? (LONG)c->box.width  : (LONG)VID_DEF_BOX;
    bh = ( c->box.height != 0 ) ? (LONG)c->box.height : (LONG)VID_DEF_BOX;
    if( (LONGLONG)sw * bh >= (LONGLONG)bw * sh ) {
        ow = bw;
        oh = (LONG)( ( (LONGLONG)bw * sh ) / sw );
    } else {
        oh = bh;
        ow = (LONG)( ( (LONGLONG)bh * sw ) / sh );
    }
    if( ow < 2 ) ow = 2;
    if( oh < 2 ) oh = 2;
    ow &= ~1;                           /* 偶数尺寸：每像素 2 字节 */
    oh &= ~1;
    if( oh == 0 ) oh = 2;

    if( c->xmap != NULL && ow == c->out_w && oh == c->out_h &&
        (LONG)sw == c->src_w && (LONG)sh == c->src_h && (LONG)stride == c->stride ) {
        c->fps = ( den != 0 ) ? (LONG)( ( num + den / 2 ) / den ) : c->fps;
        return 0;                       /* 没有变化 */
    }

    new_xmap = (UINT32 *)malloc( (size_t)ow * sizeof( UINT32 ) );
    if( new_xmap == NULL ) {
        return (WSN_U32)WSN_ERR_MEM_SIZE;
    }
    for( i = 0; i < ow; i++ ) {
        new_xmap[i] = (UINT32)( ( (LONGLONG)i * sw ) / ow ) * 4u;
    }
    for( i = 0; i < (LONG)VID_SLOTS; i++ ) {
        new_slot[i] = (WSN_U8 *)malloc( (size_t)ow * (size_t)oh * 2u );
        if( new_slot[i] == NULL ) {
            while( i-- > 0 ) {
                free( new_slot[i] );
            }
            free( new_xmap );
            return (WSN_U32)WSN_ERR_MEM_SIZE;
        }
    }

    EnterCriticalSection( &c->lock );
    for( i = 0; i < (LONG)VID_SLOTS; i++ ) {
        if( c->slot[i] != NULL ) {
            free( c->slot[i] );
        }
        c->slot[i] = new_slot[i];
    }
    if( c->xmap != NULL ) {
        free( c->xmap );
    }
    c->xmap     = new_xmap;
    c->src_w    = (LONG)sw;
    c->src_h    = (LONG)sh;
    c->out_w    = ow;
    c->out_h    = oh;
    c->stride   = (LONG)stride;
    c->img_bytes = ow * oh * 2;
    c->fps      = ( den != 0 ) ? (LONG)( ( num + den / 2 ) / den ) : 0;
    c->latest   = -1;                   /* 读取方不得使用过期的槽位 */
    c->seq++;
    LeaveCriticalSection( &c->lock );

    c->has_video = 1;
    return 0;
}

/* 把样本转换到一个空闲槽位中并发布。被写入的槽位永远不是读取方能看到的那
 * 个；转换在锁内进行，因此类型变更可以随时交换缓冲区。 */
static WSN_VOID vid_publish_sample( VID_CTX *c, IMFSample *sample )
{
    IMFMediaBuffer *buf = NULL;
    BYTE           *p = NULL;
    DWORD           len = 0;

    if( FAILED( IMFSample_ConvertToContiguousBuffer( sample, &buf ) ) || buf == NULL ) {
        return;
    }
    if( FAILED( IMFMediaBuffer_Lock( buf, &p, NULL, &len ) ) ) {
        IMFMediaBuffer_Release( buf );
        return;
    }

    EnterCriticalSection( &c->lock );
    if( c->xmap != NULL && len >= vid_src_need( c->stride, c->src_w, c->src_h ) ) {

        LONG slot = ( c->latest < 0 ) ? 0 : ( c->latest + 1 ) % (LONG)VID_SLOTS;

        vid_blit( p, c->stride, c->src_w, c->src_h,
                  c->slot[slot], c->out_w, c->out_h, c->xmap );
        c->latest = slot;
        c->seq++;
        c->frames++;
    }
    LeaveCriticalSection( &c->lock );

    IMFMediaBuffer_Unlock( buf );
    IMFMediaBuffer_Release( buf );
}

/* 等待播放时钟到达 `due_ms`。返回 1 表示时间到，返回 0 表示播放已停止
 * 或发生了 seek。 */
static int vid_wait_due( VID_CTX *c, LONGLONG due_ms, volatile LONG *seen )
{
    for( ;; ) {

        LONGLONG wait;

        if( c->quit ) {
            return 0;
        }
        if( c->seek_gen != *seen ) {
            return 0;
        }
        if( c->state != VID_PLAYING ) {
            return 0;
        }
        wait = due_ms - vid_position_ms( c );
        if( wait <= 0 ) {
            return 1;
        }
        if( wait > 100 ) {
            wait = 100;             /* 足够频繁地重新检查标志 */
        }
        WaitForSingleObject( c->wake, (DWORD)wait );
    }
}

/* 本次播放的媒体时间原点：上次 seek 之后第一个样本的 PTS，两路流共用
 * （见文件头）。来自更早 seek 代数的样本不得移动它。 */
static LONGLONG vid_origin( VID_CTX *c, LONGLONG pts_ms, LONG gen )
{
    LONGLONG origin;

    EnterCriticalSection( &c->lock );
    if( c->origin_gen < gen ) {
        c->origin_ms  = pts_ms;
        c->origin_gen = gen;
    }
    origin = c->origin_ms;
    LeaveCriticalSection( &c->lock );
    return origin;
}

static WSN_VOID vid_seek_reader( IMFSourceReader *rd, LONG position_ms )
{
    PROPVARIANT pv;

    PropVariantInit( &pv );
    pv.vt            = VT_I8;
    pv.hVal.QuadPart = (LONGLONG)position_ms * 10000;
    (void)IMFSourceReader_SetCurrentPosition( rd, &GUID_NULL, &pv );
    PropVariantClear( &pv );
}

static WSN_VOID vid_mark_eos( VID_CTX *c, LONGLONG last_pts_ms )
{
    EnterCriticalSection( &c->lock );
    c->eos = 1;
    c->state = VID_PAUSED;
    vid_clock_reset_locked( c, ( c->duration_ms > 0 ) ? (LONGLONG)c->duration_ms : last_pts_ms );
    LeaveCriticalSection( &c->lock );
    SetEvent( c->wake );
}

/*----------------------------------------------------------------------------
 * 视频线程
 *--------------------------------------------------------------------------*/
static DWORD WINAPI vid_video_proc( LPVOID param )
{
    VID_CTX         *c = (VID_CTX *)param;
    IMFSourceReader *rd = NULL;
    HRESULT          hr;
    LONGLONG         last_pts = 0;

    (void)CoInitializeEx( NULL, COINIT_MULTITHREADED );
    SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL );

    hr = MFCreateSourceReaderFromURL( c->url, c->attrs, &rd );
    if( FAILED( hr ) || rd == NULL ) {
        c->load_err   = (LONG)hr;
        c->load_state = 2;
        SetEvent( c->info_evt );
        return 0;
    }

    if( vid_apply_video_type( c, rd ) != 0 ) {
        /* 纯音频流仍然是一个有效的设备。 */
        if( c->load_err != 0 ) {
            c->load_state = 2;
            SetEvent( c->info_evt );
            IMFSourceReader_Release( rd );
            return 0;
        }
        c->has_video = 0;
    }

    {
        PROPVARIANT pv;

        PropVariantInit( &pv );
        if( SUCCEEDED( IMFSourceReader_GetPresentationAttribute(
                           rd, (DWORD)MF_SOURCE_READER_MEDIASOURCE,
                           &MF_PD_DURATION, &pv ) ) ) {
            c->duration_ms = (LONG)( pv.uhVal.QuadPart / 10000 );
        }
        PropVariantClear( &pv );
    }

    /* 音频流看起来是什么样，这样即使音频线程尚未完成设置，INFO 也能
     * 报告它。 */
    {
        IMFMediaType *mt = NULL;

        if( SUCCEEDED( IMFSourceReader_GetCurrentMediaType( rd,
                        (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &mt ) ) && mt != NULL ) {
            UINT32 ch = 0, rate = 0;

            IMFMediaType_GetUINT32( mt, &MF_MT_AUDIO_NUM_CHANNELS, &ch );
            IMFMediaType_GetUINT32( mt, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate );
            c->audio_rate = (LONG)rate;
            c->audio_ch   = (LONG)ch;
            IMFMediaType_Release( mt );
        }
    }

    c->load_state = 1;
    SetEvent( c->info_evt );

    while( !c->quit ) {

        DWORD     flags = 0, actual = 0;
        LONGLONG  ts = 0;
        IMFSample *sample = NULL;
        LONG      gen;
        LONGLONG  pts_ms, due;

        if( c->state != VID_PLAYING || !c->has_video ) {
            WaitForSingleObject( c->wake, 50 );
            continue;
        }

        gen = c->seek_gen;
        if( gen != c->seek_seen_v ) {
            c->seek_seen_v = gen;
            vid_seek_reader( rd, c->seek_ms );
            continue;
        }

        hr = IMFSourceReader_ReadSample( rd, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                         0u, &actual, &flags, &ts, &sample );
        if( FAILED( hr ) || ( flags & MF_SOURCE_READERF_ENDOFSTREAM ) ) {
            if( sample != NULL ) {
                IMFSample_Release( sample );
            }
            vid_mark_eos( c, last_pts );
            /* 保持存活：应用程序可能会倒回并再次播放。 */
            gen = c->seek_gen;
            while( !c->quit && c->seek_gen == gen ) {
                WaitForSingleObject( c->wake, 50 );
            }
            continue;
        }
        if( flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED ) {
            (void)vid_apply_video_type( c, rd );
        }
        if( sample == NULL ) {
            continue;               /* 流时钟节拍 / 间隙 */
        }

        pts_ms = ts / 10000;
        due    = c->anchor_ms + ( pts_ms - vid_origin( c, pts_ms, gen ) );

        (void)vid_wait_due( c, due, &c->seek_seen_v );
        if( c->seek_gen == gen && !c->quit ) {
            vid_publish_sample( c, sample );
            last_pts = pts_ms;
        }
        IMFSample_Release( sample );
    }

    IMFSourceReader_Release( rd );
    return 0;
}

/*----------------------------------------------------------------------------
 * 音频线程
 *--------------------------------------------------------------------------*/
/* 把 PCM 追加到环形缓冲区，满时等待（这就是解码器的背压：它最多只比
 * 扬声器超前一个环的量）。 */
static WSN_VOID vid_ring_put( VID_CTX *c, const WSN_U8 *data, LONG len )
{
    while( len > 0 && !c->quit ) {

        LONG space, chunk;

        EnterCriticalSection( &c->lock );
        space = c->ring_cap - c->ring_len;
        chunk = ( len < space ) ? len : space;
        if( chunk > 0 ) {

            LONG tail  = ( c->ring_tail + c->ring_len ) % c->ring_cap;
            LONG first = c->ring_cap - tail;

            if( chunk > first ) {
                memcpy( c->ring + tail, data, (size_t)first );
                memcpy( c->ring, data + first, (size_t)( chunk - first ) );
            } else {
                memcpy( c->ring + tail, data, (size_t)chunk );
            }
            c->ring_len += chunk;
            c->audio_bytes += chunk;
        }
        LeaveCriticalSection( &c->lock );

        if( chunk == 0 ) {
            WaitForSingleObject( c->wake, 10 );
            continue;
        }
        data += chunk;
        len  -= chunk;
    }
}

static WSN_U32 vid_setup_audio( IMFSourceReader *rd )
{
    IMFMediaType *out = NULL;
    HRESULT       hr;

    hr = MFCreateMediaType( &out );
    if( FAILED( hr ) ) {
        return (WSN_U32)WSN_ERR_MEM_SIZE;
    }
    IMFMediaType_SetGUID( out, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio );
    IMFMediaType_SetGUID( out, &MF_MT_SUBTYPE, &MFAudioFormat_PCM );
    IMFMediaType_SetUINT32( out, &MF_MT_AUDIO_NUM_CHANNELS, 1 );
    IMFMediaType_SetUINT32( out, &MF_MT_AUDIO_SAMPLES_PER_SECOND, VID_AUDIO_PCM_RATE );
    IMFMediaType_SetUINT32( out, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16 );
    IMFMediaType_SetUINT32( out, &MF_MT_AUDIO_BLOCK_ALIGNMENT, 2 );
    IMFMediaType_SetUINT32( out, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, VID_AUDIO_PCM_RATE * 2u );

    hr = IMFSourceReader_SetCurrentMediaType( rd, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM,
                                              NULL, out );
    IMFMediaType_Release( out );
    return ( SUCCEEDED( hr ) ) ? 0u : (WSN_U32)WSN_ERR_DEV_IOCTL;
}

static DWORD WINAPI vid_audio_proc( LPVOID param )
{
    VID_CTX         *c = (VID_CTX *)param;
    IMFSourceReader *rd = NULL;
    HRESULT          hr;
    int              have_audio = 0;

    (void)CoInitializeEx( NULL, COINIT_MULTITHREADED );

    hr = MFCreateSourceReaderFromURL( c->url, c->attrs, &rd );
    if( SUCCEEDED( hr ) && rd != NULL && vid_setup_audio( rd ) == 0 ) {
        have_audio = 1;
        c->audio_ok = 1;
    }
    SetEvent( c->audio_evt );

    while( !c->quit && have_audio ) {

        DWORD     flags = 0, actual = 0;
        LONGLONG  ts = 0;
        IMFSample *sample = NULL;
        LONG      gen;
        LONGLONG  pts_ms;

        if( c->state != VID_PLAYING ) {
            WaitForSingleObject( c->wake, 50 );
            continue;
        }

        gen = c->seek_gen;
        if( gen != c->seek_seen_a ) {
            c->seek_seen_a = gen;
            vid_seek_reader( rd, c->seek_ms );
            EnterCriticalSection( &c->lock );
            c->ring_len  = 0;
            c->ring_tail = 0;
            LeaveCriticalSection( &c->lock );
            continue;
        }

        hr = IMFSourceReader_ReadSample( rd, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM,
                                         0u, &actual, &flags, &ts, &sample );
        if( FAILED( hr ) || ( flags & MF_SOURCE_READERF_ENDOFSTREAM ) ) {
            if( sample != NULL ) {
                IMFSample_Release( sample );
            }
            /* 保持存活：倒回（播放结束后再次 PLAY）会通过 seek 代数把这个
             * 读取器定位回开头。 */
            while( !c->quit && c->seek_gen == gen ) {
                WaitForSingleObject( c->wake, 50 );
            }
            continue;
        }
        if( sample == NULL ) {
            continue;
        }

        pts_ms = ts / 10000;
        if( vid_wait_due( c, c->anchor_ms + ( pts_ms - vid_origin( c, pts_ms, gen ) ),
                          &c->seek_seen_a ) ) {

            IMFMediaBuffer *buf = NULL;

            if( SUCCEEDED( IMFSample_ConvertToContiguousBuffer( sample, &buf ) ) && buf != NULL ) {
                BYTE  *p = NULL;
                DWORD  len = 0;

                if( SUCCEEDED( IMFMediaBuffer_Lock( buf, &p, NULL, &len ) ) ) {
                    vid_ring_put( c, p, (LONG)len );
                    IMFMediaBuffer_Unlock( buf );
                }
                IMFMediaBuffer_Release( buf );
            }
        }
        IMFSample_Release( sample );
    }

    if( rd != NULL ) {
        IMFSourceReader_Release( rd );
    }
    return 0;
}

/*----------------------------------------------------------------------------
 * 生命周期
 *--------------------------------------------------------------------------*/
static int vid_join( VID_CTX *c, HANDLE thread )
{
    LARGE_INTEGER freq, now;
    LONGLONG      deadline;

    QueryPerformanceFrequency( &freq );
    QueryPerformanceCounter( &now );
    deadline = now.QuadPart + ( (LONGLONG)VID_JOIN_TIMEOUT_MS * freq.QuadPart ) / 1000;

    for( ;; ) {
        SetEvent( c->wake );            /* 不断打断它的等待 */
        if( WaitForSingleObject( thread, 50 ) == WAIT_OBJECT_0 ) {
            return 1;
        }
        QueryPerformanceCounter( &now );
        if( now.QuadPart >= deadline ) {
            return 0;
        }
    }
}

/* 停止线程并释放一切。两个线程都已结束且上下文真正销毁时返回 0；若有一个
 * 线程不得不被放弃则返回 1（此时上下文被有意泄漏：仍有存活的线程在使用
 * 它）。 */
static int vid_ctx_destroy( VID_CTX *c )
{
    int  abandoned = 0;
    LONG i;

    if( c == NULL ) {
        return 0;
    }
    c->quit = 1;
    SetEvent( c->wake );

    if( c->vth != NULL ) {
        if( !vid_join( c, c->vth ) ) {
            abandoned = 1;
            wsn_printf( "[video] video decoder thread did not stop\r\n" );
        }
        CloseHandle( c->vth );
        c->vth = NULL;
    }
    if( c->ath != NULL ) {
        if( !vid_join( c, c->ath ) ) {
            abandoned = 1;
            wsn_printf( "[video] audio decoder thread did not stop\r\n" );
        }
        CloseHandle( c->ath );
        c->ath = NULL;
    }

    if( abandoned ) {
        wsn_printf( "[video] leaving that thread's state in place\r\n" );
        return 1;
    }

    for( i = 0; i < (LONG)VID_SLOTS; i++ ) {
        if( c->slot[i] != NULL ) {
            free( c->slot[i] );
        }
    }
    if( c->xmap != NULL ) {
        free( c->xmap );
    }
    if( c->ring != NULL ) {
        free( c->ring );
    }
    if( c->attrs != NULL ) {
        IMFAttributes_Release( c->attrs );
    }
    if( c->url != NULL ) {
        free( c->url );
    }
    DeleteCriticalSection( &c->lock );
    if( c->wake != NULL )      CloseHandle( c->wake );
    if( c->info_evt != NULL )  CloseHandle( c->info_evt );
    if( c->audio_evt != NULL ) CloseHandle( c->audio_evt );
    free( c );
    return 0;
}

static WSN_U32 vid_unload( WSN_VOID )
{
    if( g_vid != NULL ) {
        if( vid_ctx_destroy( g_vid ) != 0 ) {
            /* 线程仍然存活：保留指针，以便之后的 unload 重试，而不是在
             * 同一设备上再启动第二个解码器。 */
            return (WSN_U32)WSN_ERR_DEV_CLOSE;
        }
        g_vid = NULL;
    }
    return 0;
}

static WSN_U32 vid_load( const char *path )
{
    VID_CTX *c;
    wchar_t  url[MAX_PATH * 2];
    LARGE_INTEGER freq;

    if( g_vid != NULL ) {
        WSN_U32 rc = vid_unload();

        if( rc != 0 ) {
            return rc;
        }
    }
    if( !g_mf_started ) {
        return (WSN_U32)WSN_ERR_DEV_OPEN;
    }
    if( !vid_make_url( path, url, (int)( sizeof( url ) / sizeof( url[0] ) ) ) ) {
        return (WSN_U32)WSN_ERR_PATH_INVALID;
    }

    c = (VID_CTX *)calloc( 1, sizeof( VID_CTX ) );
    if( c == NULL ) {
        return (WSN_U32)WSN_ERR_MEM_SIZE;
    }
    InitializeCriticalSection( &c->lock );
    c->wake      = CreateEvent( NULL, FALSE, FALSE, NULL );
    c->info_evt  = CreateEvent( NULL, FALSE, FALSE, NULL );
    c->audio_evt = CreateEvent( NULL, FALSE, FALSE, NULL );
    c->url       = (wchar_t *)malloc( ( wcslen( url ) + 1 ) * sizeof( wchar_t ) );
    c->ring      = (WSN_U8 *)malloc( (size_t)VID_RING_BYTES );
    if( c->wake == NULL || c->info_evt == NULL || c->audio_evt == NULL ||
        c->url == NULL || c->ring == NULL ) {
        g_vid = c;
        (void)vid_ctx_destroy( c );
        g_vid = NULL;
        return (WSN_U32)WSN_ERR_MEM_SIZE;
    }
    wcscpy( c->url, url );

    c->box        = g_vid_box;
    c->state      = VID_STOPPED;
    c->latest     = -1;
    c->origin_gen = -1;             /* 强制获取第一个 origin */
    c->ring_cap   = (LONG)VID_RING_BYTES;

    QueryPerformanceFrequency( &freq );
    c->freq = ( freq.QuadPart > 0 ) ? freq.QuadPart : 1000000;

    if( FAILED( MFCreateAttributes( &c->attrs, 2 ) ) ) {
        g_vid = c;
        (void)vid_ctx_destroy( c );
        g_vid = NULL;
        return (WSN_U32)WSN_ERR_MEM_SIZE;
    }
    IMFAttributes_SetUINT32( c->attrs, &MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE );

    g_vid = c;

    c->vth = CreateThread( NULL, 0, vid_video_proc, c, 0, NULL );
    if( c->vth == NULL ) {
        (void)vid_unload();
        return (WSN_U32)WSN_ERR_DEV_OPEN;
    }
    c->ath = CreateThread( NULL, 0, vid_audio_proc, c, 0, NULL );

    /* 等待解复用器：几何信息、时长和首批媒体类型。 */
    if( WaitForSingleObject( c->info_evt, VID_LOAD_TIMEOUT_MS ) != WAIT_OBJECT_0 ||
        c->load_state != 1 ) {
        wsn_printf( "[video] cannot open '%s' (hr=0x%08lx)\r\n",
                    path, (unsigned long)( c->load_err ? c->load_err : 0xFFFFFFFFu ) );
        (void)vid_unload();
        return (WSN_U32)WSN_ERR_DEV_OPEN;
    }

    if( c->audio_rate != 0 ) {
        (void)WaitForSingleObject( c->audio_evt, VID_AUDIO_TIMEOUT_MS );
    }

    wsn_printf( "[video] %s: %ldx%ld -> %ldx%ld, %ld ms%s\r\n",
                path, (long)c->src_w, (long)c->src_h,
                (long)c->out_w, (long)c->out_h, (long)c->duration_ms,
                ( c->audio_ok ) ? ", audio" : "" );
    return 0;
}

/*----------------------------------------------------------------------------
 * BDD 操作
 *--------------------------------------------------------------------------*/
static WSN_U32 video_open( pWSN_DEVICE dev )
{
    (void)dev;
    return 0;
}

static WSN_U32 video_close( pWSN_DEVICE dev )
{
    (void)dev;
    (void)vid_unload();
    return 0;
}

static WSN_U32 video_read( pWSN_DEVICE dev, WSN_U8 *data, WSN_U32 len )
{
    (void)dev;

    if( g_vid == NULL || g_vid->latest < 0 ) {
        return WSN_ERR_DEV_READ;
    }
    if( data == WSN_NULL || len < (WSN_U32)g_vid->img_bytes ) {
        return WSN_ERR_PARAM;
    }
    EnterCriticalSection( &g_vid->lock );
    if( g_vid->latest >= 0 ) {
        memcpy( data, g_vid->slot[g_vid->latest], (size_t)g_vid->img_bytes );
    }
    LeaveCriticalSection( &g_vid->lock );
    return 0;
}

static WSN_U32 video_write( pWSN_DEVICE dev, WSN_U8 *data, WSN_U32 len )
{
    (void)dev; (void)data; (void)len;
    return WSN_ERR_PARAM;
}

static WSN_U32 video_ioctl( pWSN_DEVICE dev, WSN_U32 cmd, WSN_VOID *arg )
{
    (void)dev;

    switch( cmd ) {

    case BDD_VID_IOCTL_BOX:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        g_vid_box = *(bdd_vid_box_t *)arg;
        if( g_vid_box.width  == 0 ) g_vid_box.width  = VID_DEF_BOX;
        if( g_vid_box.height == 0 ) g_vid_box.height = VID_DEF_BOX;
        if( g_vid_box.width  > 1024u ) g_vid_box.width  = 1024u;
        if( g_vid_box.height > 1024u ) g_vid_box.height = 1024u;
        if( g_vid != NULL && g_vid->load_state != 1 ) {
            g_vid->box = g_vid_box;
        }
        return 0;

    case BDD_VID_IOCTL_LOAD:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        return vid_load( (const char *)arg );

    case BDD_VID_IOCTL_UNLOAD:
        return vid_unload();

    case BDD_VID_IOCTL_INFO:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        if( g_vid == NULL || g_vid->load_state != 1 ) {
            return WSN_ERR_DEV_NOT_OPEN;
        }
        {
            bdd_vid_info_t *i = (bdd_vid_info_t *)arg;

            memset( i, 0, sizeof( *i ) );
            i->width          = (WSN_U32)g_vid->out_w;
            i->height         = (WSN_U32)g_vid->out_h;
            i->src_width      = (WSN_U32)g_vid->src_w;
            i->src_height     = (WSN_U32)g_vid->src_h;
            i->duration_ms    = (WSN_U32)g_vid->duration_ms;
            i->fps            = (WSN_U32)g_vid->fps;
            i->audio_rate     = (WSN_U32)g_vid->audio_rate;
            i->audio_channels = (WSN_U32)g_vid->audio_ch;
            i->has_video      = (WSN_U32)g_vid->has_video;
        }
        return 0;

    case BDD_VID_IOCTL_PLAY:
        if( g_vid == NULL || g_vid->load_state != 1 ) {
            return WSN_ERR_DEV_NOT_OPEN;
        }
        EnterCriticalSection( &g_vid->lock );
        if( g_vid->state == VID_STOPPED || g_vid->eos ) {
            /* 全新播放：倒回，使时钟从头开始。 */
            g_vid->seek_gen++;
            g_vid->seek_ms = 0;
            g_vid->eos     = 0;
            g_vid->ring_len = 0;
            g_vid->ring_tail = 0;
            vid_clock_reset_locked( g_vid, 0 );
        } else {
            vid_clock_reset_locked( g_vid, vid_position_ms( g_vid ) );
        }
        g_vid->state = VID_PLAYING;
        LeaveCriticalSection( &g_vid->lock );
        SetEvent( g_vid->wake );
        return 0;

    case BDD_VID_IOCTL_PAUSE:
        if( g_vid == NULL ) {
            return WSN_ERR_DEV_NOT_OPEN;
        }
        EnterCriticalSection( &g_vid->lock );
        vid_clock_reset_locked( g_vid, vid_position_ms( g_vid ) );
        g_vid->state = VID_PAUSED;
        LeaveCriticalSection( &g_vid->lock );
        SetEvent( g_vid->wake );
        return 0;

    case BDD_VID_IOCTL_SEEK:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        if( g_vid == NULL || g_vid->load_state != 1 ) {
            return WSN_ERR_DEV_NOT_OPEN;
        }
        {
            WSN_U32 pos = *(WSN_U32 *)arg;

            if( g_vid->duration_ms > 0 && pos > (WSN_U32)g_vid->duration_ms ) {
                pos = (WSN_U32)g_vid->duration_ms;
            }
            EnterCriticalSection( &g_vid->lock );
            g_vid->seek_ms   = (LONG)pos;
            g_vid->seek_gen++;
            g_vid->eos       = 0;
            g_vid->ring_len  = 0;
            g_vid->ring_tail = 0;
            vid_clock_reset_locked( g_vid, (LONGLONG)pos );
            LeaveCriticalSection( &g_vid->lock );
            SetEvent( g_vid->wake );
        }
        return 0;

    case BDD_VID_IOCTL_STOP:
        if( g_vid == NULL ) {
            return WSN_ERR_DEV_NOT_OPEN;
        }
        EnterCriticalSection( &g_vid->lock );
        g_vid->state     = VID_STOPPED;
        g_vid->eos       = 0;
        g_vid->seek_ms   = 0;
        g_vid->seek_gen++;
        g_vid->ring_len  = 0;
        g_vid->ring_tail = 0;
        vid_clock_reset_locked( g_vid, 0 );
        LeaveCriticalSection( &g_vid->lock );
        SetEvent( g_vid->wake );
        return 0;

    case BDD_VID_IOCTL_STATUS:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        {
            bdd_vid_status_t *s = (bdd_vid_status_t *)arg;

            memset( s, 0, sizeof( *s ) );
            if( g_vid == NULL ) {
                return WSN_ERR_DEV_NOT_OPEN;
            }
            EnterCriticalSection( &g_vid->lock );
            s->position_ms = (WSN_U32)vid_position_ms( g_vid );
            s->playing     = ( g_vid->state == VID_PLAYING ) ? 1u : 0u;
            s->eos         = ( g_vid->eos ) ? 1u : 0u;
            s->frames      = (WSN_U32)g_vid->frames;
            s->audio_bytes = (WSN_U32)g_vid->audio_bytes;
            LeaveCriticalSection( &g_vid->lock );
        }
        return 0;

    case BDD_VID_IOCTL_GRAB:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        {
            bdd_vid_grab_t *g = (bdd_vid_grab_t *)arg;
            WSN_U32         row;
            WSN_U32         stride;
            WSN_U32         cols;
            WSN_U32         rows;
            WSN_U32         fit;

            g->copied = 0;
            if( g_vid == NULL ) {
                return WSN_ERR_DEV_NOT_OPEN;
            }
            if( g_vid->latest < 0 ) {
                return 0;           /* 尚未解码出内容：不算错误    */
            }
            row    = (WSN_U32)g_vid->out_w * 2u;            /* 紧密排列的一行 */
            stride = ( g->stride != 0u ) ? g->stride : row;
            if( g->dst == WSN_NULL || stride == 0u || g->dst_len == 0u ) {
                return WSN_ERR_PARAM;
            }
            /* 容纳不下整幅画面的目标缓冲区只会拿到能放下的部分，而不是
             * 报错：流的真实媒体类型到达时会重新计算适配（MPEG-TS 报告的
             * 帧尺寸常与解复用器最初的猜测略有不同），因此按较早的 INFO
             * 设置的画布可能少一行。若拒绝这一帧，那块画布就会永久变黑。 */
            cols = ( row < stride ) ? row : stride;
            cols &= ~1u;                                /* 整像素             */
            rows = (WSN_U32)g_vid->out_h;
            fit  = g->dst_len / stride;
            if( rows > fit ) {
                rows = fit;
            }
            while( rows > 0u &&
                   ( g->dst_len - ( rows - 1u ) * stride ) < cols ) {
                rows--;
            }
            if( cols == 0u || rows == 0u ) {
                return WSN_ERR_PARAM;
            }
            EnterCriticalSection( &g_vid->lock );
            if( g_vid->latest >= 0 && (WSN_U32)g_vid->seq != g->seq ) {
                const WSN_U8 *src = g_vid->slot[g_vid->latest];

                if( stride == row && rows == (WSN_U32)g_vid->out_h ) {
                    memcpy( g->dst, src, (size_t)g_vid->img_bytes );
                } else {
                    WSN_U32 y;

                    for( y = 0; y < rows; y++ ) {
                        memcpy( g->dst + (size_t)y * stride,
                                src + (size_t)y * row, (size_t)cols );
                    }
                }
                g->seq    = (WSN_U32)g_vid->seq;
                g->copied = ( rows - 1u ) * stride + cols;
            }
            LeaveCriticalSection( &g_vid->lock );
        }
        return 0;

    case BDD_VID_IOCTL_AUDIO:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        {
            bdd_vid_audio_t *a = (bdd_vid_audio_t *)arg;

            a->got = 0;
            if( g_vid == NULL ) {
                return WSN_ERR_DEV_NOT_OPEN;
            }
            if( a->dst == WSN_NULL || a->len == 0 ) {
                return WSN_ERR_PARAM;
            }
            EnterCriticalSection( &g_vid->lock );
            {
                WSN_U32 want  = a->len;
                LONG    have  = ( want < (WSN_U32)g_vid->ring_len ) ? (LONG)want : g_vid->ring_len;
                LONG    first = g_vid->ring_cap - g_vid->ring_tail;

                if( have > first ) {
                    memcpy( a->dst, g_vid->ring + g_vid->ring_tail, (size_t)first );
                    memcpy( a->dst + first, g_vid->ring, (size_t)( have - first ) );
                } else if( have > 0 ) {
                    memcpy( a->dst, g_vid->ring + g_vid->ring_tail, (size_t)have );
                }
                g_vid->ring_tail = ( g_vid->ring_tail + have ) % g_vid->ring_cap;
                g_vid->ring_len -= have;
                a->got = (WSN_U32)have;
            }
            LeaveCriticalSection( &g_vid->lock );
        }
        return 0;

    default:
        return WSN_ERR_PARAM;
    }
}

/*----------------------------------------------------------------------------
 * 驱动
 *--------------------------------------------------------------------------*/
static WSN_U32 video_install( struct DEV_OBJ *dev_obj )
{
    HRESULT hr;

    (void)dev_obj;

    (void)CoInitializeEx( NULL, COINIT_MULTITHREADED );
    hr = MFStartup( MF_VERSION, MFSTARTUP_FULL );
    if( FAILED( hr ) ) {
        wsn_printf( "[video] MFStartup failed (hr=0x%08lx)\r\n", (unsigned long)hr );
        return WSN_ERR_DEV_OPEN;
    }
    g_mf_started = 1;
    wsn_printf( "[video] Media Foundation player installed on the virtual bus\r\n" );
    return 0;
}

static WSN_U32 video_uninstall( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;

    (void)vid_unload();
    if( g_mf_started ) {
        MFShutdown();
        g_mf_started = 0;
    }
    return 0;
}

WSN_VOID bdd_vid_register( WSN_VOID )
{
    wsn_drv_init( &video_drv, TYPE_ONLY_ONCE, video_install, video_uninstall,
                  (WSN_U8 *)BDD_VIDEO_NAME );
    wsn_drv_register( &video_drv, (WSN_U8 *)"/vbus" );

    wsn_dev_init( &video_dev, (WSN_U8 *)BDD_VIDEO_NAME, ~0, WSN_NULL );
    wsn_ops_init( &video_ops, video_open, video_close,
                  video_read, video_write, video_ioctl );
    wsn_dev_register( &video_dev, &video_ops, (WSN_U8 *)"/vbus" );
}

/*----------------------------------------------------------------------------
 * 封装
 *--------------------------------------------------------------------------*/
WSN_ERR_NO bdd_vid_open( DEV_OPEN_ID *fid )
{
    return dev_open( (WSN_U8 *)BDD_VIDEO_PATH, O_RDONLY | O_WRONLY, fid );
}

WSN_ERR_NO bdd_vid_close( DEV_OPEN_ID fid )
{
    return dev_close( fid );
}

WSN_ERR_NO bdd_vid_box( DEV_OPEN_ID fid, WSN_U32 width, WSN_U32 height )
{
    bdd_vid_box_t box;

    box.width  = width;
    box.height = height;
    return dev_ioctl( fid, BDD_VID_IOCTL_BOX, &box );
}

WSN_ERR_NO bdd_vid_load( DEV_OPEN_ID fid, const char *path )
{
    return dev_ioctl( fid, BDD_VID_IOCTL_LOAD, (WSN_VOID *)path );
}

WSN_ERR_NO bdd_vid_info( DEV_OPEN_ID fid, bdd_vid_info_t *info )
{
    return dev_ioctl( fid, BDD_VID_IOCTL_INFO, info );
}

WSN_ERR_NO bdd_vid_play( DEV_OPEN_ID fid )
{
    return dev_ioctl( fid, BDD_VID_IOCTL_PLAY, WSN_NULL );
}

WSN_ERR_NO bdd_vid_pause( DEV_OPEN_ID fid )
{
    return dev_ioctl( fid, BDD_VID_IOCTL_PAUSE, WSN_NULL );
}

WSN_ERR_NO bdd_vid_seek( DEV_OPEN_ID fid, WSN_U32 position_ms )
{
    return dev_ioctl( fid, BDD_VID_IOCTL_SEEK, &position_ms );
}

WSN_ERR_NO bdd_vid_stop( DEV_OPEN_ID fid )
{
    return dev_ioctl( fid, BDD_VID_IOCTL_STOP, WSN_NULL );
}

WSN_ERR_NO bdd_vid_unload( DEV_OPEN_ID fid )
{
    return dev_ioctl( fid, BDD_VID_IOCTL_UNLOAD, WSN_NULL );
}

WSN_ERR_NO bdd_vid_status( DEV_OPEN_ID fid, bdd_vid_status_t *status )
{
    return dev_ioctl( fid, BDD_VID_IOCTL_STATUS, status );
}

WSN_ERR_NO bdd_vid_grab( DEV_OPEN_ID fid, bdd_vid_grab_t *grab )
{
    return dev_ioctl( fid, BDD_VID_IOCTL_GRAB, grab );
}

WSN_ERR_NO bdd_vid_audio( DEV_OPEN_ID fid, bdd_vid_audio_t *pcm )
{
    return dev_ioctl( fid, BDD_VID_IOCTL_AUDIO, pcm );
}

#else  /* 非 Windows 模拟器 */

WSN_VOID bdd_vid_register( WSN_VOID )
{
}

WSN_ERR_NO bdd_vid_open( DEV_OPEN_ID *fid )
{
    if( fid != WSN_NULL ) {
        *fid = DEV_OPEN_ID_INVALID;
    }
    return WSN_ERR_DEV_OPEN;
}

WSN_ERR_NO bdd_vid_close( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_box( DEV_OPEN_ID fid, WSN_U32 width, WSN_U32 height )
{
    (void)fid; (void)width; (void)height;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_load( DEV_OPEN_ID fid, const char *path )
{
    (void)fid; (void)path;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_info( DEV_OPEN_ID fid, bdd_vid_info_t *info )
{
    (void)fid; (void)info;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_play( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_pause( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_seek( DEV_OPEN_ID fid, WSN_U32 position_ms )
{
    (void)fid; (void)position_ms;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_stop( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_unload( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_status( DEV_OPEN_ID fid, bdd_vid_status_t *status )
{
    (void)fid; (void)status;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_grab( DEV_OPEN_ID fid, bdd_vid_grab_t *grab )
{
    (void)fid; (void)grab;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_vid_audio( DEV_OPEN_ID fid, bdd_vid_audio_t *pcm )
{
    (void)fid; (void)pcm;
    return WSN_ERR_DEV_NOT_OPEN;
}

#endif /* Windows 模拟器 */
