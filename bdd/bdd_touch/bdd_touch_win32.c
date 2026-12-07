/**
 * @file bdd_touch_win32.c
 * BDD "touch" 设备：模拟器窗口与 GUI 栈之间的输入队列。
 *
 * 移植层的结构
 * -----------------
 * BDD 框架只知道 DEV_OPEN / DEV_CLOSE / DEV_READ / DEV_WRITE /
 * DEV_IOCTL（见 kernel/inc/wsn_bdd.h）。本文件把它们映射到一小圈输入
 * 样本上：
 *
 *     dev_read()                 -> touch_read()   弹出一个样本
 *     ioctl(PENDING / DRAIN)                    队列记账
 *
 * 并导出三个供样本“来源”调用的注入点：
 *
 *     bdd_touch_feed_pointer( action, x, y )
 *     bdd_touch_feed_key( key, pressed )
 *     bdd_touch_feed_text( code_point )
 *
 * Windows LCD 驱动（bdd/bdd_lcd/）在其窗口过程中调用它们，也就是在泵送
 * 窗口消息的 wsnOS 任务中调用。在板卡上，同样这三个调用会来自触摸控制器
 * 的中断处理程序（I2C 读取 + 解码），这也是队列被设计为无锁环形缓冲区的
 * 原因：一个生产者（中断）和一个消费者（GUI 任务），push 或 pop 的过程中
 * 不可能发生任务上下文切换。
 *
 * GUI 栈所需的一切都在 bdd_touch_*() 之后；本文件之上的任何代码都不需要
 * 了解 Win32 消息、面板坐标或按键码。
 */

#include "wsn_internal.h"
#include "wsn_platform.h"

#include "bdd_touch.h"

#if ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )

/* 64 个样本：两次 LVGL 读取之间，鼠标可能产生若干次移动。环满时丢弃最旧
 * 的样本，以保证最新的样本——尤其是释放事件——总能通过。 */
#define TOUCH_QUEUE_SIZE    64u

static struct
{
    WSN_BOOL            open;       /* 有客户端持有该设备 */
    WSN_U32             head;
    WSN_U32             tail;
    bdd_touch_event_t   q[TOUCH_QUEUE_SIZE];
} g_touch;

static WSN_DRIVER          touch_drv;
static WSN_DEVICE          touch_dev;
static WSN_DEV_OPERATION   touch_ops;

/*----------------------------------------------------------------------------
 * 队列
 *--------------------------------------------------------------------------*/
static WSN_U32 touch_count( WSN_VOID )
{
    return ( g_touch.head + TOUCH_QUEUE_SIZE - g_touch.tail ) % TOUCH_QUEUE_SIZE;
}

static WSN_VOID touch_push( WSN_U32 type, WSN_U32 action, WSN_S32 x, WSN_S32 y,
                            WSN_U32 code )
{
    WSN_U32 next;

    if( g_touch.open == WSN_FALSE ) {
        return;                     /* 没有人在监听 */
    }

    next = ( g_touch.head + 1u ) % TOUCH_QUEUE_SIZE;
    if( next == g_touch.tail ) {
        g_touch.tail = ( g_touch.tail + 1u ) % TOUCH_QUEUE_SIZE;
    }

    g_touch.q[g_touch.head].valid  = 1u;
    g_touch.q[g_touch.head].type   = type;
    g_touch.q[g_touch.head].action = action;
    g_touch.q[g_touch.head].x      = x;
    g_touch.q[g_touch.head].y      = y;
    g_touch.q[g_touch.head].code   = code;
    g_touch.head = next;
}

/*----------------------------------------------------------------------------
 * 注入点（由 LCD 窗口的消息泵调用）
 *--------------------------------------------------------------------------*/
WSN_VOID bdd_touch_feed_pointer( WSN_U32 action, WSN_S32 x, WSN_S32 y )
{
    touch_push( BDD_TOUCH_TYPE_POINTER, action, x, y, 0u );
}

WSN_VOID bdd_touch_feed_key( WSN_U32 key, WSN_U32 pressed )
{
    touch_push( BDD_TOUCH_TYPE_KEY, pressed ? 1u : 0u, 0, 0, key );
}

WSN_VOID bdd_touch_feed_text( WSN_U32 code_point )
{
    /* 一个字符就是一次按下紧接着一次释放，与键盘驱动交付它的方式相同。 */
    touch_push( BDD_TOUCH_TYPE_TEXT, 1u, 0, 0, code_point );
    touch_push( BDD_TOUCH_TYPE_TEXT, 0u, 0, 0, code_point );
}

/*----------------------------------------------------------------------------
 * BDD 设备操作
 *--------------------------------------------------------------------------*/
static WSN_U32 touch_open( pWSN_DEVICE dev )
{
    (void)dev;

    /* 本次打开之前的样本属于另一个屏幕。 */
    g_touch.head = 0;
    g_touch.tail = 0;
    g_touch.open = WSN_TRUE;
    return 0;
}

