/**
 * @file bdd_speaker_win32.c
 * Windows 模拟器上的 BDD "speaker" 设备，接在 Win32 waveOut 混音器
 * （winmm）上。
 *
 * 移植层的结构
 * -----------------
 * BDD 框架只知道 DEV_OPEN / DEV_CLOSE / DEV_READ / DEV_WRITE /
 * DEV_IOCTL（见 kernel/inc/wsn_bdd.h）。本文件把这五个调用映射到
 * waveOut API 上，别无其他——内核、演示程序和手表 UI 从不包含
 * <mmsystem.h>：
 *
 *     dev_write(pcm)      -> spk_stream_write()  复制 + 排队，队列深达
 *                                                 约 3 s 时阻塞
 *     ioctl(TONE)         -> spk_tone()          合成正弦音，排队
 *     ioctl(PLAY, path)   -> spk_play()          从设备文件系统读取
 *                                                 RIFF/WAVE，排队
 *     ioctl(VOLUME/STOP/BUSY)                    混音器控制 / 队列
 *                                                 管理
 *
 * waveOut 采用“无回调”模式（CALLBACK_NULL）：每个排队的缓冲区都是一个
 * WAVEHDR，其 WHDR_DONE 标志通过 wsn_sleep() 轮询，而不是等待驱动线程。
 * wsnOS 的 Windows 移植层是协作式的，因此在这里创建真实线程或回调只会
 * 让调度器更难推理。
 *
 * 所有状态都放在 g_spk 中：真实板卡只有一个扬声器，而且 BDD 已经保证
 * 一个设备同一时刻只由一个任务打开，因此除此之外无需额外加锁（与
 * bdd/spi_sd.c 的契约相同）。
 */

#include "wsn_internal.h"
#include "wsn_platform.h"

#include "bdd_speaker.h"

#if ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )

#include <windows.h>
#include <mmsystem.h>
#include <math.h>
#include <string.h>

#include "fs.h"

/* 每 32 KiB 一个 WAVEHDR。块必须由整数个采样帧组成，否则最后一帧会
 * 以爆音的形式播放出来。 */
#define SPK_CHUNK_BYTES     ( 32u * 1024u )

/* 当已排队这么多音频时 dev_write() 会阻塞（22050 Hz / 单声道 / 16 位下
 * 约 3 s）。留出的余量足以让 UI 任务重新填充。 */
#define SPK_STREAM_BYTES    ( 4u * SPK_CHUNK_BYTES )

/* 一次性声音是一次性整体排队的，因此有上限：超过此长度的 WAV 会从头
 * 播放，并在块边界处截断。 */
#define SPK_MAX_WAV_BYTES   ( 2u * 1024u * 1024u )
#define SPK_MAX_TONE_MS     10000u

#define SPK_DEF_VOLUME      60u
#define SPK_POLL_MS         5u

#define SPK_TWO_PI          6.28318530717958647692
#define SPK_TONE_FADE_MS    8u      /* 起音/释音，避免音调出现爆音 */
#define SPK_TONE_AMP        0.30    /* 相对满量程：是提示音，不是警报器 */

/*----------------------------------------------------------------------------
 * 状态
 *--------------------------------------------------------------------------*/
typedef struct SPK_SEG
{
    struct SPK_SEG *next;
    WAVEHDR         hdr;
    WSN_U8         *data;       /* 本段播放的 PCM */
    WSN_BOOL        own_data;   /* 数据来自 wsn_mem_alloc() */
} SPK_SEG, *pSPK_SEG;

static struct
{
    HWAVEOUT     hwo;
    WAVEFORMATEX fmt;
    WSN_BOOL     fmt_valid;
    WSN_U32      volume;        /* 0..100，设备打开时应用 */

    pSPK_SEG     head;          /* 已排队，按播放顺序排列 */
    pSPK_SEG     tail;
    WSN_U32      pending_bytes;
    WSN_VOID    *file;          /* 支撑队列的 fs_read_file() 缓冲区 */

    /* 循环模式：队列即将耗尽时重新排队负载。
     * loop_data 指向 g_spk.file，后者在循环期间保持存活。 */
    WSN_BOOL     loop;
    WSN_U8      *loop_data;
    WSN_U32      loop_len;
} g_spk;

/* 22050 Hz 单声道有符号 16 位：小到可以快速排队，对手表扬声器也足够好。
 * WAV 文件可以把设备切换到它自己的格式。 */
static const WAVEFORMATEX k_spk_def_fmt =
{
    WAVE_FORMAT_PCM, 1, 22050, 22050 * 2, 2, 16, 0
};

static WSN_DRIVER          speaker_drv;
static WSN_DEVICE          speaker_dev;
static WSN_DEV_OPERATION   speaker_ops;

