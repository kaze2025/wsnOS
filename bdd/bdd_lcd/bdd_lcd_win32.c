/**
 * @file bdd_lcd_win32.c
 * Windows 模拟器上的 BDD "lcd" 设备：一个 Win32 窗口、一块与配置同格式
 * 的 DIB 表面（RGB565 或 ARGB8888），以及一块存放帧缓冲的模拟 PSRAM 区域。
 *
 * 移植层的结构
 * -----------------
 * BDD 框架只知道 DEV_OPEN / DEV_CLOSE / DEV_READ / DEV_WRITE /
 * DEV_IOCTL（见 kernel/inc/wsn_bdd.h）。本文件把它们映射到面板上：
 *
 *     ioctl(INIT)            -> lcd_init_cmd()   窗口 + 表面 + PSRAM
 *     ioctl(FB)              -> 帧缓冲地址（位于 PSRAM 中）
 *     ioctl(FLUSH, area)     -> lcd_present()    PSRAM -> 表面，BitBlt
 *     ioctl(PSRAM_ALLOC ...) -> GUI 栈从中取缓冲区的 arena
 *     ioctl(CLOSED)          -> 用户是否关闭了窗口？
 *
 * 所有 Win32 相关代码都在这里；上层的 GUI 栈（third_party/os_port/lvgl）
 * 只看到一个帧缓冲、一次 flush 调用，以及通过 /vbus/touch 传来的输入
 * 事件。输入并不保存在本文件中：窗口过程把每条鼠标/键盘消息转发给
 * bdd/bdd_touch/，那才是 GUI 栈实际打开的设备。滚轮与中键是旋转编码器
 * （表冠），按同样的方式转发给 bdd/bdd_encoder/。
 *
 * 窗口及其消息循环属于 wsnOS：
 *
 *   - INIT 在调用它的 wsnOS 任务中创建窗口，并启动一个专用的消息泵任务
 *     （LCD_PUMP_PRIO），因此不涉及任何原生线程；
 *   - 泵任务执行 PeekMessage/TranslateMessage/DispatchMessage，然后
 *     wsn_sleep()；
 *   - 绘制写入 DIB 区段（RGB565 用 5-6-5 掩码，ARGB8888 用 32-bpp），
 *     再用 BitBlt 贴到窗口上。
 *
 * 标题栏拖动是手工实现的（WM_NCLBUTTONDOWN + SetCapture），而没有使用
 * DefWindowProc 的模态移动循环，后者会阻塞所有 fiber 并冻结 RTOS。
 *
 * PSRAM
 * -----
 * 帧缓冲用宿主机的 malloc() 分配，而不是 wsn_mem_alloc()：它代表面板的
 * 外部 PSRAM，若从 8 MB 的内核堆中取走 4 MB，系统其余部分就什么也剩不下。
 * lcd_present() 中从 PSRAM 到 DIB 的复制模拟了板卡每刷新一个条带所必须
 * 付出的内存搬运开销；bdd_lcd_info() 会报告累计值。
 */

#include "wsn_internal.h"
#include "wsn_platform.h"

#include "bdd_lcd.h"
#include "bdd_touch.h"
#include "bdd_encoder.h"

#if ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )

#include <windows.h>
#include <windowsx.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/*----------------------------------------------------------------------------
 * 配置
 *--------------------------------------------------------------------------*/
#define LCD_PUMP_PRIO       2               /* 高于 lvgl（6）和 sensor（4） */
#define LCD_PUMP_STACK      ( 4u * 1024u )  /* PORT_STACK 元素个数 = 32 KB（实测峰值 ~15.6 KB）*/
#define LCD_PUMP_SLEEP_MS   5u
#define LCD_WND_CLASS       L"wsnOS_LCD_Window"
#define LCD_WND_TITLE       L"wsnOS"
#define LCD_TITLE_CHARS     128
#define LCD_MAX_DIM         4096u
#define LCD_ALIGN           64u              /* PSRAM arena 的粒度 */
#define LCD_MAX_ALLOC_ALIGN 4096u

/*----------------------------------------------------------------------------
 * 状态
 *--------------------------------------------------------------------------*/
static struct
{
    /* 窗口 + 面板表面（即 "LCD 控制器"）。 */
    HWND        hwnd;
    HDC         mem_dc;
    HBITMAP     dib;
    HBITMAP     dib_old;
    WSN_U8     *dib_bits;

    WSN_U32     width;
    WSN_U32     height;
    WSN_U32     stride;

    /* 模拟 PSRAM：帧缓冲位于偏移 0，其上为 bump arena。 */
    WSN_U8     *psram;
    WSN_U32     psram_size;
    WSN_U32     psram_used;

    volatile int closed;
    volatile int running;
    int          class_registered;

    /* 手动标题栏拖动（避免 DefWindowProc 运行模态循环）。 */
    int          dragging;
    POINT        drag_cursor;
    RECT         drag_window;

