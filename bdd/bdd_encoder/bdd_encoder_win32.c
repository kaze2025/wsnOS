/**
 * @file bdd_encoder_win32.c
 * BDD "encoder" 设备：旋转编码器的事件队列与手势识别。
 *
 * 结构
 * ----
 * BDD 框架只知道 DEV_OPEN / DEV_CLOSE / DEV_READ / DEV_WRITE / DEV_IOCTL
 * （见 kernel/inc/wsn_bdd.h）。本文件把它们映射到两圈队列上：
 *
 *     数据源（LCD 窗口 / 编码器 ISR）
 *         bdd_encoder_feed_rotate() / feed_button() / feed_wheel()
 *             └─> raw 环（无锁：一个生产者，一个消费者）
 *
 *     使用方（框架主循环）
 *         bdd_encoder_read()
 *             └─> 时钟推进 + 手势状态机 ──> out 环 ──> 事件
 *
 * 原始样本和归纳后的事件分开，是因为前者来自中断（板卡上）或窗口过程
 * （模拟器），后者只有在**读取**时才能按时钟算出来（长按每秒一次、单击要
 * 等连击窗口）。生产者只写 raw 环，消费者只写 out 环和手势状态，两边不会
 * 同时改同一块内存 —— 与 bdd_touch 的环同一个模型。
 *
 * 模拟器里窗口过程运行在 lcd_pump 任务中，读取发生在框架任务中。wsnOS 在
 * Windows 上是协作式调度，两个函数都不会被对方从中间切走，所以寄存器以外
 * 的共享状态（open 标志、环头尾）不需要锁。
 */

#include "wsn_internal.h"
#include "wsn_platform.h"

#include "bdd_encoder.h"

#if ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )

/* 64 个事件。按键是人手速度，滚轮可能一下来好几格；环满时丢最旧的，
 * 保证最新的样本（尤其是松开）总能通过。 */
#define ENC_QUEUE_SIZE      64u

/* raw 环里的样本种类。 */
#define ENC_RAW_ROTATE      0u
#define ENC_RAW_DOWN        1u
#define ENC_RAW_UP          2u

typedef struct
{
    WSN_U32 type;
    WSN_S32 delta;
    WSN_U32 ms;         /* 样本产生的时刻 */
} enc_raw_t;

static struct
{
    WSN_BOOL            open;

    /* 生产者 -> 消费者：原始样本。 */
    WSN_U32             raw_head;
    WSN_U32             raw_tail;
    enc_raw_t           raw[ENC_QUEUE_SIZE];

    /* 消费者 -> 使用方：归纳后的事件。 */
    WSN_U32             out_head;
    WSN_U32             out_tail;
    bdd_encoder_event_t out[ENC_QUEUE_SIZE];

    /* 只有生产者会写：滚轮余数（Windows 的 1/120 格）与按键电平。 */
    WSN_S32             wheel_rem;
    WSN_U32             button_down;

    /* 只有消费者会写：手势状态。 */
    WSN_U32             pressed;
    WSN_U32             press_ms;
    WSN_U32             release_ms;
    WSN_U32             click_pending;  /* 一下短按在等连击窗口          */
    WSN_U32             second_press;   /* 当前这按可能是连击的第二下    */
    WSN_U32             long_next_ms;   /* 下一次长按报告的时刻，0 = 无  */
    WSN_S32             rot_acc;        /* 一次读取内合并的转动格数      */
} g_enc;

static WSN_DRIVER          enc_drv;
static WSN_DEVICE          enc_dev;
static WSN_DEV_OPERATION   enc_ops;

/*----------------------------------------------------------------------------
 * 队列
 *--------------------------------------------------------------------------*/
static WSN_U32 raw_count( WSN_VOID )
{
    return ( g_enc.raw_head + ENC_QUEUE_SIZE - g_enc.raw_tail ) % ENC_QUEUE_SIZE;
}

static WSN_U32 out_count( WSN_VOID )
{
    return ( g_enc.out_head + ENC_QUEUE_SIZE - g_enc.out_tail ) % ENC_QUEUE_SIZE;
}

static WSN_VOID raw_push( WSN_U32 type, WSN_S32 delta, WSN_U32 ms )
{
    WSN_U32 next;

    if( g_enc.open == WSN_FALSE ) {
        return;                     /* 没有人在监听 */
    }

    next = ( g_enc.raw_head + 1u ) % ENC_QUEUE_SIZE;
    if( next == g_enc.raw_tail ) {
        g_enc.raw_tail = ( g_enc.raw_tail + 1u ) % ENC_QUEUE_SIZE;
    }

    g_enc.raw[g_enc.raw_head].type  = type;
    g_enc.raw[g_enc.raw_head].delta = delta;
    g_enc.raw[g_enc.raw_head].ms    = ms;
    g_enc.raw_head = next;
}