/* 队列辅助函数，供下文的格式处理使用。 */
static void spk_release_all( WSN_VOID );
static WSN_U32 spk_submit( WSN_U8 *data, WSN_U32 len, WSN_BOOL own_data );

/*----------------------------------------------------------------------------
 * 硬件
 *--------------------------------------------------------------------------*/
static WSN_U32 spk_set_volume( WSN_U32 percent )
{
    DWORD v;

    if( percent > 100u ) {
        percent = 100u;
    }
    g_spk.volume = percent;

    if( g_spk.hwo == WSN_NULL ) {
        return 0;               /* 先存下，由 spk_hw_open() 应用 */
    }

    v = (DWORD)( ( percent * 0xFFFFu ) / 100u );   /* 左 | 右 << 16 */
    if( waveOutSetVolume( g_spk.hwo, v | ( v << 16 ) ) != MMSYSERR_NOERROR ) {
        wsn_printf( "[speaker] waveOutSetVolume failed\r\n" );
        return WSN_ERR_DEV_IOCTL;
    }
    return 0;
}

/* 以 `fmt' 打开混音器。在第一次发声时惰性调用，因此没有音频设备的机器
 * 仍然会得到一个已注册（但静音）的设备，并在使用处给出明确的错误信息。 */
static WSN_U32 spk_hw_open( const WAVEFORMATEX *fmt )
{
    MMRESULT rc;

    if( g_spk.hwo != WSN_NULL ) {
        return 0;
    }

    rc = waveOutOpen( &g_spk.hwo, WAVE_MAPPER, fmt, 0, 0, CALLBACK_NULL );
    if( rc != MMSYSERR_NOERROR ) {
        g_spk.hwo = WSN_NULL;
        wsn_printf( "[speaker] waveOutOpen failed (mmresult %u)\r\n", (unsigned)rc );
        return WSN_ERR_DEV_OPEN;
    }

    memcpy( &g_spk.fmt, fmt, sizeof( WAVEFORMATEX ) );
    g_spk.fmt_valid = WSN_TRUE;
    (void)spk_set_volume( g_spk.volume );
    return 0;
}

static WSN_BOOL spk_fmt_equal( const WAVEFORMATEX *a, const WAVEFORMATEX *b )
{
    return ( a->nChannels     == b->nChannels &&
             a->nSamplesPerSec == b->nSamplesPerSec &&
             a->wBitsPerSample == b->wBitsPerSample &&
             a->nBlockAlign    == b->nBlockAlign ) ? WSN_TRUE : WSN_FALSE;
}

/* 确保混音器以 `fmt' 运行。更改格式会丢弃队列：已排队的采样是按旧格式
 * 产生的，播放出来只会是噪声。 */
static WSN_U32 spk_use_format( const WAVEFORMATEX *fmt )
{
    if( g_spk.hwo != WSN_NULL && g_spk.fmt_valid &&
        spk_fmt_equal( &g_spk.fmt, fmt ) ) {
        return 0;
    }

    /* 格式变更：已排队的采样是按旧格式产生的，播放出来会变成噪声。
     * 丢弃它们，然后重新打开混音器。 */
    /* 很少发生，值得打一行日志：这是设备唯一被重新配置的地方，这里若
     * 采样率写错，听起来就会是速度不对。 */
    wsn_printf( "[speaker] mixer -> %u Hz %u ch %u bit\r\n",
                (unsigned)fmt->nSamplesPerSec, (unsigned)fmt->nChannels,
                (unsigned)fmt->wBitsPerSample );
    spk_release_all();
    if( g_spk.hwo != WSN_NULL ) {
        (void)waveOutClose( g_spk.hwo );
        g_spk.hwo = WSN_NULL;
        g_spk.fmt_valid = WSN_FALSE;
    }
    return spk_hw_open( fmt );
}

/*----------------------------------------------------------------------------
 * 队列
 *--------------------------------------------------------------------------*/
/* 从队首丢弃已排队的段（播放是有序的，因此一个尚未完成的缓冲区会阻塞
 * 它后面的一切）。`force' 仅在 waveOutReset() 之后使用，该调用会把每个
 * 缓冲区都标记为完成。 */