    /* 刷新统计：从 PSRAM 搬到面板表面的字节数。 */
    WSN_U32     flushes;
    WSN_U32     flush_bytes;
} g_lcd;

static WSN_TASK_TCB lcd_pump_tcb;
static PORT_STACK   lcd_pump_stack[LCD_PUMP_STACK];

static WSN_DRIVER          lcd_drv;
static WSN_DEVICE          lcd_dev;
static WSN_DEV_OPERATION   lcd_ops;

static WSN_BOOL lcd_panel_alive( WSN_VOID )
{
    return ( g_lcd.hwnd != NULL && !g_lcd.closed ) ? WSN_TRUE : WSN_FALSE;
}

/*----------------------------------------------------------------------------
 * 面板表面（GDI）
 *--------------------------------------------------------------------------*/
static void blit_rect( int x, int y, int w, int h )
{
    HDC dc;

    if( g_lcd.hwnd == NULL || g_lcd.mem_dc == NULL || g_lcd.closed ) {
        return;
    }
    dc = GetDC( g_lcd.hwnd );
    if( dc == NULL ) {
        return;
    }
    BitBlt( dc, x, y, w, h, g_lcd.mem_dc, x, y, SRCCOPY );
    ReleaseDC( g_lcd.hwnd, dc );
}

static void release_surface( WSN_VOID )
{
    g_lcd.dib_bits = NULL;
    if( g_lcd.mem_dc != NULL ) {
        if( g_lcd.dib_old != NULL ) {
            SelectObject( g_lcd.mem_dc, g_lcd.dib_old );
            g_lcd.dib_old = NULL;
        }
        DeleteDC( g_lcd.mem_dc );
        g_lcd.mem_dc = NULL;
    }
    if( g_lcd.dib != NULL ) {
        DeleteObject( g_lcd.dib );
        g_lcd.dib = NULL;
    }
}

/* 板卡上 LCD DMA 所做的事：把脏矩形从 PSRAM 移到控制器的表面中，
 * 再把它显示到屏上。 */
static WSN_VOID lcd_present( WSN_U32 x, WSN_U32 y, WSN_U32 w, WSN_U32 h )
{
    WSN_U32 row;

    if( !lcd_panel_alive() || g_lcd.psram == NULL || g_lcd.dib_bits == NULL ) {
        return;
    }
    if( w == 0u || h == 0u || x >= g_lcd.width || y >= g_lcd.height ) {
        return;
    }
    if( x + w > g_lcd.width ) {
        w = g_lcd.width - x;
    }
    if( y + h > g_lcd.height ) {
        h = g_lcd.height - y;
    }

    for( row = 0; row < h; row++ ) {
        const WSN_U8 *src = g_lcd.psram
                            + (size_t)( y + row ) * (size_t)g_lcd.stride
                            + (size_t)x * CONFIG_LCD_BPP;
        WSN_U8       *dst = g_lcd.dib_bits
                            + (size_t)( y + row ) * (size_t)g_lcd.stride
                            + (size_t)x * CONFIG_LCD_BPP;
        memcpy( dst, src, (size_t)w * CONFIG_LCD_BPP );
    }
    blit_rect( (int)x, (int)y, (int)w, (int)h );

    g_lcd.flushes++;
    g_lcd.flush_bytes += w * h * CONFIG_LCD_BPP;
}

/*----------------------------------------------------------------------------
 * 输入转发
 *--------------------------------------------------------------------------*/
static void feed_pointer( WSN_U32 action, int x, int y )
{
    if( !lcd_panel_alive() || g_lcd.width == 0u || g_lcd.height == 0u ) {
        return;
    }
    if( x < 0 ) {
        x = 0;
    }
    if( y < 0 ) {
        y = 0;
    }
    if( (WSN_U32)x >= g_lcd.width ) {
        x = (int)g_lcd.width - 1;
    }
    if( (WSN_U32)y >= g_lcd.height ) {
        y = (int)g_lcd.height - 1;
    }
    bdd_touch_feed_pointer( action, (WSN_S32)x, (WSN_S32)y );
}

/*----------------------------------------------------------------------------
 * 窗口过程（在泵任务中运行）
 *--------------------------------------------------------------------------*/
