/**
 * @file video_demo.c
 * 视频演示：`wsnOS.exe video [file]`。
 *
 * 通过 BDD 视频设备（bdd/bdd_video/，路径 "/vbus/video"）播放 MP4 文件或
 * MPEG-TS 流，并打印输出结果：
 * 几何尺寸、时长、已解码帧数和播放位置。设备解码出的
 * PCM 被泵入 BDD 扬声器，所以这个演示就是手表小程序
 * （fs_win32/watch/apps/video/main.js）
 * 在屏幕上所做事情的控制台孪生版本。
 *
 *   wsnOS.exe video                                   video/clips/demo.mp4
 *   wsnOS.exe video watch/apps/video/clips/demo.ts    设备卷路径
 *   wsnOS.exe video "D:/clips/a.mp4"                  主机文件
 *   wsnOS.exe video "http://host/live.ts"             实时 TS 流
 *
 * 路径参数遵循与 bdd_vid_load() 相同的规则：URL 或
 * Windows 路径按原样使用，其他一切则相对于已挂载的
 * 设备卷（fs_win32/）。
 *
 * 该演示还会演练控制类 ioctl：先暂停片刻、向前快进并确认位置随之改变，
 * 然后停止。每 20 ms 用 ioctl(GRAB) 抓取一帧 - 这与 os.video.frame()
 * 发起的是同一个调用 - 其校验和证明画面确实在变化。
 */

#include "wsn_api.h"
#include "wsn_test.h"

#if ( CONFIG_BDD_PATTERN > 0 ) && ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )

#include "bdd_video.h"
#include "bdd_speaker.h"

#if ( CONFIG_FS > 0 )
#include "fs.h"
#endif

#include <string.h>

#define VID_DEMO_STACK_SIZE ( 8u * 1024u )
#define VID_DEMO_BOX        400u
#define VID_DEMO_MAX_MS     20000u      /* 运行时长绝不超过此值            */
#define VID_DEMO_PUMP       2048u       /* 每轮循环搬运的 PCM 字节数        */

static WSN_TASK_TCB g_vid_tcb;
static PORT_STACK   g_vid_stack[VID_DEMO_STACK_SIZE];
static const char  *g_vid_path;

/* 一帧 400x400 的 RGB565 画面：在手表的内存预算下对 RTOS 堆来说太大，
 * 所以演示把它放进 BSS（真实应用则自己持有画布缓冲区）。 */
static WSN_U8  g_vid_frame[VID_DEMO_BOX * VID_DEMO_BOX * 2u];
static WSN_U8  g_vid_pcm[VID_DEMO_PUMP];

static WSN_U32 frame_checksum( const WSN_U8 *data, WSN_U32 len )
{
    WSN_U32 sum = 0;
    WSN_U32 i;

    for( i = 0; i < len; i += 7u ) {           /* 稀疏采样：开销小但有说服力 */
        sum = sum * 31u + data[i];
    }
    return sum;
}

/* 把视频设备已解码出的音频搬进扬声器，但只在扬声器队列较短时才搬 -
 * 与 JS 绑定所使用的是同一个感知速率的泵送方式。 */
static WSN_VOID pump_audio( DEV_OPEN_ID vid, DEV_OPEN_ID spk )
{
    WSN_U32 queued = 0;

    if( bdd_spk_queue( spk, &queued ) != WSN_ERR_NON ) {
        return;
    }
    while( queued < 4u * VID_DEMO_PUMP ) {
        bdd_vid_audio_t a;

        a.dst = g_vid_pcm;
        a.len = (WSN_U32)sizeof( g_vid_pcm );
        a.got = 0;
        if( bdd_vid_audio( vid, &a ) != WSN_ERR_NON || a.got == 0 ) {
            break;
        }
        (void)dev_write( spk, g_vid_pcm, a.got );
        queued += a.got;
    }
}