static void spk_pop_segs( WSN_BOOL force )
{
    while( g_spk.head != WSN_NULL &&
           ( force || ( g_spk.head->hdr.dwFlags & WHDR_DONE ) ) ) {

        pSPK_SEG seg = g_spk.head;
        g_spk.head = seg->next;

        if( g_spk.hwo != WSN_NULL && ( seg->hdr.dwFlags & WHDR_PREPARED ) ) {
            (void)waveOutUnprepareHeader( g_spk.hwo, &seg->hdr, sizeof( WAVEHDR ) );
        }
        if( seg->own_data && seg->data != WSN_NULL ) {
            wsn_mem_free( &seg->data );
        }

        g_spk.pending_bytes = ( g_spk.pending_bytes >= seg->hdr.dwBufferLength )
                            ? ( g_spk.pending_bytes - seg->hdr.dwBufferLength ) : 0u;

        wsn_mem_free( (WSN_U8 **)&seg );
    }

    if( g_spk.head == WSN_NULL ) {
        g_spk.tail = WSN_NULL;
        g_spk.pending_bytes = 0;
        if( g_spk.file != WSN_NULL && !g_spk.loop ) {
            /* 队列已空且不会有内容再被重新排队：WAV 映像不再被引用。 */
            fs_free( g_spk.file );
            g_spk.file = WSN_NULL;
        }
    }
}

static void spk_reap( WSN_VOID )
{
    spk_pop_segs( WSN_FALSE );
}

/* 立即静音扬声器并释放所有排队内容（保持混音器打开且保留音量设置）。 */
static void spk_release_all( WSN_VOID )
{
    g_spk.loop = WSN_FALSE;         /* 在释放之前：文件随之一起释放 */
    g_spk.loop_data = WSN_NULL;
    g_spk.loop_len = 0;

    if( g_spk.hwo != WSN_NULL && g_spk.head != WSN_NULL ) {
        (void)waveOutReset( g_spk.hwo );
    }
    spk_pop_segs( WSN_TRUE );
}

/* 持续为循环曲目补充数据。从各 ioctl 入口调用（UI 循环每帧轮询的是
 * BUSY），这相当于这个纯软件设备的“DMA 半空中断”。 */
static void spk_service( WSN_VOID )
{
    if( !g_spk.loop || g_spk.loop_data == WSN_NULL || g_spk.hwo == WSN_NULL ) {
        return;
    }
    spk_reap();
    if( g_spk.pending_bytes < SPK_STREAM_BYTES ) {
        if( spk_submit( g_spk.loop_data, g_spk.loop_len, WSN_FALSE ) != 0 ) {
            g_spk.loop = WSN_FALSE;     /* 不每次轮询都重试（并打日志） */
        }
    }
}

static WSN_BOOL spk_is_busy( WSN_VOID )
{
    spk_reap();
    spk_service();
    return ( g_spk.loop || g_spk.tail != WSN_NULL ) ? WSN_TRUE : WSN_FALSE;
}

/* 准备并排队 `len' 字节的 PCM。设置 own_data 时，调用方把缓冲区移交出去
 * （由队列负责释放）；否则这些字节属于某个 WAV 映像，由 g_spk.file 维持
 * 存活直到队列排空。 */
static WSN_U32 spk_submit( WSN_U8 *data, WSN_U32 len, WSN_BOOL own_data )
{
    WSN_U32 align = g_spk.fmt.nBlockAlign ? g_spk.fmt.nBlockAlign : 1u;

    while( len > 0 ) {

        WSN_U32 chunk = ( len > SPK_CHUNK_BYTES ) ? SPK_CHUNK_BYTES : len;
        pSPK_SEG seg;
        MMRESULT rc;

        if( chunk >= align ) {
            chunk -= chunk % align;         /* 仅整采样帧 */
        }

        seg = (pSPK_SEG)wsn_mem_alloc( (WSN_U32)sizeof( SPK_SEG ) );
        if( seg == WSN_NULL ) {
            wsn_printf( "[speaker] no memory for an audio buffer\r\n" );
            return WSN_ERR_MEM_SIZE;
        }
        memset( seg, 0, sizeof( SPK_SEG ) );
        seg->data     = data;
        seg->own_data = own_data;
        seg->hdr.lpData          = (LPSTR)data;
        seg->hdr.dwBufferLength  = chunk;
        seg->hdr.dwFlags         = 0;

        rc = waveOutPrepareHeader( g_spk.hwo, &seg->hdr, sizeof( WAVEHDR ) );
        if( rc == MMSYSERR_NOERROR ) {
            rc = waveOutWrite( g_spk.hwo, &seg->hdr, sizeof( WAVEHDR ) );
        }
        if( rc != MMSYSERR_NOERROR ) {
            wsn_printf( "[speaker] waveOut playback failed (mmresult %u)\r\n", (unsigned)rc );
            if( seg->hdr.dwFlags & WHDR_PREPARED ) {
                (void)waveOutUnprepareHeader( g_spk.hwo, &seg->hdr, sizeof( WAVEHDR ) );
            }
            wsn_mem_free( (WSN_U8 **)&seg );
            return WSN_ERR_DEV_WRITE;
        }

        if( g_spk.tail == WSN_NULL ) {
            g_spk.head = seg;
        } else {
            g_spk.tail->next = seg;
        }
        g_spk.tail = seg;
        g_spk.pending_bytes += chunk;

        data += chunk;
        len  -= chunk;
    }
    return 0;
}