static LRESULT CALLBACK lcd_wnd_proc( HWND hwnd, UINT msg, WPARAM wparam,
                                      LPARAM lparam )
{
    switch( msg ) {

    case WM_CLOSE:
        DestroyWindow( hwnd );
        return 0;

    case WM_DESTROY:
        /* 在 GDI 对象消失之前停止泵并让表面不可用；GUI 任务只做轮询，
         * 此时并不在 flush 内部（协作式调度）。PSRAM 块会一直存活到
         * dev_close()——GUI 栈的绘制缓冲区可能就位于其中。 */
        g_lcd.closed  = 1;
        g_lcd.running = 0;
        release_surface();
        g_lcd.hwnd = NULL;
        PostQuitMessage( 0 );
        return 0;

    case WM_ERASEBKGND:
        return 1;                       /* DIB blit 会绘制所有内容 */

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint( hwnd, &ps );

        if( g_lcd.mem_dc != NULL ) {
            BitBlt( dc, 0, 0, (int)g_lcd.width, (int)g_lcd.height,
                    g_lcd.mem_dc, 0, 0, SRCCOPY );
        }
        else {
            FillRect( dc, &ps.rcPaint, (HBRUSH)GetStockObject( BLACK_BRUSH ) );
        }
        EndPaint( hwnd, &ps );
        return 0;
    }

    case WM_NCLBUTTONDOWN:
        if( wparam == HTCAPTION ) {
            /* 开始手动拖动，而不是使用会阻塞所有 fiber 的 DefWindowProc
             * 模态移动循环。 */
            g_lcd.dragging = 1;
            GetCursorPos( &g_lcd.drag_cursor );
            GetWindowRect( hwnd, &g_lcd.drag_window );
            SetCapture( hwnd );
            return 0;
        }
        break;

    case WM_MOUSEMOVE:
        if( g_lcd.dragging ) {
            POINT pt;

            GetCursorPos( &pt );
            SetWindowPos( hwnd, NULL,
                          g_lcd.drag_window.left + ( pt.x - g_lcd.drag_cursor.x ),
                          g_lcd.drag_window.top + ( pt.y - g_lcd.drag_cursor.y ),
                          0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE );
            return 0;
        }
        feed_pointer( BDD_TOUCH_MOVE, GET_X_LPARAM( lparam ),
                      GET_Y_LPARAM( lparam ) );
        return 0;

    case WM_LBUTTONDOWN:
        SetFocus( hwnd );
        feed_pointer( BDD_TOUCH_DOWN, GET_X_LPARAM( lparam ),
                      GET_Y_LPARAM( lparam ) );
        return 0;

    case WM_LBUTTONUP:
        if( g_lcd.dragging ) {
            g_lcd.dragging = 0;
            ReleaseCapture();
            return 0;
        }
        feed_pointer( BDD_TOUCH_UP, GET_X_LPARAM( lparam ),
                      GET_Y_LPARAM( lparam ) );
        return 0;

    /* 滚轮 = 旋转编码器（表冠）的转动。Windows 把 WM_MOUSEWHEEL 送到光标
     * 下面的窗口（Win10/11 默认"悬停时滚动非活动窗口"），所以鼠标在面板
     * 上就能转，不需要窗口先拿到焦点；光标在面板外（只是窗口有焦点）时
     * 一律不算 —— "只要鼠标在这个界面上"才是这个应用的编码器。
     *
     * wparam 高 16 位是以 1/120 格为单位的增量，交给驱动累加成整格。 */
    case WM_MOUSEWHEEL:
    {
        /* WM_MOUSEWHEEL 的坐标是**屏幕**坐标（和 WM_MOUSEMOVE 不同），
         * 取消息自己带的那一份，而不是 GetCursorPos()：消息描述的正是
         * 滚动发生的那一点。 */
        POINT pt;

        pt.x = GET_X_LPARAM( lparam );
        pt.y = GET_Y_LPARAM( lparam );
        ScreenToClient( hwnd, &pt );
        if( pt.x >= 0 && pt.y >= 0 &&
            (WSN_U32)pt.x < g_lcd.width && (WSN_U32)pt.y < g_lcd.height ) {
            bdd_encoder_feed_wheel(
                (WSN_S32)GET_WHEEL_DELTA_WPARAM( wparam ) );
        }
        return 0;
    }

    /* 滚轮按下 / 松开 = 编码器的按键（中键）。手的按下时刻就是它按下的
     * 时刻：单击、连击、长按都由 /vbus/encoder 自己归纳。 */
    case WM_MBUTTONDOWN:
        SetFocus( hwnd );
        bdd_encoder_feed_button( 1u );
        return 0;

    case WM_MBUTTONUP:
        bdd_encoder_feed_button( 0u );
        return 0;

    case WM_CAPTURECHANGED:
        g_lcd.dragging = 0;
        break;

    case WM_KEYDOWN:
    case WM_KEYUP:
    {
        WSN_U32 key = 0;
        WSN_U32 pressed = ( msg == WM_KEYDOWN ) ? 1u : 0u;

        switch( wparam ) {
        case VK_UP:     key = BDD_TOUCH_KEY_UP;        break;
        case VK_DOWN:   key = BDD_TOUCH_KEY_DOWN;      break;
        case VK_LEFT:   key = BDD_TOUCH_KEY_LEFT;      break;
        case VK_RIGHT:  key = BDD_TOUCH_KEY_RIGHT;     break;
        case VK_ESCAPE: key = BDD_TOUCH_KEY_ESC;       break;
        case VK_DELETE: key = BDD_TOUCH_KEY_DEL;       break;
        case VK_BACK:   key = BDD_TOUCH_KEY_BACKSPACE; break;
        case VK_RETURN: key = BDD_TOUCH_KEY_ENTER;     break;
        case VK_TAB:
        case VK_NEXT:   key = BDD_TOUCH_KEY_NEXT;      break;
        case VK_PRIOR:  key = BDD_TOUCH_KEY_PREV;      break;
        case VK_HOME:   key = BDD_TOUCH_KEY_HOME;      break;
        case VK_END:    key = BDD_TOUCH_KEY_END;       break;
        default:                                       break;
        }

        /* 可打印字符则通过 WM_CHAR 到达。 */
        if( key != 0u ) {
            bdd_touch_feed_key( key, pressed );
        }
        return 0;
    }

    case WM_CHAR:
    {
        /* WM_CHAR 交付的是 UTF-16 码元；在把 Unicode 码点交给触摸设备之前
         * 先合并代理对。 */
        static WSN_U32 high_surrogate;
        WSN_U32 ch = (WSN_U32)wparam;

        if( ch >= 0xD800u && ch <= 0xDBFFu ) {
            high_surrogate = ch;
            return 0;
        }
        if( ch >= 0xDC00u && ch <= 0xDFFFu ) {
            if( high_surrogate == 0u ) {
                return 0;
            }
            ch = 0x10000u + ( ( high_surrogate - 0xD800u ) << 10 )
                 + ( ch - 0xDC00u );
            high_surrogate = 0;
        }
        else {
            high_surrogate = 0;
        }

        if( ch >= 0x20u && ch != 0x7Fu ) {
            bdd_touch_feed_text( ch );
        }
        return 0;
    }

    default:
        break;
    }
    return DefWindowProcW( hwnd, msg, wparam, lparam );
}

