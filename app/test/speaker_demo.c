/**
 * @file speaker_demo.c
 * 扬声器演示：`wsnOS.exe speaker`。
 *
 * 演练向 BDD 扬声器设备（bdd/bdd_speaker/，路径 "/vbus/speaker"）
 * 供入声音的三种方式：
 *
 *   1. BDD_SPK_IOCTL_TONE  - 一段上扬的三音提示音，由驱动合成；
 *   2. dev_write()         - 0.6 s 的原始 PCM 经由设备流式写入，
 *                            与板级 I2S 驱动收到的是同一个调用；
 *   3. BDD_SPK_IOCTL_PLAY  - 在运行时写入设备文件系统的
 *                            RIFF/WAVE 文件，然后回放。
 *
 * 一切都走 dev_open()/dev_ioctl()/dev_write()/dev_close()：
 * 演示从不包含 winmm。声音是异步排队的，所以每一步都要等
 * BDD_SPK_IOCTL_BUSY 清除后才开始下一步。
 */

#include "wsn_api.h"
#include "wsn_test.h"

#if ( CONFIG_BDD_PATTERN > 0 ) && ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )

#include "bdd_speaker.h"

#if ( CONFIG_FS > 0 )
#include "fs.h"
#endif

#include <math.h>
#include <string.h>

#define SPK_DEMO_STACK_SIZE     ( 4u * 1024u )
#define SPK_DEMO_RATE           22050u
#define SPK_DEMO_CHANNELS       1u
#define SPK_DEMO_BITS           16u
#define SPK_DEMO_ALIGN          ( SPK_DEMO_CHANNELS * SPK_DEMO_BITS / 8u )
#define SPK_DEMO_WAV_NAME       "speaker_demo.wav"

#define SPK_DEMO_TWO_PI         6.28318530717958647692
#define SPK_DEMO_AMP            0.30

static WSN_TASK_TCB g_spk_tcb;
static PORT_STACK   g_spk_stack[SPK_DEMO_STACK_SIZE];
static int          g_spk_failures;

static void wait_until_done( DEV_OPEN_ID fid )
{
    WSN_U32 guard = 400;            /* 约 4 s 后放弃 */

    while( bdd_spk_busy( fid ) && --guard > 0 ) {
        wsn_sleep( 10 );
    }
}

/*----------------------------------------------------------------------------
 * 采样生成
 *--------------------------------------------------------------------------*/
/* 生成 `count' 个正弦采样，两端带短暂淡入淡出，使音符起止时
 * 不会出现爆音。 */
static void fill_sine( WSN_S16 *pcm, WSN_U32 count, double freq, double *phase )
{
    WSN_U32 fade = ( SPK_DEMO_RATE * 10u ) / 1000u;   /* 10 ms */
    WSN_U32 i;

    if( fade > count / 2u ) {
        fade = count / 2u;
    }

    for( i = 0; i < count; i++ ) {

        double env = 1.0;

        if( fade > 0 && i < fade ) {
            env = (double)i / (double)fade;
        } else if( fade > 0 && i + fade >= count ) {
            env = (double)( count - 1u - i ) / (double)fade;
        }
        pcm[i] = (WSN_S16)( sin( *phase ) * env * SPK_DEMO_AMP * 32767.0 );

        *phase += ( SPK_DEMO_TWO_PI * freq ) / (double)SPK_DEMO_RATE;
        if( *phase > SPK_DEMO_TWO_PI ) {
            *phase -= SPK_DEMO_TWO_PI;
        }
    }
}

static WSN_VOID put_u16( WSN_U8 *p, WSN_U16 v )
{
    p[0] = (WSN_U8)( v & 0xFFu );
    p[1] = (WSN_U8)( ( v >> 8 ) & 0xFFu );
}