static WSN_U32 touch_close( pWSN_DEVICE dev )
{
    (void)dev;

    g_touch.open = WSN_FALSE;
    g_touch.head = 0;
    g_touch.tail = 0;
    return 0;
}

static WSN_U32 touch_read( pWSN_DEVICE dev, WSN_U8 *data, WSN_U32 len )
{
    bdd_touch_event_t *ev;

    (void)dev;

    /* dev_read() 中没有“队列为空”的错误，因此处理函数总是成功，并通过
     * ev.valid 报告是否为空。 */
    if( data == WSN_NULL || len < sizeof( bdd_touch_event_t ) ) {
        return 0;
    }
    ev = (bdd_touch_event_t *)data;
    ev->valid = 0u;

    if( g_touch.head == g_touch.tail ) {
        return 0;
    }

    *ev = g_touch.q[g_touch.tail];
    g_touch.tail = ( g_touch.tail + 1u ) % TOUCH_QUEUE_SIZE;
    ev->valid = 1u;
    return 0;
}

static WSN_U32 touch_ioctl( pWSN_DEVICE dev, WSN_U32 cmd, WSN_VOID *arg )
{
    (void)dev;

    switch( cmd ) {

    case BDD_TOUCH_IOCTL_PENDING:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        *(WSN_U32 *)arg = touch_count();
        return 0;

    case BDD_TOUCH_IOCTL_DRAIN:
        g_touch.tail = g_touch.head;
        return 0;

    default:
        return WSN_ERR_PARAM;
    }
}

/*----------------------------------------------------------------------------
 * 驱动
 *--------------------------------------------------------------------------*/
static WSN_U32 touch_install( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;
    wsn_printf( "[touch] window-fed touch input installed on the virtual bus\r\n" );
    return 0;
}

static WSN_U32 touch_uninstall( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;

    (void)touch_close( WSN_NULL );
    return 0;
}

WSN_VOID bdd_touch_register( WSN_VOID )
{
    memset( &g_touch, 0, sizeof( g_touch ) );

    wsn_drv_init( &touch_drv, TYPE_ONLY_ONCE, touch_install, touch_uninstall,
                  (WSN_U8 *)BDD_TOUCH_NAME );
    wsn_drv_register( &touch_drv, (WSN_U8 *)"/vbus" );

    wsn_dev_init( &touch_dev, (WSN_U8 *)BDD_TOUCH_NAME, ~0, WSN_NULL );
    wsn_ops_init( &touch_ops, touch_open, touch_close,
                  touch_read, WSN_NULL, touch_ioctl );
    wsn_dev_register( &touch_dev, &touch_ops, (WSN_U8 *)"/vbus" );
}

/*----------------------------------------------------------------------------
 * 封装（dev_open()/dev_read()/dev_ioctl() 的薄糖）
 *--------------------------------------------------------------------------*/
WSN_ERR_NO bdd_touch_open( DEV_OPEN_ID *fid )
{
    return dev_open( (WSN_U8 *)BDD_TOUCH_PATH, O_RDONLY, fid );
}

WSN_ERR_NO bdd_touch_close( DEV_OPEN_ID fid )
{
    return dev_close( fid );
}

WSN_U32 bdd_touch_read( DEV_OPEN_ID fid, bdd_touch_event_t *ev )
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

WSN_U32 bdd_touch_pending( DEV_OPEN_ID fid )
{
    WSN_U32 pending = 0;

    (void)dev_ioctl( fid, BDD_TOUCH_IOCTL_PENDING, &pending );
    return pending;
}

WSN_ERR_NO bdd_touch_drain( DEV_OPEN_ID fid )
{
    return dev_ioctl( fid, BDD_TOUCH_IOCTL_DRAIN, WSN_NULL );
}

#else  /* 非 Windows 模拟器 */

WSN_VOID bdd_touch_register( WSN_VOID )
{
}

WSN_ERR_NO bdd_touch_open( DEV_OPEN_ID *fid )
{
    if( fid != WSN_NULL ) {
        *fid = DEV_OPEN_ID_INVALID;
    }
    return WSN_ERR_DEV_OPEN;
}

WSN_ERR_NO bdd_touch_close( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_U32 bdd_touch_read( DEV_OPEN_ID fid, bdd_touch_event_t *ev )
{
    (void)fid;
    if( ev != WSN_NULL ) {
        ev->valid = 0u;
    }
    return 0;
}

WSN_U32 bdd_touch_pending( DEV_OPEN_ID fid )
{
    (void)fid;
    return 0;
}

WSN_ERR_NO bdd_touch_drain( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_VOID bdd_touch_feed_pointer( WSN_U32 action, WSN_S32 x, WSN_S32 y )
{
    (void)action; (void)x; (void)y;
}

WSN_VOID bdd_touch_feed_key( WSN_U32 key, WSN_U32 pressed )
{
    (void)key; (void)pressed;
}

WSN_VOID bdd_touch_feed_text( WSN_U32 code_point )
{
    (void)code_point;
}

#endif /* GCC_EMULATE && WSN_PLATFORM_WINDOWS */