static WSN_VOID out_push( WSN_U32 type, WSN_S32 delta, WSN_U32 held_ms )
{
    WSN_U32 next = ( g_enc.out_head + 1u ) % ENC_QUEUE_SIZE;

    if( next == g_enc.out_tail ) {
        g_enc.out_tail = ( g_enc.out_tail + 1u ) % ENC_QUEUE_SIZE;
    }

    g_enc.out[g_enc.out_head].valid   = 1u;
    g_enc.out[g_enc.out_head].type    = type;
    g_enc.out[g_enc.out_head].delta   = delta;
    g_enc.out[g_enc.out_head].held_ms = held_ms;
    g_enc.out_head = next;
}

/* 转动是累积着发的：一次读取里连着转过的所有格合成一个 ROTATE，应用不用
 * 为滚轮刷出来的一串小事件写循环。按键事件之前先把余量发出去，事件顺序
 * 才和手操作的顺序一致。 */
static WSN_VOID flush_rotate( WSN_VOID )
{
    if( g_enc.rot_acc != 0 ) {
        out_push( BDD_ENCODER_ROTATE, g_enc.rot_acc, 0u );
        g_enc.rot_acc = 0;
    }
}

/*----------------------------------------------------------------------------
 * 手势状态机（只在读取侧推进）
 *--------------------------------------------------------------------------*/
/* 把时钟推到 @p now：按住时每秒报告一次长按；单击在连击窗口过去后报告。 */
static WSN_VOID timers_to( WSN_U32 now )
{
    if( g_enc.pressed != 0u ) {

        if( g_enc.long_next_ms == 0u ||
            (WSN_S32)( now - g_enc.long_next_ms ) < 0 ) {
            return;
        }

        /* 第二下一直按到了长按：它已经不可能组成连击，先前那一下就是
         * 一次单击，补在 LONG 前面发出去。 */
        if( g_enc.click_pending != 0u && g_enc.second_press != 0u ) {
            flush_rotate();
            out_push( BDD_ENCODER_CLICK, 0, 0u );
            g_enc.click_pending = 0u;
            g_enc.second_press  = 0u;
        }

        flush_rotate();
        out_push( BDD_ENCODER_LONG, 0, now - g_enc.press_ms );

        /* 正常情况下 next = 上一拍 + 1 s；消费者卡住过（落后不止一拍）就
         * 不把一串过期回调一次倒出来 —— 只补这一次，下一拍从现在开始算。 */
        g_enc.long_next_ms += BDD_ENCODER_LONG_MS;
        if( (WSN_S32)( now - g_enc.long_next_ms ) >= 0 ) {
            g_enc.long_next_ms = now + BDD_ENCODER_LONG_MS;
        }
    }
    else if( g_enc.click_pending != 0u &&
             (WSN_S32)( now - g_enc.release_ms - BDD_ENCODER_DOUBLE_MS ) >= 0 ) {

        /* 连击窗口过去了，没有第二下：这是一次单击。 */
        flush_rotate();
        out_push( BDD_ENCODER_CLICK, 0, 0u );
        g_enc.click_pending = 0u;
        g_enc.second_press  = 0u;
    }
}

static WSN_VOID apply_raw( const enc_raw_t *r )
{
    if( r->type == ENC_RAW_ROTATE ) {
        g_enc.rot_acc += r->delta;
        return;
    }

    if( r->type == ENC_RAW_DOWN ) {

        /* 上一按还在等连击窗口：这一下可能是它的第二下。是不是，松开时
         * 才知道（松开得够快 -> DOUBLE；按到长按 -> 上一次是单击）。 */
        g_enc.second_press = g_enc.click_pending;
        g_enc.pressed      = 1u;
        g_enc.press_ms     = r->ms;
        g_enc.long_next_ms = r->ms + BDD_ENCODER_LONG_MS;

        flush_rotate();
        out_push( BDD_ENCODER_DOWN, 0, 0u );
        return;
    }

    /* ENC_RAW_UP。丢了一次 DOWN（换屏幕时 drain 过）就只当没发生过，
     * 不要凭一个孤立的松开去猜按住多久。 */
    if( g_enc.pressed == 0u ) {
        return;
    }

    {
        WSN_U32 held = r->ms - g_enc.press_ms;

        g_enc.pressed      = 0u;
        g_enc.long_next_ms = 0u;

        flush_rotate();
        out_push( BDD_ENCODER_UP, 0, 0u );

        if( held >= BDD_ENCODER_LONG_MS ) {
            /* 已经是长按：不算单击，也不参与连击。 */
            g_enc.click_pending = 0u;
            g_enc.second_press  = 0u;
        }
        else if( g_enc.second_press != 0u ) {
            g_enc.second_press  = 0u;
            g_enc.click_pending = 0u;
            flush_rotate();
            out_push( BDD_ENCODER_DOUBLE, 0, 0u );
        }
        else {
            g_enc.click_pending = 1u;
            g_enc.release_ms    = r->ms;
        }
    }
}