static WSN_VOID put_u32( WSN_U8 *p, WSN_U32 v )
{
    p[0] = (WSN_U8)( v & 0xFFu );
    p[1] = (WSN_U8)( ( v >> 8 ) & 0xFFu );
    p[2] = (WSN_U8)( ( v >> 16 ) & 0xFFu );
    p[3] = (WSN_U8)( ( v >> 24 ) & 0xFFu );
}

/* 把一段六音符的短曲构造成完整的内存 RIFF/WAVE 映像。采用
 * 最朴素的布局（44 字节文件头，一个 fmt 块 + 一个 data 块），
 * 使驱动的解析器拿到的文件与 PC 工具写出的完全一样。 */
static WSN_U8 *make_jingle( WSN_U32 *out_len )
{
    static const WSN_U16 notes[] = { 523, 659, 784, 1047, 784, 1047 };  /* C5 E5 G5 C6 */
    const WSN_U32 note_ms = 160u;
    const WSN_U32 gap_ms  = 50u;
    const WSN_U32 spms    = SPK_DEMO_RATE / 1000u;          /* 每毫秒采样数 */
    const WSN_U32 note_n  = note_ms * spms;
    const WSN_U32 gap_n   = gap_ms * spms;
    const WSN_U32 pcm_len = (WSN_U32)( sizeof( notes ) / sizeof( notes[0] ) ) *
                            ( note_n + gap_n ) * 2u;
    const WSN_U32 total   = 44u + pcm_len;

    WSN_U8  *wav;
    WSN_S16 *pcm;
    WSN_U32  i;
    WSN_U32  pos = 0;
    double   phase = 0.0;

    wav = wsn_mem_alloc( total );
    if( wav == WSN_NULL ) {
        return WSN_NULL;
    }
    pcm = (WSN_S16 *)( wav + 44 );

    for( i = 0; i < (WSN_U32)( sizeof( notes ) / sizeof( notes[0] ) ); i++ ) {
        fill_sine( pcm + pos, note_n, (double)notes[i], &phase );
        pos += note_n;
        if( gap_n > 0 ) {
            memset( pcm + pos, 0, gap_n * 2u );
            pos += gap_n;
        }
    }

    memcpy( wav + 0,  "RIFF", 4 );
    put_u32( wav + 4,  total - 8u );
    memcpy( wav + 8,  "WAVE", 4 );
    memcpy( wav + 12, "fmt ", 4 );
    put_u32( wav + 16, 16u );                               /* PCM fmt 块大小 */
    put_u16( wav + 20, 1u );                                /* PCM */
    put_u16( wav + 22, SPK_DEMO_CHANNELS );
    put_u32( wav + 24, SPK_DEMO_RATE );
    put_u32( wav + 28, SPK_DEMO_RATE * SPK_DEMO_ALIGN );    /* 字节/秒 */
    put_u16( wav + 32, SPK_DEMO_ALIGN );
    put_u16( wav + 34, SPK_DEMO_BITS );
    memcpy( wav + 36, "data", 4 );
    put_u32( wav + 40, pcm_len );

    *out_len = total;
    return wav;
}

/*----------------------------------------------------------------------------
 * 演示步骤
 *--------------------------------------------------------------------------*/
static void step_tones( DEV_OPEN_ID fid )
{
    static const WSN_U32 hz[] = { 523u, 659u, 880u };
    WSN_U32 i;

    for( i = 0; i < (WSN_U32)( sizeof( hz ) / sizeof( hz[0] ) ); i++ ) {

        wsn_printf( "[speaker] tone %u Hz / 160 ms\r\n", (unsigned)hz[i] );
        if( bdd_spk_tone( fid, hz[i], 160u ) != WSN_ERR_NON ) {
            wsn_printf( "[speaker]   tone failed (audio device unavailable?)\r\n" );
            g_spk_failures++;
            return;
        }
        wait_until_done( fid );
    }
}