/*----------------------------------------------------------------------------
 * 音频生产者
 *--------------------------------------------------------------------------*/
static WSN_U32 spk_stream_write( const WSN_U8 *data, WSN_U32 len )
{
    WSN_U32 align = g_spk.fmt.nBlockAlign ? g_spk.fmt.nBlockAlign : 1u;

    while( len > 0 ) {

        WSN_U32 chunk = ( len > SPK_CHUNK_BYTES ) ? SPK_CHUNK_BYTES : len;
        WSN_U8 *copy;

        if( chunk >= align ) {
            chunk -= chunk % align;
        }

        /* 在继续排队前让混音器先排空，这样调用方可以循环使用自己的
         * 缓冲区而不会导致内存无限增长。 */
        spk_reap();
        while( g_spk.pending_bytes >= SPK_STREAM_BYTES ) {
            (void)wsn_sleep( SPK_POLL_MS );
            spk_reap();
            if( g_spk.hwo == WSN_NULL ) {
                return WSN_ERR_DEV_CLOSE;   /* 阻塞期间被关闭 */
            }
        }

        /* 我们返回之后，不得再引用调用方的缓冲区。 */
        copy = wsn_mem_alloc( chunk );
        if( copy == WSN_NULL ) {
            return WSN_ERR_MEM_SIZE;
        }
        memcpy( copy, data, chunk );

        if( spk_submit( copy, chunk, WSN_TRUE ) != 0 ) {
            wsn_mem_free( &copy );
            return WSN_ERR_DEV_WRITE;
        }

        data += chunk;
        len  -= chunk;
    }
    return 0;
}

/* 切换原始流格式（解码器的 PCM 布局）。规则与 WAV 文件切换格式相同：
 * 丢弃队列，因为其中内容是按旧布局产生的。 */
static WSN_U32 spk_set_format_cmd( const bdd_spk_fmt_t *f )
{
    WAVEFORMATEX fmt;

    if( f == WSN_NULL ||
        f->channels < 1u || f->channels > 2u ||
        f->samples_per_sec < 8000u || f->samples_per_sec > 192000u ||
        ( f->bits_per_sample != 8u && f->bits_per_sample != 16u ) ) {
        return WSN_ERR_PARAM;
    }

    memset( &fmt, 0, sizeof( fmt ) );
    fmt.wFormatTag      = WAVE_FORMAT_PCM;
    fmt.nChannels       = (WORD)f->channels;
    fmt.nSamplesPerSec  = f->samples_per_sec;
    fmt.wBitsPerSample  = (WORD)f->bits_per_sample;
    fmt.nBlockAlign     = (WORD)( f->channels * f->bits_per_sample / 8u );
    fmt.nAvgBytesPerSec = f->samples_per_sec * fmt.nBlockAlign;
    return spk_use_format( &fmt );
}

/* 以默认格式（22050/单声道/s16）合成一个正弦音。 */
static WSN_U32 spk_tone( const bdd_spk_tone_t *tone )
{
    WSN_U32 rate;
    WSN_U32 total;
    WSN_U32 fade;
    WSN_U32 done = 0;
    double  phase = 0.0;
    double  step;

    if( tone->freq_hz < 20u || tone->freq_hz > 20000u ||
        tone->duration_ms == 0 || tone->duration_ms > SPK_MAX_TONE_MS ) {
        return WSN_ERR_PARAM;
    }

    /* 新声音会替换所有已排队内容（头文件：“同一时刻只有一个声音”），
     * 因此新的闹铃永远不会被旧的录音堵在后面。 */
    spk_release_all();
    if( spk_use_format( &k_spk_def_fmt ) != 0 ) {
        return WSN_ERR_DEV_OPEN;
    }

    rate  = g_spk.fmt.nSamplesPerSec;
    total = ( rate * tone->duration_ms ) / 1000u;
    fade  = ( rate * SPK_TONE_FADE_MS ) / 1000u;
    if( fade > total / 2u ) {
        fade = total / 2u;
    }
    step  = ( SPK_TWO_PI * (double)tone->freq_hz ) / (double)rate;

    while( done < total ) {

        WSN_U32 count = total - done;
        WSN_U32 i;
        WSN_S16 *pcm;

        if( count > SPK_CHUNK_BYTES / 2u ) {
            count = SPK_CHUNK_BYTES / 2u;       /* 采样数，每个 2 字节 */
        }

        pcm = (WSN_S16 *)wsn_mem_alloc( count * 2u );
        if( pcm == WSN_NULL ) {
            return WSN_ERR_MEM_SIZE;
        }

        for( i = 0; i < count; i++ ) {

            WSN_U32 at = done + i;
            double  env = 1.0;

            if( fade > 0 && at < fade ) {
                env = (double)at / (double)fade;
            } else if( fade > 0 && at + fade >= total ) {
                env = (double)( total - 1u - at ) / (double)fade;
            }
            pcm[i] = (WSN_S16)( sin( phase ) * env * SPK_TONE_AMP * 32767.0 );

            phase += step;
            if( phase > SPK_TWO_PI ) {
                phase -= SPK_TWO_PI;
            }
        }

        done += count;
        if( spk_submit( (WSN_U8 *)pcm, count * 2u, WSN_TRUE ) != 0 ) {
            wsn_mem_free( (WSN_U8 **)&pcm );
            return WSN_ERR_DEV_WRITE;
        }
    }
    return 0;
}