/*----------------------------------------------------------------------------
 * 消息泵任务
 *--------------------------------------------------------------------------*/
static WSN_VOID lcd_pump_task( WSN_VOID )
{
    MSG msg;

    while( g_lcd.running ) {
        while( PeekMessageW( &msg, NULL, 0, 0, PM_REMOVE ) ) {
            if( msg.message == WM_QUIT ) {
                g_lcd.running = 0;
                break;
            }
            TranslateMessage( &msg );
            DispatchMessageW( &msg );
        }

        /* 让出给调度器；这是该任务唯一的阻塞点，因此输入/绘制延迟
         * 受 LCD_PUMP_SLEEP_MS 限制。 */
        wsn_sleep( MSEC2TICKS( LCD_PUMP_SLEEP_MS ) );
    }

    while( 1 ) {
        wsn_sleep( SEC2TICKS( 1 ) );
    }
}

/*----------------------------------------------------------------------------
 * PSRAM
 *--------------------------------------------------------------------------*/
static WSN_U32 psram_fb_bytes( WSN_VOID )
{
    return ( g_lcd.stride * g_lcd.height + LCD_ALIGN - 1u )
           & ~( LCD_ALIGN - 1u );
}

static WSN_VOID psram_release( WSN_VOID )
{
    if( g_lcd.psram != NULL ) {
        free( g_lcd.psram );
        g_lcd.psram = NULL;
    }
    g_lcd.psram_size = 0;
    g_lcd.psram_used = 0;
}

/*----------------------------------------------------------------------------
 * INIT
 *--------------------------------------------------------------------------*/