static void step_stream( DEV_OPEN_ID fid )
{
    /* 通过 dev_write() 写入 0.6 s 的 220 Hz：这正是内核在 DAC 由 DMA
     * 供数的板子上会发起的调用。缓冲区放在堆上，因为驱动会拷贝它
     * 并在混音器仍在播放时就返回。 */
    const WSN_U32 count = ( SPK_DEMO_RATE * 600u ) / 1000u;
    const WSN_U32 bytes = count * SPK_DEMO_ALIGN;
    WSN_S16 *pcm = (WSN_S16 *)wsn_mem_alloc( bytes );
    double   phase = 0.0;

    if( pcm == WSN_NULL ) {
        g_spk_failures++;
        return;
    }

    fill_sine( pcm, count, 220.0, &phase );
    wsn_printf( "[speaker] dev_write: 0.6 s of 220 Hz PCM (%u bytes)\r\n",
                (unsigned)bytes );

    if( dev_write( fid, (WSN_U8 *)pcm, bytes ) != WSN_ERR_NON ) {
        wsn_printf( "[speaker]   dev_write failed\r\n" );
        g_spk_failures++;
    }
    wait_until_done( fid );

    wsn_mem_free( (WSN_U8 **)&pcm );
}

static void step_wav( DEV_OPEN_ID fid )
{
#if ( CONFIG_FS > 0 )
    WSN_U8 *wav;
    WSN_U32 len = 0;

    if( !fs_is_mounted() && fs_mount( WSN_NULL ) != 0 ) {
        wsn_printf( "[speaker] filesystem not mounted - skipping WAV playback\r\n" );
        return;
    }

    wav = make_jingle( &len );
    if( wav == WSN_NULL ) {
        g_spk_failures++;
        return;
    }

    if( fs_write_file( SPK_DEMO_WAV_NAME, wav, len ) != 0 ) {
        wsn_printf( "[speaker] cannot write %s\r\n", SPK_DEMO_WAV_NAME );
        g_spk_failures++;
        wsn_mem_free( &wav );
        return;
    }
    wsn_mem_free( &wav );

    wsn_printf( "[speaker] playing %s (%u bytes) through BDD_SPK_IOCTL_PLAY\r\n",
                SPK_DEMO_WAV_NAME, (unsigned)len );

    if( bdd_spk_play( fid, SPK_DEMO_WAV_NAME ) != WSN_ERR_NON ) {
        wsn_printf( "[speaker]   playback failed\r\n" );
        g_spk_failures++;
        return;
    }
    wait_until_done( fid );
#else
    (void)fid;
    wsn_printf( "[speaker] CONFIG_FS is off - skipping WAV playback\r\n" );
#endif
}

static WSN_VOID speaker_task( WSN_VOID )
{
    DEV_OPEN_ID fid = DEV_OPEN_ID_INVALID;

    wsn_printf( "[speaker] BDD device %s\r\n", BDD_SPEAKER_PATH );

    if( bdd_spk_open( &fid ) != WSN_ERR_NON ) {
        wsn_printf( "[speaker] cannot open the device (is another task using it?)\r\n" );
        while( 1 ) {
            wsn_sleep( SEC2TICKS( 1 ) );
        }
    }

    (void)bdd_spk_set_volume( fid, 70u );
    wsn_printf( "[speaker] volume 70%%\r\n" );

    step_tones( fid );
    step_stream( fid );
    step_wav( fid );

    (void)bdd_spk_stop( fid );
    (void)bdd_spk_close( fid );

    wsn_printf( "[speaker] done - %s\r\n",
                g_spk_failures == 0 ? "every step played" : "some steps failed" );

    while( 1 ) {
        wsn_sleep( SEC2TICKS( 1 ) );
    }
}

WSN_VOID wsn_speaker_test( WSN_VOID )
{
    g_spk_failures = 0;
    wsn_task_create( &g_spk_tcb, (WSN_U8 *)"speaker",
                     speaker_task, 5,
                     g_spk_stack, SPK_DEMO_STACK_SIZE, WSN_NULL );
}

#endif /* CONFIG_BDD_PATTERN && Windows simulator */
