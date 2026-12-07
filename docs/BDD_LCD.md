# BDD 屏幕与触摸设备（Windows 模拟）

把 PC 的窗口当成手表上的 **LCD + 触摸屏**：屏幕是 `/vbus/lcd`，触摸是
`/vbus/touch`，**设备从 BDD 总线进来，LVGL 端口只调 `bdd_lcd_*()` /
`bdd_touch_*()`**。GUI 上层（`third_party/os_port/lvgl/`）里没有
`<windows.h>`、没有 GDI，换一块板子只要换掉这两个驱动文件。

```
              app/test/lvgl_demo.c  ·  app/watch/  ·  JS 小程序
                              │
              third_party/os_port/lvgl/lv_port_display.c
                 │  bdd_lcd_open/init/fb/flush      bdd_touch_read
                 ▼                                   ▼
        kernel/src/wsn_bdd.c（总线 / 绑定 / 打开计数 / ioctl 分发）
                 │                                   │
   bdd/bdd_lcd/*.c             bdd/bdd_touch/*.c
     │  窗口 + DIB + 消息泵任务           ▲  指针/键盘事件环形队列
     │  BitBlt、模拟 PSRAM               │  bdd_touch_feed_*()
     └───────── WndProc ─────────────────┘
                    Win32 user32 / gdi32
```

窗口消息泵是 wsnOS 任务（`lcd_pump`），消息处理（`WndProc`）只做两件事：
把输入喂给触摸设备，需要重画时 blit。**整个 GUI 链路没有原生线程。**

## 1. 文件

| 文件 | 作用 |
|---|---|
| [bdd/bdd_lcd/bdd_lcd.h](../bdd/bdd_lcd/bdd_lcd.h) | 设备路径、ioctl 命令、结构体、`bdd_lcd_*()` 封装 |
| [bdd/bdd_lcd/bdd_lcd_win32.c](../bdd/bdd_lcd/bdd_lcd_win32.c) | 窗口 + DIB + 消息泵 + 模拟 PSRAM + flush |
| [bdd/bdd_touch/bdd_touch.h](../bdd/bdd_touch/bdd_touch.h) | `/vbus/touch` 的事件结构、`bdd_touch_*()`、喂数据接口 |
| [bdd/bdd_touch/bdd_touch_win32.c](../bdd/bdd_touch/bdd_touch_win32.c) | 输入环形队列 + open/close/read/ioctl |
| [bdd/bdd_encoder/bdd_encoder.h](../bdd/bdd_encoder/bdd_encoder.h) | `/vbus/encoder`（表冠）的事件结构、`bdd_encoder_*()`、喂数据接口 |
| [bdd/bdd_encoder/bdd_encoder_win32.c](../bdd/bdd_encoder/bdd_encoder_win32.c) | 原始样本环 + 单击 / 连击 / 长按归纳 |
| [bdd/bdd_init_table.h](../bdd/bdd_init_table.h) | 三个 `*_register()` 的声明 |
| [port/wsn_port.c](../port/wsn_port.c) | `port_bdd_init()` 里注册到总线（仅 Windows 模拟器） |
| [third_party/os_port/lvgl/lv_port_display.c](../third_party/os_port/lvgl/lv_port_display.c) | 唯一的使用者：帧缓冲、flush、indev 回调、PSRAM 绘制缓冲 |
| [app/watch/watch.c](../app/watch/watch.c) | 通过 `sys_framework_config_t` 把 466×466 与窗口标题交给 `sys_framework_run()`，后者调 `lv_port_set_resolution()` / `lv_port_set_title()` |

## 2. 设备模型

| 项 | `/vbus/lcd` | `/vbus/touch` |
|---|---|---|
| 设备名 / 驱动名 | `"lcd"` | `"touch"` |
| 设备 id | `~0` | `~0` |
| 打开模式 | `O_RDWR`，**独占**（第二次 `dev_open()` 返回 `WSN_ERR_DEV_OCCUPY`） | `O_RDONLY`，**独占** |
| 驱动类型 | `TYPE_ONLY_ONCE` | `TYPE_ONLY_ONCE` |

两个设备都是**第一次打开**时才做第一次真实工作（`INIT` 建窗口）；在那之前
`bdd_lcd_closed()` 返回 1，表示“屏幕还不存在”。