static WSN_U32 lcd_init_cmd( const bdd_lcd_cfg_t *cfg )
{
    WNDCLASSEXW wc;
    RECT rc;
    struct {
        BITMAPINFOHEADER hdr;
        DWORD            masks[3];
    } bmi;
    HINSTANCE hinst;
    DWORD style;
    int32_t win_w, win_h;
    wchar_t wtitle[LCD_TITLE_CHARS];
    const char *title;
    WSN_U32 psram_size;

    if( g_lcd.hwnd != NULL ) {
        return 0;                       /* 已初始化 */
    }
    if( cfg == NULL || cfg->width == 0u || cfg->height == 0u ||
        cfg->width > LCD_MAX_DIM || cfg->height > LCD_MAX_DIM ) {
        wsn_printf( "[lcd] invalid panel size\r\n" );
        return WSN_ERR_PARAM;
    }

    psram_size = cfg->psram_bytes ? cfg->psram_bytes : BDD_LCD_DEF_PSRAM;

    g_lcd.width  = cfg->width;
    g_lcd.height = cfg->height;
    g_lcd.stride = ( cfg->width * CONFIG_LCD_BPP + 3u ) & ~3u;
    g_lcd.flushes = 0;
    g_lcd.flush_bytes = 0;

    /* 面板的外部内存：帧缓冲在前，arena 在其上。 */
    if( psram_fb_bytes() >= psram_size ) {
        wsn_printf( "[lcd] PSRAM too small: %u KB for a %ux%u frame buffer\r\n",
                    (unsigned)( psram_size / 1024u ),
                    (unsigned)cfg->width, (unsigned)cfg->height );
        return WSN_ERR_MEM_SIZE;
    }
    g_lcd.psram = (WSN_U8 *)malloc( psram_size );
    if( g_lcd.psram == NULL ) {
        wsn_printf( "[lcd] out of host memory for %u KB of PSRAM\r\n",
                    (unsigned)( psram_size / 1024u ) );
        return WSN_ERR_MEM_SIZE;
    }
    g_lcd.psram_size = psram_size;
    g_lcd.psram_used = psram_fb_bytes();
    memset( g_lcd.psram, 0, (size_t)psram_size );

    hinst = GetModuleHandleW( NULL );

    /* 在高 DPI 显示器上保持 1:1 像素，与 DIB 尺寸一致。 */
    SetProcessDPIAware();

    if( !g_lcd.class_registered ) {
        memset( &wc, 0, sizeof( wc ) );
        wc.cbSize        = sizeof( wc );
        wc.style         = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc   = lcd_wnd_proc;
        wc.hInstance     = hinst;
        wc.hCursor       = LoadCursor( NULL, IDC_ARROW );
        wc.hbrBackground = NULL;        /* WM_PAINT 会绘制所有内容 */
        wc.lpszClassName = LCD_WND_CLASS;
        if( RegisterClassExW( &wc ) == 0 ) {
            goto fail;
        }
        g_lcd.class_registered = 1;
    }

    title = cfg->title;
    if( title == NULL ) {
        title = "wsnOS";
    }
    if( MultiByteToWideChar( CP_UTF8, 0, title, -1, wtitle, LCD_TITLE_CHARS ) == 0 ) {
        wcscpy( wtitle, LCD_WND_TITLE );
    }

    /* 固定客户区：无调整边框，无最大化按钮。 */
    style = WS_OVERLAPPEDWINDOW & ~( WS_THICKFRAME | WS_MAXIMIZEBOX );
    rc.left = 0;
    rc.top = 0;
    rc.right = (LONG)g_lcd.width;
    rc.bottom = (LONG)g_lcd.height;
    AdjustWindowRectEx( &rc, style, FALSE, 0 );
    win_w = rc.right - rc.left;
    win_h = rc.bottom - rc.top;

    g_lcd.closed = 0;

    g_lcd.hwnd = CreateWindowExW( 0, LCD_WND_CLASS, wtitle, style,
                                  CW_USEDEFAULT, CW_USEDEFAULT, win_w, win_h,
                                  NULL, NULL, hinst, NULL );
    if( g_lcd.hwnd == NULL ) {
        goto fail;
    }

    /* 自顶向下 DIB，格式与帧缓冲一致：RGB565 用 BI_BITFIELDS 的
     * 5-6-5 掩码，ARGB8888 用 32-bpp BI_RGB。 */
    memset( &bmi, 0, sizeof( bmi ) );
    bmi.hdr.biSize        = sizeof( BITMAPINFOHEADER );
    bmi.hdr.biWidth       = (LONG)g_lcd.width;
    bmi.hdr.biHeight      = -(LONG)g_lcd.height;
    bmi.hdr.biPlanes      = 1;
    bmi.hdr.biBitCount    = (WORD)CONFIG_LCD_COLOR_DEPTH;
    bmi.hdr.biSizeImage   = g_lcd.stride * g_lcd.height;
    if( CONFIG_LCD_COLOR_DEPTH == 16 ) {
        bmi.hdr.biCompression = BI_BITFIELDS;
        bmi.masks[0] = 0xF800u;     /* R: bits 15..11 */
        bmi.masks[1] = 0x07E0u;     /* G: bits 10..5  */
        bmi.masks[2] = 0x001Fu;     /* B: bits 4..0   */
    } else {
        bmi.hdr.biCompression = BI_RGB;
    }

    {
        void *bits = NULL;

        g_lcd.dib = CreateDIBSection( NULL, (BITMAPINFO *)&bmi,
                                      DIB_RGB_COLORS, &bits, NULL, 0 );
        g_lcd.dib_bits = (WSN_U8 *)bits;
    }
    g_lcd.mem_dc = CreateCompatibleDC( NULL );
    if( g_lcd.dib == NULL || g_lcd.mem_dc == NULL || g_lcd.dib_bits == NULL ) {
        goto fail;
    }
    g_lcd.dib_old = (HBITMAP)SelectObject( g_lcd.mem_dc, g_lcd.dib );
    memset( g_lcd.dib_bits, 0, (size_t)g_lcd.stride * g_lcd.height );

    g_lcd.dragging = 0;
    g_lcd.running  = 1;

    ShowWindow( g_lcd.hwnd, SW_SHOW );
    UpdateWindow( g_lcd.hwnd );
    lcd_present( 0, 0, g_lcd.width, g_lcd.height );

    /* 从这里开始，窗口消息循环是一个 wsnOS 任务。 */
    if( wsn_task_create( &lcd_pump_tcb, (WSN_U8 *)"lcd_pump",
                         lcd_pump_task, LCD_PUMP_PRIO,
                         lcd_pump_stack, LCD_PUMP_STACK, WSN_NULL ) != WSN_ERR_NON ) {
        goto fail;
    }

    wsn_printf( "[lcd] %ux%u %s panel (stride %u), emulated PSRAM %u KB "
                "(frame buffer %u KB at +0x0, %u KB free for the GUI)\r\n",
                (unsigned)g_lcd.width, (unsigned)g_lcd.height,
                (CONFIG_LCD_COLOR_DEPTH == 16) ? "RGB565" : "ARGB8888",
                (unsigned)g_lcd.stride,
                (unsigned)( psram_size / 1024u ),
                (unsigned)( psram_fb_bytes() / 1024u ),
                (unsigned)( ( psram_size - psram_fb_bytes() ) / 1024u ) );
    return 0;

fail:
    g_lcd.running = 0;
    g_lcd.closed  = 1;
    release_surface();
    if( g_lcd.hwnd != NULL ) {
        DestroyWindow( g_lcd.hwnd );
        g_lcd.hwnd = NULL;
    }
    psram_release();
    g_lcd.width  = 0;
    g_lcd.height = 0;
    g_lcd.stride = 0;
    wsn_printf( "[lcd] panel init failed\r\n" );
    return WSN_ERR_DEV_OPEN;
}