/*----------------------------------------------------------------------------
 * RIFF/WAVE 解析
 *
 * 只做小型扬声器需要的部分：找到 "fmt " 和 "data"，接受整数 PCM
 * （WAVE_FORMAT_PCM，以及包装 PCM 的 WAVE_FORMAT_EXTENSIBLE），把字节
 * 交给混音器。不做解压缩，也不从磁盘流式读取。
 *--------------------------------------------------------------------------*/
static WSN_U32 spk_rd_u32( const WSN_U8 *p )
{
    return (WSN_U32)p[0] | ( (WSN_U32)p[1] << 8 ) |
           ( (WSN_U32)p[2] << 16 ) | ( (WSN_U32)p[3] << 24 );
}

static WSN_U16 spk_rd_u16( const WSN_U8 *p )
{
    return (WSN_U16)( (WSN_U16)p[0] | ( (WSN_U16)p[1] << 8 ) );
}

static WSN_U32 spk_play( const char *path, WSN_BOOL loop )
{
    char       *file = WSN_NULL;
    size_t      len = 0;
    const WSN_U8 *raw;
    WSN_U32     pos;
    WSN_U32     data_off = 0, data_len = 0;
    WSN_BOOL    have_fmt = WSN_FALSE, have_data = WSN_FALSE;
    WAVEFORMATEX fmt;
    WSN_U32     rc;

    if( path == WSN_NULL || path[0] == '\0' ) {
        return WSN_ERR_PARAM;
    }
    if( !fs_is_mounted() ) {
        wsn_printf( "[speaker] %s: filesystem is not mounted\r\n", path );
        return WSN_ERR_PARAM;
    }
    if( fs_read_file( path, &file, &len ) != 0 ) {
        wsn_printf( "[speaker] cannot read %s\r\n", path );
        return WSN_ERR_PARAM;
    }
    if( len < 12 || memcmp( file, "RIFF", 4 ) != 0 || memcmp( file + 8, "WAVE", 4 ) != 0 ) {
        wsn_printf( "[speaker] %s is not a RIFF/WAVE file\r\n", path );
        fs_free( file );
        return WSN_ERR_PARAM;
    }

    raw = (const WSN_U8 *)file;
    memset( &fmt, 0, sizeof( fmt ) );

    for( pos = 12; pos + 8 <= len; ) {

        const WSN_U8 *id   = raw + pos;
        WSN_U32       size = spk_rd_u32( raw + pos + 4 );
        WSN_U32       body = pos + 8;

        if( size > (WSN_U32)( len - body ) ) {
            size = (WSN_U32)( len - body );      /* 下载被截断 */
        }
        pos = body + size + ( size & 1u );       /* 块按字对齐 */

        if( memcmp( id, "fmt ", 4 ) == 0 && size >= 16 ) {

            const WSN_U8 *f = raw + body;
            WSN_U16 tag = spk_rd_u16( f );

            if( tag == 0xFFFEu && size >= 40 ) {
                tag = spk_rd_u16( f + 24 );      /* WAVE_FORMAT_EXTENSIBLE 的情况 */
            }
            if( tag != WAVE_FORMAT_PCM ) {
                wsn_printf( "[speaker] %s: WAVE format tag %u unsupported (PCM only)\r\n",
                            path, (unsigned)tag );
                fs_free( file );
                return WSN_ERR_PARAM;
            }

            fmt.wFormatTag      = WAVE_FORMAT_PCM;
            fmt.nChannels       = spk_rd_u16( f + 2 );
            fmt.nSamplesPerSec  = spk_rd_u32( f + 4 );
            fmt.wBitsPerSample  = spk_rd_u16( f + 14 );
            fmt.nBlockAlign     = (WSN_U16)( fmt.nChannels * ( fmt.wBitsPerSample / 8u ) );
            if( fmt.nBlockAlign == 0 ) {
                fmt.nBlockAlign = spk_rd_u16( f + 12 );     /* 相信文件 */
            }
            fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;
            fmt.cbSize          = 0;
            have_fmt = WSN_TRUE;

        } else if( memcmp( id, "data", 4 ) == 0 ) {
            data_off  = body;
            data_len  = size;
            have_data = WSN_TRUE;
        }
    }

    if( !have_fmt || !have_data || data_len == 0 ||
        fmt.nChannels == 0 || fmt.nSamplesPerSec == 0 || fmt.nBlockAlign == 0 ) {
        wsn_printf( "[speaker] %s: no usable fmt/data chunk\r\n", path );
        fs_free( file );
        return WSN_ERR_PARAM;
    }

    if( data_len > SPK_MAX_WAV_BYTES ) {
        data_len = SPK_MAX_WAV_BYTES;
        wsn_printf( "[speaker] %s: only the first %u KiB are queued\r\n",
                    path, (unsigned)( SPK_MAX_WAV_BYTES / 1024u ) );
    }
    data_len -= data_len % fmt.nBlockAlign;      /* 仅整采样帧 */
    if( data_len == 0 ) {
        wsn_printf( "[speaker] %s: data chunk shorter than one sample frame\r\n", path );
        fs_free( file );
        return WSN_ERR_PARAM;
    }

    /* 新声音会替换旧声音（见 bdd_speaker.h）。 */
    spk_release_all();
    if( spk_use_format( &fmt ) != 0 ) {
        fs_free( file );
        return WSN_ERR_DEV_OPEN;
    }

    g_spk.file = file;                           /* 保留直到队列排空 */
    rc = spk_submit( (WSN_U8 *)raw + data_off, data_len, WSN_FALSE );
    if( rc != 0 ) {
        spk_release_all();                       /* 同时释放 g_spk.file */
        return rc;
    }

    if( loop ) {
        /* 队列即将耗尽时，spk_service() 会重新排队这一段；只要该标志
         * 置位，spk_pop_segs() 就会让 `file' 保持存活。这两者都由
         * spk_release_all() 清除。 */
        g_spk.loop_data = (WSN_U8 *)raw + data_off;
        g_spk.loop_len  = data_len;
        g_spk.loop      = WSN_TRUE;
    }
    return 0;
}