> 独占带来一个约定：**窗口不能再被别的代码预先打开**。所以窗口标题通过
> `lv_port_set_title()` + `bdd_lcd_init(..., title)` 传进去，而不是另开一次
> `wsn_gui_open()`（旧接口已删除）。

## 3. LCD：`/vbus/lcd`

### 3.1 INIT

```c
bdd_lcd_open(&fid);                                   /* O_RDWR，独占 */
bdd_lcd_init(fid, 466, 466, 0, "wsnOS 智能手表");       /* 0 = 默认 4 MB PSRAM */
bdd_lcd_fb(fid, &fb);                                 /* fb.addr 指向 PSRAM 里 */
```

`INIT` 做的事：

1. 按 `width * height * 4` 从 PSRAM 里划出帧缓冲；
2. `SetProcessDPIAware()` 后建一个**客户区固定大小**的窗口
   （去掉 `WS_THICKFRAME | WS_MAXIMIZEBOX`），32bpp 自顶向下 DIB 作为
   “面板表面”；
3. 创建 `lcd_pump` 消息泵任务（优先级 2，128 KB 栈，每 5 ms 让出 CPU）；
4. 打印 PSRAM 布局。

第二次 `INIT` 是空操作。失败的路径（尺寸非法、PSRAM 不够、建窗口失败）
返回错误并且**不留下半个窗口**：设备仍可关闭、可重试。

### 3.2 模拟 PSRAM

板子上的帧缓冲在**外部 PSRAM** 里，模拟器照这个结构做：驱动用宿主
`malloc()` 申请一段“外部内存”（不走 8 MB 内核堆，否则一件板级配置就把系统
吃空），帧缓冲放在最前面，剩下的给 GUI 当缓冲池：

```
+-----------------------------------------+ 0
| 帧缓冲  width * height * 4 字节          |
+-----------------------------------------+ fb_bytes（64 字节对齐）
| PSRAM_ALLOC 分出去的块（LVGL 绘制缓冲…）  |
+-----------------------------------------+ psram_used
| 空闲                                     |
+-----------------------------------------+ psram_bytes
```

```c
bdd_lcd_alloc_t a = { .size = 466 * 24 * CONFIG_LCD_BPP, .align = 64 };
bdd_lcd_psram_alloc(fid, a.size, a.align, &a);
/* a.addr != 0 即成功；失败时 addr = 0，调用者自己退回内核堆 */
```

* 分配器是 **bump allocator**：只往后走、不回收空洞；`PSRAM_RESET` 一次性
  释放帧缓冲以上的全部内容。GUI 需要一两个缓冲，这就够了，而且和裸机上
  “静态划一块 PSRAM 给显示” 的做法一致。
* 默认 4 MB（`BDD_LCD_DEF_PSRAM`）。帧缓冲大小 = `stride * height`，
  格式由 `CONFIG_LCD_COLOR_DEPTH` 决定（默认 16 = RGB565）：
  466×466 RGB565 是 424 KB，ARGB8888 是 848 KB（800×480 分别约 750/1500 KB）。
  剩下的才是给 GUI 的。
* **flush 的代价是真的**：`FLUSH` 把脏矩形**从 PSRAM 拷进面板表面**再
  `BitBlt`——和板子上 LCD DMA 搬 PSRAM 一样。`bdd_lcd_info()` 里的
  `flushes` / `flush_bytes` 就是累计的搬运量，可以拿来评估刷新策略。
* 窗口被关掉后只释放 GDI 表面，**PSRAM 一直保留到 `dev_close()`**：
  LVGL 的绘制缓冲就住在里面，晚一帧的绘制不能踩到已释放内存。

### 3.3 ioctl