/*----------------------------------------------------------------------------
 * BDD 设备操作
 *--------------------------------------------------------------------------*/
static WSN_U32 lcd_open( pWSN_DEVICE dev )
{
    (void)dev;

    /* 面板仅在 INIT 之后才存在；在此之前它被视为已关闭。 */
    g_lcd.closed = ( g_lcd.hwnd == NULL ) ? 1 : 0;
    return 0;
}

static WSN_U32 lcd_close( pWSN_DEVICE dev )
{
    (void)dev;

    if( g_lcd.hwnd != NULL ) {
        DestroyWindow( g_lcd.hwnd );    /* WM_DESTROY：置标志 + 释放 GDI */
        g_lcd.hwnd = NULL;
    }
    release_surface();

    /* 已经无人能再绘制：GUI 栈在关闭设备之前就已用完帧缓冲（进程通常
     * 直接退出）。 */
    psram_release();

    g_lcd.closed  = 1;
    g_lcd.running = 0;
    g_lcd.width   = 0;
    g_lcd.height  = 0;
    g_lcd.stride  = 0;
    return 0;
}

static WSN_U32 lcd_ioctl( pWSN_DEVICE dev, WSN_U32 cmd, WSN_VOID *arg )
{
    (void)dev;

    switch( cmd ) {

    case BDD_LCD_IOCTL_INIT:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        return lcd_init_cmd( (const bdd_lcd_cfg_t *)arg );

    case BDD_LCD_IOCTL_INFO:
    {
        bdd_lcd_info_t *info;

        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        info = (bdd_lcd_info_t *)arg;
        memset( info, 0, sizeof( *info ) );
        info->width          = g_lcd.width;
        info->height         = g_lcd.height;
        info->stride         = g_lcd.stride;
        info->bits_per_pixel = (WSN_U32)CONFIG_LCD_COLOR_DEPTH;
        info->fb_offset      = 0u;
        info->fb_bytes       = ( g_lcd.psram != NULL ) ? psram_fb_bytes() : 0u;
        info->psram_total    = g_lcd.psram_size;
        info->flushes        = g_lcd.flushes;
        info->flush_bytes    = g_lcd.flush_bytes;
        return 0;
    }

    case BDD_LCD_IOCTL_FB:
    {
        bdd_lcd_fb_t *fb;

        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        fb = (bdd_lcd_fb_t *)arg;
        memset( fb, 0, sizeof( *fb ) );
        if( lcd_panel_alive() && g_lcd.psram != NULL ) {
            fb->addr   = (WSN_ADDR)g_lcd.psram;   /* PSRAM 偏移 0 */
            fb->stride = g_lcd.stride;
            fb->width  = g_lcd.width;
            fb->height = g_lcd.height;
        }
        return 0;
    }

    case BDD_LCD_IOCTL_FLUSH:
    {
        const bdd_lcd_area_t *area;

        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        area = (const bdd_lcd_area_t *)arg;
        lcd_present( area->x, area->y, area->w, area->h );
        return 0;
    }

    case BDD_LCD_IOCTL_PSRAM:
    {
        bdd_lcd_psram_t *psram;

        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        psram = (bdd_lcd_psram_t *)arg;
        memset( psram, 0, sizeof( *psram ) );
        psram->total   = g_lcd.psram_size;
        psram->used    = g_lcd.psram_used;
        psram->free    = g_lcd.psram_size - g_lcd.psram_used;
        psram->largest = psram->free;   /* bump 分配器：一整段连续空间 */
        return 0;
    }

    case BDD_LCD_IOCTL_PSRAM_ALLOC:
    {
        bdd_lcd_alloc_t *alloc;
        WSN_U32 align, start, size;

        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        alloc = (bdd_lcd_alloc_t *)arg;
        alloc->addr   = 0;
        alloc->offset = 0u;

        if( g_lcd.psram == NULL || alloc->size == 0u ) {
            return 0;
        }
        align = alloc->align ? alloc->align : LCD_ALIGN;
        if( ( align & ( align - 1u ) ) != 0u || align > LCD_MAX_ALLOC_ALIGN ) {
            wsn_printf( "[lcd] bad PSRAM alignment %u\r\n", (unsigned)align );
            return 0;
        }

        start = ( g_lcd.psram_used + align - 1u ) & ~( align - 1u );
        size  = ( alloc->size + align - 1u ) & ~( align - 1u );
        if( start > g_lcd.psram_size || size > g_lcd.psram_size - start ) {
            wsn_printf( "[lcd] PSRAM full: %u bytes wanted, %u free\r\n",
                        (unsigned)alloc->size,
                        (unsigned)( g_lcd.psram_size - g_lcd.psram_used ) );
            return 0;                   /* 调用方回退 */
        }

        g_lcd.psram_used = start + size;
        alloc->offset = start;
        alloc->addr   = (WSN_ADDR)( g_lcd.psram + start );
        return 0;
    }

    case BDD_LCD_IOCTL_PSRAM_RESET:
        if( g_lcd.psram != NULL ) {
            g_lcd.psram_used = psram_fb_bytes();
        }
        return 0;

    case BDD_LCD_IOCTL_CLOSED:
        if( arg == WSN_NULL ) {
            return WSN_ERR_NULL_PTR;
        }
        *(WSN_U32 *)arg = lcd_panel_alive() ? 0u : 1u;
        return 0;

    case BDD_LCD_IOCTL_REQUEST_CLOSE:
        if( g_lcd.hwnd != NULL ) {
            PostMessageW( g_lcd.hwnd, WM_CLOSE, 0, 0 );
        }
        return 0;

    default:
        return WSN_ERR_PARAM;
    }
}