/* 把正在循环播放的 WAV 挪到第 ms 毫秒：丢掉已排队的段，从那个偏移重新排队。
 * 下一轮循环仍然从 g_spk.loop_data（文件开头）开始 —— 只影响这一遍。 */
static WSN_U32 spk_seek( WSN_U32 ms )
{
    WSN_U32 off;

    if( !g_spk.fmt_valid || g_spk.loop_data == WSN_NULL || g_spk.loop_len == 0 ||
        g_spk.fmt.nAvgBytesPerSec == 0 ) {
        return WSN_ERR_PARAM;       /* 不是以 loop 方式播放的 WAV */
    }
    off = (WSN_U32)( ( (unsigned long long)ms * g_spk.fmt.nAvgBytesPerSec ) / 1000ull );
    /* 循环曲目在时间轴上总是绕回了文件开头：播放器报的"第 107 秒"对一段
     * 4 秒的循环素材就是第 3 秒。取模而不是归零 —— 否则拖到任意位置都会
     * 从头开始放。 */
    if( g_spk.loop_len != 0 ) {
        off %= g_spk.loop_len;
    }
    if( g_spk.fmt.nBlockAlign != 0 ) {
        off -= off % g_spk.fmt.nBlockAlign;
    }

    if( g_spk.hwo != WSN_NULL ) {
        (void)waveOutReset( g_spk.hwo );
    }
    spk_pop_segs( WSN_TRUE );       /* 队列已空但 loop 仍置位：文件不会被释放 */
    if( spk_submit( g_spk.loop_data + off, g_spk.loop_len - off, WSN_FALSE ) != 0 ) {
        return WSN_ERR_DEV_IOCTL;
    }
    return 0;
}

/*----------------------------------------------------------------------------
 * BDD 设备操作
 *--------------------------------------------------------------------------*/
static WSN_U32 speaker_open( pWSN_DEVICE dev )
{
    (void)dev;

    /* 这里不开启任何硬件：混音器在第一次发声时才打开，因此没有音频的
     * 板卡仍能启动，并且仍然会注册该设备。 */
    g_spk.volume = SPK_DEF_VOLUME;
    return 0;
}