| 命令 | 参数 | 说明 |
|---|---|---|
| `BDD_LCD_IOCTL_INIT` | `bdd_lcd_cfg_t *` | 建面板：宽、高、PSRAM 字节数（0=默认）、标题 |
| `BDD_LCD_IOCTL_INFO` | `bdd_lcd_info_t *` | 尺寸、stride、`bits_per_pixel`、帧缓冲位置、PSRAM 总量、flush 统计 |
| `BDD_LCD_IOCTL_FB` | `bdd_lcd_fb_t *` | 帧缓冲地址 + stride；窗口关闭后 `addr = 0` |
| `BDD_LCD_IOCTL_FLUSH` | `bdd_lcd_area_t *` | PSRAM → 面板 → 屏幕，参数是面板像素坐标 |
| `BDD_LCD_IOCTL_PSRAM` | `bdd_lcd_psram_t *` | total / used / free / largest |
| `BDD_LCD_IOCTL_PSRAM_ALLOC` | `bdd_lcd_alloc_t *` | 见 §3.2；失败不报错，`addr = 0` |
| `BDD_LCD_IOCTL_PSRAM_RESET` | `NULL` | 释放帧缓冲以上的全部分配 |
| `BDD_LCD_IOCTL_CLOSED` | `WSN_U32 *` | 1 = 窗口已被用户关掉（或还没 INIT） |
| `BDD_LCD_IOCTL_REQUEST_CLOSE` | `NULL` | 请求关闭窗口（等同点右上角 X） |

`stride` 至少是 `width * 每像素字节数`，并按 4 字节对齐（DIB 行对齐），
可能带行尾填充；帧缓冲大小按 `stride * height` 算，不能假设等于 `width*height*BPP`。

没有 `write` / `read`：像素走帧缓冲，不经过 `dev_write()`。

### 3.4 关闭语义

用户点 X → `WM_DESTROY` → 置关闭标志、释放 DIB、停消息泵。
`bdd_lcd_closed()` 之后返回 1，`lv_port_display_init()` 的 demo 轮询到就
`wsn_system_exit()`。之后的 `FLUSH` 是空操作，不会崩。

## 4. 触摸：`/vbus/touch`

### 4.1 喂数据（由 LCD 的 `WndProc` 调用）

```c
bdd_touch_feed_pointer(BDD_TOUCH_MOVE, x, y);   /* 坐标已裁剪到面板 */
bdd_touch_feed_key(BDD_TOUCH_KEY_ENTER, 1);     /* 1 = 按下, 0 = 抬起 */
bdd_touch_feed_text(0x4E2D);                    /* 一个 Unicode 码点 */
```

`feed_text()` 一次投递“按下 + 抬起”两个事件，和键盘驱动交出一个字符的方式
一致；`WndProc` 已经处理了 UTF-16 代理对，所以中文可以整码点送进来。

没人在用设备（没有 open）时，喂进来的数据直接丢掉；`open` 会清空旧队列，
避免上一次会话的事件泄漏到新界面。

### 4.2 读取

```c
bdd_touch_event_t ev;
while (bdd_touch_read(fid, &ev)) {      /* 1 = 取到一个事件 */
    ...
}
```

`dev_read()` 在 BDD 框架里没有“队列空”这个错误码，所以处理函数**总是返回
0**，用 `ev.valid` 表示有没有取到事件——`bdd_touch_read()` 把它翻译成
`1/0`。

| 事件字段 | 含义 |
|---|---|
| `type` | `BDD_TOUCH_TYPE_POINTER` / `KEY` / `TEXT` |
| `action` | 指针：`MOVE/DOWN/UP`；按键/字符：1 = 按下，0 = 抬起 |
| `x` / `y` | 面板像素坐标（仅指针） |
| `code` | `BDD_TOUCH_KEY_*` 或 Unicode 码点 |

其他 ioctl：

| 命令 | 参数 | 说明 |
|---|---|---|
| `BDD_TOUCH_IOCTL_PENDING` | `WSN_U32 *` | 队列里还有几个事件（驱动 LVGL 的 `continue_reading`） |
| `BDD_TOUCH_IOCTL_DRAIN` | `NULL` | 丢弃全部排队事件 |

队列 64 个事件，满了**丢最旧的**：鼠标一动就是一串 move，而“抬起”比历史
move 重要——丢最旧的才能保证手不会一直按着。

### 4.3 键盘为什么也走这个设备

模拟器里窗口是唯一的输入源，所以键盘消息和鼠标一样从 `WndProc` 出来，也就
一起交给 `touch` 设备。板子上通常是“触摸 + 几个按键”两个驱动，但 LVGL 端口
只关心**有没有设备产出 `KEY` / `TEXT` 事件**，不关心它们从哪条总线项来。

### 4.4 旋转编码器（表冠）：`/vbus/encoder`

手表上的表冠在模拟器里是**鼠标的滚轮**：

| 鼠标 | 编码器 |
|---|---|
| 滚轮上下 | 转动一格（`WM_MOUSEWHEEL`，高 16 位的 1/120 格累加成整格） |
| 滚轮按下 / 松开 | 按键（`WM_MBUTTONDOWN` / `WM_MBUTTONUP`） |