/*----------------------------------------------------------------------------
 * 驱动
 *--------------------------------------------------------------------------*/
static WSN_U32 lcd_install( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;
    wsn_printf( "[lcd] Win32 LCD panel installed on the virtual bus\r\n" );
    return 0;
}

static WSN_U32 lcd_uninstall( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;

    (void)lcd_close( WSN_NULL );
    return 0;
}

WSN_VOID bdd_lcd_register( WSN_VOID )
{
    memset( &g_lcd, 0, sizeof( g_lcd ) );
    g_lcd.closed = 1;                   /* INIT 之前没有面板 */

    wsn_drv_init( &lcd_drv, TYPE_ONLY_ONCE, lcd_install, lcd_uninstall,
                  (WSN_U8 *)BDD_LCD_NAME );
    wsn_drv_register( &lcd_drv, (WSN_U8 *)"/vbus" );

    wsn_dev_init( &lcd_dev, (WSN_U8 *)BDD_LCD_NAME, ~0, WSN_NULL );
    wsn_ops_init( &lcd_ops, lcd_open, lcd_close, WSN_NULL, WSN_NULL, lcd_ioctl );
    wsn_dev_register( &lcd_dev, &lcd_ops, (WSN_U8 *)"/vbus" );
}

/*----------------------------------------------------------------------------
 * 封装（dev_open()/dev_ioctl() 的薄糖）
 *--------------------------------------------------------------------------*/
WSN_ERR_NO bdd_lcd_open( DEV_OPEN_ID *fid )
{
    return dev_open( (WSN_U8 *)BDD_LCD_PATH, O_RDWR, fid );
}

WSN_ERR_NO bdd_lcd_close( DEV_OPEN_ID fid )
{
    return dev_close( fid );
}

WSN_ERR_NO bdd_lcd_init( DEV_OPEN_ID fid, WSN_U32 width, WSN_U32 height,
                         WSN_U32 psram_bytes, const char *title )
{
    bdd_lcd_cfg_t cfg;

    cfg.width       = width;
    cfg.height      = height;
    cfg.psram_bytes = psram_bytes;
    cfg.title       = title;
    return dev_ioctl( fid, BDD_LCD_IOCTL_INIT, &cfg );
}

