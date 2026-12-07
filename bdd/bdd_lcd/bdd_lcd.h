/**
 * @file bdd_lcd.h
 * wsnOS BDD 总线上的 LCD 面板：位于 PSRAM 中的帧缓冲、到面板表面的刷新
 * 通路，以及 GUI 栈存放自身缓冲区的内存。
 *
 * 所有板卡都使用同一套“硬件”契约：GUI 栈通过设备在虚拟总线上的路径来
 * 识别它，并通过 dev_open()/dev_ioctl()/dev_close() 与之通信。这些调用
 * 背后的面板是一块带外部 PSRAM 帧缓冲的 LCD 控制器（SPI/8080/RGB/MIPI），
 * 调用方保持不变。具体是哪种控制器只取决于被编译进来的实现文件
 * bdd_lcd_<platform>.c。
 *
 *   设备路径    "/vbus/lcd"            （总线：/vbus，名称：lcd）
 *   驱动名称    "lcd"                  （必须与设备名称完全相等）
 *   打开模式    O_RDWR                 （独占，与所有 BDD 设备一样）
 *
 * PSRAM
 * -----
 * 帧缓冲并不位于内核堆中：它位于设备初始化时分配的一块模拟 PSRAM 区域里。
 * 这正是手表级板卡上面板内存的样子，也使得 GUI 栈可以把自身的缓冲区
 * （LVGL 绘制缓冲、画布等）放在同一块内存中，而不必挤在容量紧张的内核堆里：
 *
 *     +-----------------------------------------+ 0
 *     | 帧缓冲 stride*height 字节               |
 *     |   （RGB565 2 字节/像素，ARGB8888 4 字节）|
 *     +-----------------------------------------+ fb_bytes（64 字节对齐）
 *     | 由 PSRAM_ALLOC 分配的 arena             |
 *     +-----------------------------------------+ psram_used
 *     | 空闲                                    |
 *     +-----------------------------------------+ psram_size
 *
 * 由于帧缓冲位于 PSRAM 中，FLUSH 必须把每个脏矩形从 PSRAM 复制到面板表面
 * （然后才能 blit），这正是真实板卡上的数据搬运过程——复制开销也是模拟的
 * 一部分，因此在 SPI 面板上刷新大片区域的布局，其行为就与真实情况一致。
 * bdd_lcd_info() 会报告字节数。
 *
 * 该 arena 是 bump 分配器：PSRAM_ALLOC 从不复用空洞，PSRAM_RESET 一次性
 * 释放帧缓冲之上的所有空间。这对 LVGL 所需的一两个缓冲区已经足够，也能
 * 让驱动保持精简。
 *
 * 像素格式由 CONFIG_LCD_COLOR_DEPTH 决定（默认 16）：
 *   16 = RGB565：每像素 2 字节，低字节在前（LVGL 的 RGB565 原生字节序）；
 *   32 = ARGB8888：内存中为 0xAARRGGBB，按字节存放为 B,G,R,A。
 * 行序自上而下；stride 至少为 width * 每像素字节数，并按 4 字节对齐
 * （DIB 行对齐），可能包含行尾填充。帧缓冲大小按 stride * height 计算。
 *
 * 任务说明：INIT 必须从 wsnOS 任务中调用。随后设备会创建窗口并启动自己的
 * 消息泵任务（`lcd_pump`）；其余所有调用都不阻塞，可从任意任务调用。
 * 关闭窗口会置位关闭标志（CLOSED ioctl）并释放面板表面；PSRAM 块会一直
 * 存活到 dev_close()，这样落后一帧的 GUI 栈就不会碰到已释放的内存。
 *
 * 在带面板的目标平台上该设备存在：bdd_lcd_register() 把本头文件的 API
 * 绑定到该板卡的驱动上，在没有面板的平台上则为空操作，从而让
 * bdd_init_table.h 在任何平台上都能编译。
 */

#ifndef BDD_LCD_H_
#define BDD_LCD_H_