static WSN_U32 speaker_close( pWSN_DEVICE dev )
{
    (void)dev;

    spk_release_all();
    if( g_spk.hwo != WSN_NULL ) {
        (void)waveOutClose( g_spk.hwo );
        g_spk.hwo = WSN_NULL;
    }
    g_spk.fmt_valid = WSN_FALSE;
    return 0;
}

static WSN_U32 speaker_write( pWSN_DEVICE dev, WSN_U8 *data, WSN_U32 len )
{
    /* dev_open() 会记录打开模式；只读句柄不能发送 PCM。 */
    if( ( dev->open_mode & O_WRONLY ) != O_WRONLY ) {
        return WSN_ERR_PARAM;
    }
    if( data == WSN_NULL || len == 0 ) {
        return WSN_ERR_PARAM;
    }
    /* 原始流是一次性生产者：它会结束循环播放，而不是被拼接进循环曲目的
     * 中间。 */
    if( g_spk.loop ) {
        spk_release_all();
    }
    if( g_spk.hwo == WSN_NULL && spk_hw_open( &k_spk_def_fmt ) != 0 ) {
        return WSN_ERR_DEV_OPEN;
    }
    return spk_stream_write( data, len );
}

static WSN_U32 speaker_ioctl( pWSN_DEVICE dev, WSN_U32 cmd, WSN_VOID *arg )
{
    (void)dev;

    switch( cmd ) {

    case BDD_SPK_IOCTL_STOP:
        spk_release_all();
        return 0;

    case BDD_SPK_IOCTL_VOLUME:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        return spk_set_volume( *(WSN_U32 *)arg );

    case BDD_SPK_IOCTL_TONE:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        return spk_tone( (const bdd_spk_tone_t *)arg );

    case BDD_SPK_IOCTL_PLAY:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        return spk_play( (const char *)arg, WSN_FALSE );

    case BDD_SPK_IOCTL_PLAY_LOOP:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        return spk_play( (const char *)arg, WSN_TRUE );

    case BDD_SPK_IOCTL_SEEK:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        return spk_seek( *(const WSN_U32 *)arg );

    case BDD_SPK_IOCTL_BUSY:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        *(WSN_U32 *)arg = spk_is_busy() ? 1u : 0u;
        return 0;

    case BDD_SPK_IOCTL_SET_FORMAT:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        return spk_set_format_cmd( (const bdd_spk_fmt_t *)arg );

    case BDD_SPK_IOCTL_QUEUE:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        spk_reap();
        *(WSN_U32 *)arg = g_spk.pending_bytes;
        return 0;

    default:
        return WSN_ERR_PARAM;
    }
}

/*----------------------------------------------------------------------------
 * 驱动
 *--------------------------------------------------------------------------*/
static WSN_U32 speaker_install( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;
    wsn_printf( "[speaker] Win32 waveOut speaker installed on the virtual bus\r\n" );
    return 0;
}

static WSN_U32 speaker_uninstall( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;

    (void)speaker_close( WSN_NULL );
    return 0;
}

WSN_VOID bdd_spk_register( WSN_VOID )
{
    memset( &g_spk, 0, sizeof( g_spk ) );
    g_spk.volume = SPK_DEF_VOLUME;

    wsn_drv_init( &speaker_drv, TYPE_ONLY_ONCE, speaker_install, speaker_uninstall,
                  (WSN_U8 *)BDD_SPEAKER_NAME );
    wsn_drv_register( &speaker_drv, (WSN_U8 *)"/vbus" );

    wsn_dev_init( &speaker_dev, (WSN_U8 *)BDD_SPEAKER_NAME, ~0, WSN_NULL );
    wsn_ops_init( &speaker_ops, speaker_open, speaker_close,
                  WSN_NULL, speaker_write, speaker_ioctl );
    wsn_dev_register( &speaker_dev, &speaker_ops, (WSN_U8 *)"/vbus" );
}

/*----------------------------------------------------------------------------
 * 封装（dev_open()/dev_ioctl() 的薄糖）
 *--------------------------------------------------------------------------*/
WSN_ERR_NO bdd_spk_open( DEV_OPEN_ID *fid )
{
    return dev_open( (WSN_U8 *)BDD_SPEAKER_PATH, O_WRONLY, fid );
}

WSN_ERR_NO bdd_spk_close( DEV_OPEN_ID fid )
{
    return dev_close( fid );
}

WSN_ERR_NO bdd_spk_set_volume( DEV_OPEN_ID fid, WSN_U32 percent )
{
    return dev_ioctl( fid, BDD_SPK_IOCTL_VOLUME, &percent );
}