WSN_ERR_NO bdd_lcd_info( DEV_OPEN_ID fid, bdd_lcd_info_t *info )
{
    if( info == WSN_NULL ) {
        return WSN_ERR_NULL_PTR;
    }
    return dev_ioctl( fid, BDD_LCD_IOCTL_INFO, info );
}

WSN_ERR_NO bdd_lcd_fb( DEV_OPEN_ID fid, bdd_lcd_fb_t *fb )
{
    if( fb == WSN_NULL ) {
        return WSN_ERR_NULL_PTR;
    }
    return dev_ioctl( fid, BDD_LCD_IOCTL_FB, fb );
}

WSN_ERR_NO bdd_lcd_flush( DEV_OPEN_ID fid, WSN_U32 x, WSN_U32 y, WSN_U32 w,
                          WSN_U32 h )
{
    bdd_lcd_area_t area;

    area.x = x;
    area.y = y;
    area.w = w;
    area.h = h;
    return dev_ioctl( fid, BDD_LCD_IOCTL_FLUSH, &area );
}

WSN_ERR_NO bdd_lcd_psram( DEV_OPEN_ID fid, bdd_lcd_psram_t *psram )
{
    if( psram == WSN_NULL ) {
        return WSN_ERR_NULL_PTR;
    }
    return dev_ioctl( fid, BDD_LCD_IOCTL_PSRAM, psram );
}

WSN_ERR_NO bdd_lcd_psram_alloc( DEV_OPEN_ID fid, WSN_U32 size, WSN_U32 align,
                                bdd_lcd_alloc_t *out )
{
    if( out == WSN_NULL ) {
        return WSN_ERR_NULL_PTR;
    }
    out->size  = size;
    out->align = align;
    out->offset = 0u;
    out->addr   = 0;
    return dev_ioctl( fid, BDD_LCD_IOCTL_PSRAM_ALLOC, out );
}

WSN_ERR_NO bdd_lcd_psram_reset( DEV_OPEN_ID fid )
{
    return dev_ioctl( fid, BDD_LCD_IOCTL_PSRAM_RESET, WSN_NULL );
}

WSN_ERR_NO bdd_lcd_request_close( DEV_OPEN_ID fid )
{
    return dev_ioctl( fid, BDD_LCD_IOCTL_REQUEST_CLOSE, WSN_NULL );
}

WSN_U32 bdd_lcd_closed( DEV_OPEN_ID fid )
{
    WSN_U32 closed = 1u;

    (void)dev_ioctl( fid, BDD_LCD_IOCTL_CLOSED, &closed );
    return closed;
}

#else  /* 非 Windows 模拟器 */

/* 让 bdd_init_table.h 中的 extern 在 Linux/MCU 构建中仍可解析；该设备
 * 在那里尚不存在（板卡会在其 LCD 控制器上实现同样的操作）。 */
WSN_VOID bdd_lcd_register( WSN_VOID )
{
}

WSN_ERR_NO bdd_lcd_open( DEV_OPEN_ID *fid )
{
    if( fid != WSN_NULL ) {
        *fid = DEV_OPEN_ID_INVALID;
    }
    return WSN_ERR_DEV_OPEN;
}

WSN_ERR_NO bdd_lcd_close( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_lcd_init( DEV_OPEN_ID fid, WSN_U32 width, WSN_U32 height,
                         WSN_U32 psram_bytes, const char *title )
{
    (void)fid; (void)width; (void)height; (void)psram_bytes; (void)title;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_lcd_info( DEV_OPEN_ID fid, bdd_lcd_info_t *info )
{
    (void)fid;
    if( info != WSN_NULL ) {
        memset( info, 0, sizeof( *info ) );
    }
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_lcd_fb( DEV_OPEN_ID fid, bdd_lcd_fb_t *fb )
{
    (void)fid;
    if( fb != WSN_NULL ) {
        memset( fb, 0, sizeof( *fb ) );
    }
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_lcd_flush( DEV_OPEN_ID fid, WSN_U32 x, WSN_U32 y, WSN_U32 w,
                          WSN_U32 h )
{
    (void)fid; (void)x; (void)y; (void)w; (void)h;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_lcd_psram( DEV_OPEN_ID fid, bdd_lcd_psram_t *psram )
{
    (void)fid;
    if( psram != WSN_NULL ) {
        memset( psram, 0, sizeof( *psram ) );
    }
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_lcd_psram_alloc( DEV_OPEN_ID fid, WSN_U32 size, WSN_U32 align,
                                bdd_lcd_alloc_t *out )
{
    (void)fid; (void)size; (void)align;
    if( out != WSN_NULL ) {
        out->addr = 0;
        out->offset = 0u;
    }
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_lcd_psram_reset( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_lcd_request_close( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_U32 bdd_lcd_closed( DEV_OPEN_ID fid )
{
    (void)fid;
    return 1u;
}

#endif /* GCC_EMULATE && WSN_PLATFORM_WINDOWS */