/* wsn_bdd.h 建立在基础类型之上，但自身并不包含这些类型。 */
#include "wsn_type.h"
#include "wsn_bdd.h"

/** 设备注册所用的路径。 */
#define BDD_LCD_PATH            "/vbus/lcd"

/** 设备 / 驱动名称（总线按名称完全相等进行绑定）。 */
#define BDD_LCD_NAME            "lcd"

/** 以 psram_bytes == 0 调用 INIT 时使用的 PSRAM 大小。 */
#define BDD_LCD_DEF_PSRAM       ( 4u * 1024u * 1024u )

/* ioctl 命令。其取值仅属于本驱动私有。 */
#define BDD_LCD_IOCTL_INIT          0x0001u  /**< bdd_lcd_cfg_t *   打开面板     */
#define BDD_LCD_IOCTL_INFO          0x0002u  /**< bdd_lcd_info_t *               */
#define BDD_LCD_IOCTL_FB            0x0003u  /**< bdd_lcd_fb_t *    帧缓冲       */
#define BDD_LCD_IOCTL_FLUSH         0x0004u  /**< bdd_lcd_area_t *  PSRAM -> 面板 */
#define BDD_LCD_IOCTL_PSRAM         0x0005u  /**< bdd_lcd_psram_t * 使用情况     */
#define BDD_LCD_IOCTL_PSRAM_ALLOC   0x0006u  /**< bdd_lcd_alloc_t * 见上文       */
#define BDD_LCD_IOCTL_PSRAM_RESET   0x0007u  /**< NULL              释放 arena   */
#define BDD_LCD_IOCTL_CLOSED        0x0008u  /**< WSN_U32 * 1 = 窗口已关闭       */
#define BDD_LCD_IOCTL_REQUEST_CLOSE 0x0009u  /**< NULL              关闭窗口     */

/** BDD_LCD_IOCTL_INIT 的参数。 */
typedef struct bdd_lcd_cfg_s
{
    WSN_U32     width;          /**< 面板宽度（像素），1 .. 4096             */
    WSN_U32     height;         /**< 面板高度（像素），1 .. 4096             */
    WSN_U32     psram_bytes;    /**< 0 = BDD_LCD_DEF_PSRAM                   */
    const char *title;          /**< 窗口标题（UTF-8），NULL = 默认          */
} bdd_lcd_cfg_t;

/** BDD_LCD_IOCTL_INFO 的参数。 */
typedef struct bdd_lcd_info_s
{
    WSN_U32 width;              /**< 面板宽度（像素）                        */
    WSN_U32 height;             /**< 面板高度（像素）                        */
    WSN_U32 stride;             /**< 每行字节数（>= width*BPP，4 字节对齐）  */
    WSN_U32 bits_per_pixel;     /**< 16（RGB565）或 32（ARGB8888）           */
    WSN_U32 fb_offset;          /**< 帧缓冲在 PSRAM 中的字节偏移             */
    WSN_U32 fb_bytes;           /**< 为帧缓冲预留的字节数                    */
    WSN_U32 psram_total;        /**< 模拟 PSRAM 的字节数                     */
    WSN_U32 flushes;            /**< 到达面板的 FLUSH 调用次数               */
    WSN_U32 flush_bytes;        /**< 累计从 PSRAM 复制到面板的字节数         */
} bdd_lcd_info_t;

/** BDD_LCD_IOCTL_FB 的参数：往哪里绘制。 */
typedef struct bdd_lcd_fb_s
{
    WSN_ADDR addr;              /**< 帧缓冲地址，关闭后为 0                  */
    WSN_U32  stride;            /**< 每行字节数（含行尾对齐填充）            */
    WSN_U32  width;
    WSN_U32  height;
} bdd_lcd_fb_t;

/** BDD_LCD_IOCTL_FLUSH 的参数：以面板像素表示的脏矩形。 */
typedef struct bdd_lcd_area_s
{
    WSN_U32 x;
    WSN_U32 y;
    WSN_U32 w;
    WSN_U32 h;
} bdd_lcd_area_t;