`WndProc` 只把原始动作交给驱动（`bdd_encoder_feed_wheel()` /
`bdd_encoder_feed_button()`）。单击、连击、长按是驱动在**读取时**按时钟归纳
的，所以使用方必须持续读取（框架主循环每圈一次，约 10 ms）：

| 事件 | 什么时候出现 |
|---|---|
| `ROTATE`（`.delta`） | 转过几格，正 = 向前 / 顺时针；一次读取内同向转动合并 |
| `DOWN` / `UP` | 按下 / 松开，立刻给 |
| `CLICK` | 短按且 300 ms 内没有第二下（等连击窗口，所以比 `UP` 晚到） |
| `DOUBLE` | 两下短按，间隔不超过 300 ms（两下都不会先冒出一个 `CLICK`） |
| `LONG`（`.held_ms`） | 按住时每 1 s 一次，带已经按住的毫秒数（1 s、2 s……） |

滚轮只在**光标位于面板内**时才算数：`WM_MOUSEWHEEL` 带来的屏幕坐标先转换
到客户区，落在面板之外就丢掉。所以“鼠标在这个界面上，滚轮才属于这个应用”
是严格的——窗口有焦点但鼠标在别处时，转动不会进来。

事件由框架（`sys_framework/sys_encoder.c`）取走，然后像触摸一样逐层冒泡：

```
屏幕上那个小程序  sys.onEncoder()            返回 true = 交还
当前页面（C）     sys_home_t / sys_page_t /
                  sys_deck_app_t 的 .encoder 返回 true = 交还
框架             转动 = 左右切换一级界面
```

谁返回 `false`（或不返回）就到此为止。框架接住的转动 = 翻到相邻的一级
界面（环形，越过末端也继续翻）。换屏幕时把上一个屏幕没消费的队列清空。
示例见 `fs_win32/watch/apps/encoder/main.js`。

## 5. LVGL 侧怎么用

`lv_port_display.c` 是唯一的使用者：

```c
bdd_lcd_open(&g_lcd_fid);                       /* 独占打开 */
bdd_lcd_init(g_lcd_fid, hor, ver, 0, title);    /* 建窗口 + PSRAM */
bdd_lcd_fb(g_lcd_fid, &fb);                     /* g_fb / g_fb_stride */
bdd_touch_open(&g_touch_fid);

buf_size = hor * LV_PORT_BUF_LINES * 4;
bdd_lcd_psram_alloc(g_lcd_fid, buf_size, 64, &a);   /* 失败则 lv_malloc() */
lv_display_set_buffers(disp, g_draw_buf, NULL, buf_size,
                       LV_DISPLAY_RENDER_MODE_PARTIAL);
```

* `flush_cb()` 只把带子按行拷进 `g_fb`，并把区域并进脏矩形；
* `LV_EVENT_REFR_READY` 时调一次 `bdd_lcd_flush(fid, dirty)`——`FLUSH` 才
  做 PSRAM → 面板的搬运和 `BitBlt`，所以不会撕裂；
* 指针 indev 的 `read_cb` 用 `bdd_touch_read()` 排空队列，键盘事件先进一个
  16 项的本地小队列，留给 keypad indev 的回调（两个回调读同一个设备）；
* `lv_port_display_closed()` → `bdd_lcd_closed()`。

窗口标题和分辨率在打开设备**之前**通过 `lv_port_set_title()` /
`lv_port_set_resolution()` 设定，因为设备是独占的，不能再“第二次打开窗口”。

## 6. 注册与编译

```c
/* bdd/bdd_init_table.h */
extern WSN_VOID bdd_lcd_register( WSN_VOID );
extern WSN_VOID bdd_touch_register( WSN_VOID );
extern WSN_VOID bdd_encoder_register( WSN_VOID );

/* port/wsn_port.c -> port_bdd_init()，在 Windows 模拟器的守卫里 */
bdd_lcd_register();
bdd_touch_register();
bdd_encoder_register();
```

驱动内部和扬声器/视频设备完全同一套套路：