/* 把 raw 环里的样本按时间顺序消化进出 out 环。 */
static WSN_VOID encoder_service( WSN_U32 now )
{
    while( g_enc.raw_tail != g_enc.raw_head ) {
        enc_raw_t r = g_enc.raw[g_enc.raw_tail];

        g_enc.raw_tail = ( g_enc.raw_tail + 1u ) % ENC_QUEUE_SIZE;

        /* 先补发这个样本之前就该到的时间事件，再处理样本本身。 */
        timers_to( r.ms );
        apply_raw( &r );
    }

    timers_to( now );
    flush_rotate();
}

/*----------------------------------------------------------------------------
 * 注入点（由 LCD 窗口的消息泵 / 板卡的 ISR 调用）
 *--------------------------------------------------------------------------*/
WSN_VOID bdd_encoder_feed_rotate( WSN_S32 detents )
{
    if( g_enc.open == WSN_FALSE || detents == 0 ) {
        return;
    }
    raw_push( ENC_RAW_ROTATE, detents, wsn_get_msec() );
}

WSN_VOID bdd_encoder_feed_wheel( WSN_S32 wheel_delta )
{
    WSN_S32 steps;

    if( g_enc.open == WSN_FALSE ) {
        return;
    }

    /* Windows 的滚轮以 120 为一格，高精度设备会送来 1/120 的零头：累积到
     * 一整格再交给编码器，和真实编码器“一格一格”的节奏一致。 */
    g_enc.wheel_rem += wheel_delta;
    steps = g_enc.wheel_rem / BDD_ENCODER_WHEEL_DELTA;
    g_enc.wheel_rem -= steps * BDD_ENCODER_WHEEL_DELTA;

    if( steps != 0 ) {
        bdd_encoder_feed_rotate( steps );
    }
}

WSN_VOID bdd_encoder_feed_button( WSN_U32 pressed )
{
    pressed = pressed ? 1u : 0u;

    if( g_enc.open == WSN_FALSE || pressed == g_enc.button_down ) {
        return;                     /* 消抖：电平没变就不产生样本 */
    }
    g_enc.button_down = pressed;

    raw_push( pressed ? ENC_RAW_DOWN : ENC_RAW_UP, 0, wsn_get_msec() );
}

/*----------------------------------------------------------------------------
 * BDD 设备操作
 *--------------------------------------------------------------------------*/
static WSN_VOID encoder_reset( WSN_VOID )
{
    g_enc.raw_head = g_enc.raw_tail = 0;
    g_enc.out_head = g_enc.out_tail = 0;
    g_enc.wheel_rem = 0;
    g_enc.pressed = 0u;
    g_enc.press_ms = 0u;
    g_enc.release_ms = 0u;
    g_enc.click_pending = 0u;
    g_enc.second_press = 0u;
    g_enc.long_next_ms = 0u;
    g_enc.rot_acc = 0;
}

static WSN_U32 enc_open( pWSN_DEVICE dev )
{
    (void)dev;

    /* 本次打开之前的样本属于另一个使用方。 */
    encoder_reset();
    g_enc.button_down = 0u;
    g_enc.open = WSN_TRUE;
    return 0;
}

static WSN_U32 enc_close( pWSN_DEVICE dev )
{
    (void)dev;

    g_enc.open = WSN_FALSE;
    encoder_reset();
    g_enc.button_down = 0u;
    return 0;
}

static WSN_U32 enc_read( pWSN_DEVICE dev, WSN_U8 *data, WSN_U32 len )
{
    bdd_encoder_event_t *ev;

    (void)dev;

    /* dev_read() 中没有“队列为空”的错误，因此处理函数总是成功，并通过
     * ev.valid 报告是否为空。 */
    if( data == WSN_NULL || len < sizeof( bdd_encoder_event_t ) ) {
        return 0;
    }
    ev = (bdd_encoder_event_t *)data;
    ev->valid = 0u;

    encoder_service( wsn_get_msec() );

    if( g_enc.out_head == g_enc.out_tail ) {
        return 0;
    }

    *ev = g_enc.out[g_enc.out_tail];
    g_enc.out_tail = ( g_enc.out_tail + 1u ) % ENC_QUEUE_SIZE;
    ev->valid = 1u;
    return 0;
}