/** BDD_LCD_IOCTL_PSRAM 的参数。 */
typedef struct bdd_lcd_psram_s
{
    WSN_U32 total;              /**< 模拟 PSRAM 的字节数                     */
    WSN_U32 used;               /**< 帧缓冲 + arena 分配所占字节数           */
    WSN_U32 free;               /**< total - used                            */
    WSN_U32 largest;            /**< PSRAM_ALLOC 能返回的最大块大小          */
} bdd_lcd_psram_t;

/** BDD_LCD_IOCTL_PSRAM_ALLOC 的参数。
 *
 *  调用前填入 .size 和 .align。成功时 .addr 为该块的地址，.offset 为它距
 *  PSRAM 起点的距离；若 arena 无法容纳，.addr 为 0，但调用仍然成功，以便
 *  调用方回退到自己的内部内存。.align 为 0 表示 64 字节，否则必须是 2 的
 *  幂，最大 4096。 */
typedef struct bdd_lcd_alloc_s
{
    WSN_U32  size;              /**< 输入：所需字节数                        */
    WSN_U32  align;             /**< 输入：对齐，0 = 64                      */
    WSN_U32  offset;            /**< 输出：距 PSRAM 起点的字节数             */
    WSN_ADDR addr;              /**< 输出：该块的宿主地址，0 = 无             */
} bdd_lcd_alloc_t;

/** 在虚拟总线上注册驱动 + 设备。
 *
 *  启动时由 port_bdd_init() 调用；此后 GUI 栈只需要路径即可。
 *  只能安全地调用一次。 */
extern WSN_VOID bdd_lcd_register( WSN_VOID );

/* dev_open()/dev_ioctl()/dev_close() 的薄封装。 */
extern WSN_ERR_NO bdd_lcd_open( DEV_OPEN_ID *fid );
extern WSN_ERR_NO bdd_lcd_close( DEV_OPEN_ID fid );

/** 打开面板（窗口 + 帧缓冲 + 消息泵）。
 *
 *  必须从 wsnOS 任务中调用。第二次调用为空操作。 */
extern WSN_ERR_NO bdd_lcd_init( DEV_OPEN_ID fid, WSN_U32 width, WSN_U32 height,
                                WSN_U32 psram_bytes, const char *title );

/** 面板尺寸、stride、PSRAM 布局及刷新统计。 */
extern WSN_ERR_NO bdd_lcd_info( DEV_OPEN_ID fid, bdd_lcd_info_t *info );

/** 帧缓冲地址；窗口关闭后 .addr 为 0。 */
extern WSN_ERR_NO bdd_lcd_fb( DEV_OPEN_ID fid, bdd_lcd_fb_t *fb );

/** 呈现一个脏矩形：PSRAM -> 面板表面，然后 blit。 */
extern WSN_ERR_NO bdd_lcd_flush( DEV_OPEN_ID fid, WSN_U32 x, WSN_U32 y,
                                 WSN_U32 w, WSN_U32 h );

/** PSRAM 使用情况。 */
extern WSN_ERR_NO bdd_lcd_psram( DEV_OPEN_ID fid, bdd_lcd_psram_t *psram );

/** 从 PSRAM arena 中分配（见 bdd_lcd_alloc_t）。 */
extern WSN_ERR_NO bdd_lcd_psram_alloc( DEV_OPEN_ID fid, WSN_U32 size,
                                       WSN_U32 align, bdd_lcd_alloc_t *out );

/** 释放 arena 中的所有分配（帧缓冲保留）。 */
extern WSN_ERR_NO bdd_lcd_psram_reset( DEV_OPEN_ID fid );

/** 请求关闭面板窗口（相当于点击标题栏的 X）。 */
extern WSN_ERR_NO bdd_lcd_request_close( DEV_OPEN_ID fid );

/** 窗口消失后（或 INIT 打开它之前）返回非零值。 */
extern WSN_U32    bdd_lcd_closed( DEV_OPEN_ID fid );

#endif /* BDD_LCD_H_ */