static WSN_VOID video_task( WSN_VOID )
{
    DEV_OPEN_ID     fid = DEV_OPEN_ID_INVALID;
    DEV_OPEN_ID     spk = DEV_OPEN_ID_INVALID;
    bdd_vid_info_t  info;
    bdd_vid_status_t st;
    const char     *path = g_vid_path;
    WSN_U32         grabbed = 0;
    WSN_U32         last_sum = 0;
    WSN_U32         changes = 0;
    WSN_U32         seq = 0;
    WSN_U32         elapsed;
    WSN_U32         limit;
    int             failures = 0;

    /* 设备卷路径（"watch/apps/..."）由驱动针对已挂载的卷来解析，
     * 所以要确保已经挂载了卷。 */
#if ( CONFIG_FS > 0 )
    if( !fs_is_mounted() ) {
        (void)fs_mount( WSN_NULL );
    }
#endif

    wsn_printf( "[video] opening %s\r\n", path );

    if( bdd_vid_open( &fid ) != WSN_ERR_NON ) {
        wsn_printf( "[video] /vbus/video is not available\r\n" );
        goto out;
    }
    (void)bdd_vid_box( fid, VID_DEMO_BOX, VID_DEMO_BOX );

    if( bdd_vid_load( fid, path ) != WSN_ERR_NON ) {
        wsn_printf( "[video] cannot load that file/stream\r\n" );
        failures++;
        goto out;
    }
    if( bdd_vid_info( fid, &info ) != WSN_ERR_NON ) {
        failures++;
        goto out;
    }

    wsn_printf( "[video] %ux%u (source %ux%u) %u ms, %u fps, audio %u Hz / %u ch\r\n",
                (unsigned)info.width, (unsigned)info.height,
                (unsigned)info.src_width, (unsigned)info.src_height,
                (unsigned)info.duration_ms, (unsigned)info.fps,
                (unsigned)info.audio_rate, (unsigned)info.audio_channels );

    if( info.width == 0 || info.height == 0 ) {
        wsn_printf( "[video] no picture stream\r\n" );
        failures++;
        goto out;
    }

    /* 扬声器是同一条总线上的第二个设备；视频设备不会碰它，
     * 而是由应用把 PCM 搬运过去。 */
    if( info.audio_rate != 0 && bdd_spk_open( &spk ) == WSN_ERR_NON ) {
        (void)bdd_spk_set_format( spk, 22050, 1, 16 );
    } else {
        spk = DEV_OPEN_ID_INVALID;
    }

    if( bdd_vid_play( fid ) != WSN_ERR_NON ) {
        failures++;
        goto out;
    }

    limit = info.duration_ms ? info.duration_ms : VID_DEMO_MAX_MS;
    if( limit > VID_DEMO_MAX_MS ) {
        limit = VID_DEMO_MAX_MS;
    }

    for( elapsed = 0; elapsed < limit + 500u; elapsed += 20u ) {

        bdd_vid_grab_t g;

        wsn_sleep( 20 );

        g.dst     = g_vid_frame;
        g.dst_len = (WSN_U32)sizeof( g_vid_frame );
        g.stride  = 0;
        g.seq     = seq;
        g.copied  = 0;
        if( bdd_vid_grab( fid, &g ) == WSN_ERR_NON && g.copied > 0 ) {
            WSN_U32 sum;

            seq = g.seq;
            grabbed++;
            sum = frame_checksum( g_vid_frame, g.copied );
            if( sum != last_sum ) {
                last_sum = sum;
                changes++;
            }
        }
        if( spk != DEV_OPEN_ID_INVALID ) {
            pump_audio( fid, spk );
        }
        if( ( elapsed % 1000u ) == 0u ) {
            (void)bdd_vid_status( fid, &st );
            wsn_printf( "[video] t=%u ms pos=%u ms frames=%u eos=%u\r\n",
                        (unsigned)elapsed, (unsigned)st.position_ms,
                        (unsigned)grabbed, (unsigned)st.eos );
        }
        if( bdd_vid_status( fid, &st ) == WSN_ERR_NON && st.eos ) {
            wsn_printf( "[video] end of stream after %u ms\r\n", (unsigned)st.position_ms );
            break;
        }
    }

    /* 暂停：播放位置必须停止前进。 */
    {
        WSN_U32 p1, p2;

        (void)bdd_vid_pause( fid );
        (void)bdd_vid_status( fid, &st );
        p1 = st.position_ms;
        wsn_sleep( 300 );
        (void)bdd_vid_status( fid, &st );
        p2 = st.position_ms;
        if( p1 != p2 ) {
            wsn_printf( "[video] pause did not hold the position (%u -> %u)\r\n",
                        (unsigned)p1, (unsigned)p2 );
            failures++;
        }
    }

    /* 快进到中间位置，并检查播放是否从那里继续。 */
    if( info.duration_ms > 2000u ) {
        WSN_U32 target = info.duration_ms / 2u;

        (void)bdd_vid_seek( fid, target );
        (void)bdd_vid_play( fid );
        wsn_sleep( 500 );
        (void)bdd_vid_status( fid, &st );
        if( st.position_ms + 100u < target ) {
            wsn_printf( "[video] seek failed (%u < %u)\r\n",
                        (unsigned)st.position_ms, (unsigned)target );
            failures++;
        } else {
            bdd_vid_grab_t g;

            g.dst     = g_vid_frame;
            g.dst_len = (WSN_U32)sizeof( g_vid_frame );
            g.stride  = 0;
            g.seq     = seq;
            g.copied  = 0;
            if( bdd_vid_grab( fid, &g ) == WSN_ERR_NON && g.copied > 0 ) {
                seq = g.seq;
                grabbed++;
            }
        }
    }

    (void)bdd_vid_stop( fid );

    wsn_printf( "[video] frames=%u distinct=%u\r\n", (unsigned)grabbed, (unsigned)changes );
    if( grabbed < 5u || changes < 3u ) {
        wsn_printf( "[video] the picture never really moved\r\n" );
        failures++;
    }

out:
    if( spk != DEV_OPEN_ID_INVALID ) {
        (void)bdd_spk_stop( spk );
        (void)bdd_spk_close( spk );
    }
    if( fid != DEV_OPEN_ID_INVALID ) {
        (void)bdd_vid_unload( fid );
        (void)bdd_vid_close( fid );
    }
    wsn_printf( "[video] done - %s\r\n", failures == 0 ? "played" : "problems" );

    while( 1 ) {
        wsn_sleep( SEC2TICKS( 1 ) );
    }
}

WSN_VOID wsn_video_test( WSN_VOID )
{
    g_vid_path = ( wsn_demo_arg != NULL && wsn_demo_arg[0] != '\0' )
               ? wsn_demo_arg : "watch/apps/video/clips/demo.mp4";

    wsn_task_create( &g_vid_tcb, (WSN_U8 *)"video",
                     video_task, 5,
                     g_vid_stack, VID_DEMO_STACK_SIZE, 0 );
}

#endif /* CONFIG_BDD_PATTERN && Windows simulator */