static WSN_U32 enc_ioctl( pWSN_DEVICE dev, WSN_U32 cmd, WSN_VOID *arg )
{
    (void)dev;

    switch( cmd ) {

    case BDD_ENCODER_IOCTL_PENDING:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        *(WSN_U32 *)arg = raw_count() + out_count();
        return 0;

    case BDD_ENCODER_IOCTL_DRAIN:
        /* 按键电平是物理事实（手可能还按着），保留；其余归零。 */
        encoder_reset();
        return 0;

    default:
        return WSN_ERR_PARAM;
    }
}

/*----------------------------------------------------------------------------
 * 驱动
 *--------------------------------------------------------------------------*/
static WSN_U32 encoder_install( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;
    wsn_printf( "[encoder] rotary encoder installed on the virtual bus\r\n" );
    return 0;
}

static WSN_U32 encoder_uninstall( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;

    (void)enc_close( WSN_NULL );
    return 0;
}

WSN_VOID bdd_encoder_register( WSN_VOID )
{
    memset( &g_enc, 0, sizeof( g_enc ) );

    wsn_drv_init( &enc_drv, TYPE_ONLY_ONCE, encoder_install, encoder_uninstall,
                  (WSN_U8 *)BDD_ENCODER_NAME );
    wsn_drv_register( &enc_drv, (WSN_U8 *)"/vbus" );

    wsn_dev_init( &enc_dev, (WSN_U8 *)BDD_ENCODER_NAME, ~0, WSN_NULL );
    wsn_ops_init( &enc_ops, enc_open, enc_close,
                  enc_read, WSN_NULL, enc_ioctl );
    wsn_dev_register( &enc_dev, &enc_ops, (WSN_U8 *)"/vbus" );
}

/*----------------------------------------------------------------------------
 * 封装（dev_open()/dev_read()/dev_ioctl() 的薄糖）
 *--------------------------------------------------------------------------*/
WSN_ERR_NO bdd_encoder_open( DEV_OPEN_ID *fid )
{
    return dev_open( (WSN_U8 *)BDD_ENCODER_PATH, O_RDONLY, fid );
}

WSN_ERR_NO bdd_encoder_close( DEV_OPEN_ID fid )
{
    return dev_close( fid );
}

WSN_U32 bdd_encoder_read( DEV_OPEN_ID fid, bdd_encoder_event_t *ev )
{
    if( ev == WSN_NULL ) {
        return 0;
    }
    ev->valid = 0u;
    if( dev_read( fid, (WSN_U8 *)ev, (WSN_U32)sizeof( *ev ) ) != WSN_ERR_NON ) {
        return 0;
    }
    return ev->valid ? 1u : 0u;
}

WSN_U32 bdd_encoder_pending( DEV_OPEN_ID fid )
{
    WSN_U32 pending = 0;

    (void)dev_ioctl( fid, BDD_ENCODER_IOCTL_PENDING, &pending );
    return pending;
}

WSN_ERR_NO bdd_encoder_drain( DEV_OPEN_ID fid )
{
    return dev_ioctl( fid, BDD_ENCODER_IOCTL_DRAIN, WSN_NULL );
}

#else  /* 非 Windows 模拟器 */

WSN_VOID bdd_encoder_register( WSN_VOID )
{
}

WSN_ERR_NO bdd_encoder_open( DEV_OPEN_ID *fid )
{
    if( fid != WSN_NULL ) {
        *fid = DEV_OPEN_ID_INVALID;
    }
    return WSN_ERR_DEV_OPEN;
}

WSN_ERR_NO bdd_encoder_close( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_U32 bdd_encoder_read( DEV_OPEN_ID fid, bdd_encoder_event_t *ev )
{
    (void)fid;
    if( ev != WSN_NULL ) {
        ev->valid = 0u;
    }
    return 0;
}

WSN_U32 bdd_encoder_pending( DEV_OPEN_ID fid )
{
    (void)fid;
    return 0;
}

WSN_ERR_NO bdd_encoder_drain( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_VOID bdd_encoder_feed_rotate( WSN_S32 detents )
{
    (void)detents;
}

WSN_VOID bdd_encoder_feed_button( WSN_U32 pressed )
{
    (void)pressed;
}

WSN_VOID bdd_encoder_feed_wheel( WSN_S32 wheel_delta )
{
    (void)wheel_delta;
}

#endif /* GCC_EMULATE && WSN_PLATFORM_WINDOWS */