WSN_ERR_NO bdd_spk_tone( DEV_OPEN_ID fid, WSN_U32 freq_hz, WSN_U32 duration_ms )
{
    bdd_spk_tone_t tone;

    tone.freq_hz     = freq_hz;
    tone.duration_ms = duration_ms;
    return dev_ioctl( fid, BDD_SPK_IOCTL_TONE, &tone );
}

WSN_ERR_NO bdd_spk_play( DEV_OPEN_ID fid, const char *wav_path )
{
    return dev_ioctl( fid, BDD_SPK_IOCTL_PLAY, (WSN_VOID *)wav_path );
}

WSN_ERR_NO bdd_spk_play_loop( DEV_OPEN_ID fid, const char *wav_path )
{
    return dev_ioctl( fid, BDD_SPK_IOCTL_PLAY_LOOP, (WSN_VOID *)wav_path );
}

WSN_ERR_NO bdd_spk_seek( DEV_OPEN_ID fid, WSN_U32 ms )
{
    WSN_U32 v = ms;

    return dev_ioctl( fid, BDD_SPK_IOCTL_SEEK, &v );
}

WSN_ERR_NO bdd_spk_stop( DEV_OPEN_ID fid )
{
    return dev_ioctl( fid, BDD_SPK_IOCTL_STOP, WSN_NULL );
}

WSN_U32 bdd_spk_busy( DEV_OPEN_ID fid )
{
    WSN_U32 busy = 0;

    (void)dev_ioctl( fid, BDD_SPK_IOCTL_BUSY, &busy );
    return busy;
}

WSN_ERR_NO bdd_spk_set_format( DEV_OPEN_ID fid, WSN_U32 samples_per_sec,
                               WSN_U32 channels, WSN_U32 bits_per_sample )
{
    bdd_spk_fmt_t fmt;

    fmt.samples_per_sec = samples_per_sec;
    fmt.channels        = channels;
    fmt.bits_per_sample = bits_per_sample;
    return dev_ioctl( fid, BDD_SPK_IOCTL_SET_FORMAT, &fmt );
}

WSN_ERR_NO bdd_spk_write( DEV_OPEN_ID fid, const WSN_U8 *data, WSN_U32 len )
{
    if( data == WSN_NULL || len == 0u ) {
        return WSN_ERR_NULL_PTR;
    }
    return dev_write( fid, (WSN_U8 *)data, len );
}

WSN_ERR_NO bdd_spk_queue( DEV_OPEN_ID fid, WSN_U32 *bytes )
{
    if( bytes == WSN_NULL ) {
        return WSN_ERR_NULL_PTR;
    }
    return dev_ioctl( fid, BDD_SPK_IOCTL_QUEUE, bytes );
}

#else  /* 非 Windows 模拟器 */

/* 让 bdd_init_table.h 中的 extern 在 Linux/MCU 构建中仍可解析；该设备
 * 在那里尚不存在（板卡会在其蜂鸣器/DAC 上实现同样的五个操作）。 */
WSN_VOID bdd_spk_register( WSN_VOID )
{
}

WSN_ERR_NO bdd_spk_open( DEV_OPEN_ID *fid )
{
    if( fid != WSN_NULL ) {
        *fid = DEV_OPEN_ID_INVALID;
    }
    return WSN_ERR_DEV_OPEN;
}

WSN_ERR_NO bdd_spk_close( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_spk_set_volume( DEV_OPEN_ID fid, WSN_U32 percent )
{
    (void)fid; (void)percent;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_spk_set_format( DEV_OPEN_ID fid, WSN_U32 samples_per_sec,
                               WSN_U32 channels, WSN_U32 bits_per_sample )
{
    (void)fid; (void)samples_per_sec; (void)channels; (void)bits_per_sample;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_spk_write( DEV_OPEN_ID fid, const WSN_U8 *data, WSN_U32 len )
{
    (void)fid; (void)data; (void)len;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_spk_queue( DEV_OPEN_ID fid, WSN_U32 *bytes )
{
    (void)fid;
    if( bytes != WSN_NULL ) {
        *bytes = 0;
    }
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_spk_tone( DEV_OPEN_ID fid, WSN_U32 freq_hz, WSN_U32 duration_ms )
{
    (void)fid; (void)freq_hz; (void)duration_ms;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_spk_play( DEV_OPEN_ID fid, const char *wav_path )
{
    (void)fid; (void)wav_path;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_spk_play_loop( DEV_OPEN_ID fid, const char *wav_path )
{
    (void)fid; (void)wav_path;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_spk_seek( DEV_OPEN_ID fid, WSN_U32 ms )
{
    (void)fid; (void)ms;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_spk_stop( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_U32 bdd_spk_busy( DEV_OPEN_ID fid )
{
    (void)fid;
    return 0;
}

#endif /* GCC_EMULATE && WSN_PLATFORM_WINDOWS */