```c
wsn_drv_init( &lcd_drv, TYPE_ONLY_ONCE, lcd_install, lcd_uninstall,
              (WSN_U8 *)"lcd" );
wsn_drv_register( &lcd_drv, (WSN_U8 *)"/vbus" );
wsn_dev_init( &lcd_dev, (WSN_U8 *)"lcd", ~0, WSN_NULL );
wsn_ops_init( &lcd_ops, lcd_open, lcd_close, WSN_NULL, WSN_NULL, lcd_ioctl );
wsn_dev_register( &lcd_dev, &lcd_ops, (WSN_U8 *)"/vbus" );
```

编译接入（`Makefile.mingw`）：`INCDIRS` 加
`bdd/bdd_lcd`、`bdd/bdd_touch`、`bdd/bdd_encoder`，`SRCS` 加上对应的
`*_win32.c`。链接库没有新增——`user32` / `gdi32` 本来就在
（日志窗口和原来的 GUI 后端在用）。

## 7. 跑一下

```bash
make -f Makefile.mingw exe
./output/wsnOS.exe lvgl      # 800x480
./output/wsnOS.exe watch     # 466x466 圆屏
```

手表启动日志：

```
[lcd] Win32 LCD panel installed on the virtual bus
[touch] window-fed touch input installed on the virtual bus
[lcd] 466x466 RGB565 panel (stride 932), emulated PSRAM 4096 KB (frame buffer 424 KB at +0x0, 3671 KB free for the GUI)
[lvgl] draw buffer 21 KB in panel PSRAM (offset 0x6A0C0)

# LCD_DEPTH=32 时：
[lcd] 466x466 ARGB8888 panel (stride 1864), emulated PSRAM 4096 KB (frame buffer 848 KB at +0x0, 3247 KB free for the GUI)
[lvgl] draw buffer 43 KB in panel PSRAM (offset 0xD4140)
```

`wsnOS` 每 10 秒的监控里有 `lcd_pump` 任务（优先级 2），堆用量不再包含帧缓冲
和绘制缓冲——它们都在模拟 PSRAM 里：

```
[mon]   5 lcd_pump         2 SLEEP         -      6.3K/128.0K  4%     0.0
[mon] heap: total 8192.0K, used 261.1K (3%), ...
```

鼠标点击 / 拖动、键盘输入、关闭窗口退出，行为和原来的 `wsn_gui_*` 后端一致。

## 8. 移植到板子

| 现在（Windows 模拟） | 板子上 |
|---|---|
| `CreateWindowExW` + DIB | LCD 控制器初始化 + 帧缓冲地址（PSRAM/SDRAM） |
| `lcd_present()` 里的 PSRAM → DIB 拷贝 | LCD DMA 传一块区域，或 `LCD_FillRect` + 半满中断 |
| `BitBlt` | 等 DMA 完成 / 忙标志，必要时双缓冲 |
| `malloc(psram_size)` | 固定的外部内存区域（链接脚本或 `PSRAM_Init`） |
| `WndProc` + `PeekMessage` 任务 | 触摸控制器中断：I2C 读坐标后调 `bdd_xxx_touch_feed_pointer()` |
| `WM_KEY*` / `WM_CHAR` | 按键扫描：`bdd_touch_feed_key()` / `feed_text()` |
| `WM_MOUSEWHEEL` / `WM_MBUTTON*` | 正交编码器 ISR + 按键消抖：`bdd_encoder_feed_rotate()` / `feed_button()` |
| 关闭窗口 = 用户点 X | 没有“关闭”，`CLOSED` 恒为 0 |

`bdd_lcd_*()` / `bdd_touch_*()` 这层封装、`lv_port_display.c` 和所有调用方都
不用改；`bdd_init_table.h` 里再挂一个 `bdd_xxx_lcd_init()` 即可。

## 9. 已知限制

* 只有一块屏、一个触摸点（鼠标只有一个指针）；
* PSRAM 分配器不回收单个块，只能整体 `PSRAM_RESET`；
* 帧缓冲格式由编译期 `CONFIG_LCD_COLOR_DEPTH` 选择（16 = RGB565，32 =
  ARGB8888）；如果面板只接受另一种格式，驱动要自己做一次转换，`flush_bytes`
  的统计口径仍按 PSRAM 侧字节算；
* 模拟 PSRAM 的“慢”只体现在多一次拷贝上，不模拟带宽/延迟抖动；
* 窗口关闭后 PSRAM 要等 `dev_close()` 才释放——GUI 进程通常直接退出，
  所以实际不会回收，这符合“关窗即退出”的用法。
