# 系统框架层（sys_framework）

整个系统的固定框架：主界面层、三个**边缘页面槽位**（左 / 下 / 上边缘各一块）、
小程序宿主、后台会话与音频仲裁、`sys` JS 对象。它与产品无关，连每个槽位里装
的是什么都不知道——槽位里放普通 C UI 还是 JS 小程序，由产品注册进来（见 1.5）。
手表只是它的第一个产品：手表特有的 C 在 `app/watch/`（三块页面也在那里），
手表内容（JS 主界面和小程序）在 `fs_win32/watch/`。

本文以**手表这个产品**为例描述整个系统：一个仿 HUAWEI WATCH 6（42 mm，
1.38" **466 × 466** 圆屏）的 demo，**可切换的主界面**（一个内置 C 时钟 +
文件系统里的 7 个 JS 主界面，长按选择，见 1.1）、手表注册的三块边缘页面
（应用列表 / 通知 / 控制中心），以及**可以从文件系统安装的 JavaScript
小程序**（微信 / 地图导航 / 美团 / 抖音 / 音乐 / 视频 / GIF——音乐带 PNG 封面、
滚动列表和手势，GIF 演示四个 `lv.gif()` 动画，见 3.3）。

> **迁移说明（旧名 → 新名）**：框架里原来的「表盘」概念已统一为**主界面**，
> 并且主界面可以是内置 C UI 也可以是 JS 应用，由产品注册成链表（见 1.1）。
> 改动过的名字：`sys_page_set_home()` → `sys_page_set_return()`、
> `sys_page_home()` → `sys_page_return()`、`sys_ui_show_home()` →
> `sys_ui_show_return_page()`、`sys_ui_show_face()` → `sys_ui_show_home_screen()`、
> `sys_ui_face_open/needs_run/run()` → `sys_ui_home_open/needs_start/start()`、
> `sys_faces_*` / `sys_faces.c` → `sys_home_*` / `sys_home.c`、
> 配置字段 `faces_dir`（删除）/ `face_cfg` → `home_cfg`、
> 运行态文件 `watch/face.cfg` → `watch/home.cfg`。手表产品的 JS 主界面索引
> 目录**没有搬家**，仍然叫 `watch/faces`（由 `sys_home_index_dir()` 注册）。

## 0. 分层

| 层 | 目录 | 内容 |
|---|---|---|
| 系统框架 | `sys_framework/` | 框架 UI（主界面层 + 分页器 + 三个边缘页面槽位 + 页面注册表）、一级界面链表、小程序 / 主界面发现与运行、会话与音频仲裁、`sys` JS 对象、时钟；**对外只有一个头文件 `sys_interface.h`**，**对下只有一个移植层 `sys_os_hal.c`** |
| 设备 | `bdd/` | `/vbus/lcd`、`/vbus/touch`、`/vbus/speaker`、`/vbus/video`、`/vbus/sensors`、`/vbus/encoder`（表冠） |
| 产品 C | `app/watch/` | `watch.c`：填 `sys_framework_config_t`、注册主界面 / 一级页面 / 三块页面后调 `sys_framework_run()`；`faces/home_clock.c` / `home_health.c` / `home_calendar.c` 是内置 C 主界面，`deck_apps.c` / `deck_long_page.c` 是内置 C 一级页面，`mini_apps.c` / `messages.c` / `control_center.c` 是三块页面（控制中心里的「设置」在 `settings.c`） |
| 产品内容 | `fs_win32/watch/` | `apps/`（小程序）、`faces/`（JS 主界面脚本的索引目录）、`home.cfg`（选中的主界面 + 一级页面的组成与顺序） |

框架不认识「手表」这三个字：标题、面板尺寸与形状（圆屏 / 方屏）、任务名、三个
路径都由产品通过 `sys_framework_config_t` 传进来（`sys_framework/sys_interface.h`）：

| 字段 | 手表产品给的 | 说明 |
|---|---|---|
| `title` | `"wsnOS 系统框架"` | 模拟器窗口标题 |
| `width` / `height` | `466` / `466` | 面板像素，交给 LVGL 端口；0 = 用端口默认值 |
| `round` | `1` | 1 圆屏（全屏表面裁成圆盘，四角不画）、0 方屏（铺满矩形） |
| `task_name` | `"watch"` | 框架任务的 wsnOS 任务名 |
| `fs_root` / `apps_dir` / `home_cfg` | `fs_win32/watch`、`watch/apps`、`watch/home.cfg` | 只用于提示文案 / 扫描路径 |
| `task_stack` / `task_prio` | `8*1024` / `6` | 框架任务（JS + LVGL 共用）。按模拟器实测峰值 ~20 KB，留 3 倍余量 |
| `encoder_debounce_ms` | `500` | 表冠**转动反向防抖**系数（窗口毫秒）；0 = 框架默认（120）。见 2.5 |

JS 主界面的索引目录不在这里：它由 `sys_home_index_dir()` 单独给出（手表给的是
`watch/faces`），因为它属于「主界面注册」而不是产品配置。

框架用 `sys_apps_dir()` / `sys_home_cfg()` / `sys_fs_root()` /
`sys_panel_round()` 读取。换一个产品只需要另一个 `app/<product>/` 入口（换尺寸、
换形状、换存储路径），框架一行不用改。

手表的屏是 466 × 466 的**圆屏**：只有圆内像素才是真的屏，圆外的四个角在模拟器里
用**白色**画出来，一眼就能看出哪些地方不是主界面。方屏产品把 `round` 设 0，框架就
铺满整个矩形。

```bat
output\wsnOS.exe watch
```

![主界面](sys_demo.png)

![主界面选择](sys_homes.png)

![应用列表](sys_apps.png)

![控制中心](sys_control.png)

![通知中心](sys_notifications.png)

这个 demo 同时演示了三套子系统如何协同工作：

| 子系统 | 在本项目里做的事 |
|---|---|
| LVGL 9.6 | 画主界面、三块边缘页面、应用宿主外框（标题栏 + 返回键）和 toast；边缘页面用浅灰半透的磨砂材质（`sys_ui_style_glass()`，纯色无背景截图） |
| JerryScript 3.0.0 | 运行装在文件系统里的小程序（`.js`） |
| port/fs | “设备存储”：PC 上是项目里的 `fs_win32/`，板子上是 flash / SD 卡 |

框架只跟三样东西打交道：BDD 设备（`/vbus/lcd`、`/vbus/touch`、`/vbus/encoder` 等）、第三方标准接口
（LVGL 的 `lv_*`、JerryScript 的 `jerry_*`、设备存储 `fs.h`，直接用各自的头文件）、
以及移植层 `sys_os_hal.c` 背后的 wsnOS 通用接口（`wsn_services.h` / `wsn_api.h`）。
**没有任何 Win32 调用**，所以同一份 `sys_framework/` 在提供了这两个设备的板子上
可以直接编译运行。

---

### 0.1 对外接口：`sys_interface.h`

框架对产品只开一扇门——`sys_framework/sys_interface.h`。产品（`app/watch/`）的
每个 `.c` 只 `#include "sys_interface.h"`，拿到的就是全部可调用面，按 10 组排列：

| 组 | 内容 |
|---|---|
| 1 启动 | `sys_framework_config_t`、`sys_framework_run()`、`sys_apps_dir()` / `sys_home_cfg()` / `sys_fs_root()` |
| 2 主界面 | `sys_home_kind_t` / `sys_home_t`、`sys_home_register()`、`sys_home_index_dir()`、`sys_home_first()` |
| 3 页面槽位 | `sys_page_id_t` / `sys_page_kind_t` / `sys_page_t`、`sys_page_register()`、`sys_page_set_return()`、`sys_page_return()` |
| 4 控件包 | 调色板 `SYS_UI_COL_*`、`sys_ui_panel_w/h/radius()`、`sys_ui_style_panel()`、`sys_ui_panel/label/text/button()`、`sys_ui_set_text()`、`sys_ui_click_blocked()`、`sys_ui_on_touch()`、`sys_ui_encoder_scroll()`、`sys_ui_page_visible()`、`sys_ui_launch_app()`、`sys_ui_open_app_path()`、`sys_ui_toast()` |
| 5 小程序 | `SYS_APP_MAX`、`sys_app_t`、`sys_apps_scan()`、`sys_apps_run()`、`sys_apps_run_page()`、`sys_apps_page_end()` |
| 6 后台会话 | `SYS_BG_MAX` / `SYS_BG_TRACK_MAX`、`sys_bg_session_t`、`sys_sessions_count()`、`sys_sessions_at()` |
| 7 一级界面 | `sys_deck_kind_t` / `sys_deck_app_t`、`sys_deck_register()`、`sys_deck_count/name/key/index()`、`sys_deck_add/del/move()`、`sys_deck_candidates()` |
| 8 时间 | `sys_time_t`、`sys_time_now()` |
| 9 脚本取值 | `sys_bindings_add_number()`（产品把自己的值注册成 `sys.<name>()`） |
| 10 移植层 | `sys_os_hal_t`、`sys_os_hal_get()`、`SYS_HAL` |

其余头文件（`sys_ui_internal.h`、`sys_page.h`、`sys_apps.h`、`sys_sessions.h`、`sys_time.h`、
`sys_home.h`、`sys_deck.h`、`sys_bindings.h`、`sys_framework.h`）只声明框架自己 .c 之间的内部
接口——手势路由、页面容器绑定、会话仲裁、主界面扫描、一级界面链表、引擎生命周期等，**产品不碰**。
模块头文件开头都 `#include "sys_interface.h"`，所以框架内部编译方式不变。

LVGL（`lv_*`）、LVGL 端口（`lv_port_*`）、JerryScript（`jerry_*`）和设备文件系统
（`fs_*`）都是第三方标准接口，各自带着自己的头文件被直接调用，框架不包一层壳。

### 0.2 移植层：`sys_os_hal.c`

框架真正向操作系统要的东西只有 8 个，全部放在一张函数指针表里
（`sys_framework/sys_os_hal.h`，`SYS_HAL` 是它的简写）：

| 成员 | 背后是 |
|---|---|
| `now_ms()` | `wsn_get_msec()` |
| `sleep_ms(ms)` | `wsn_sleep()`（wsnOS 的 tick 在所有口子上都是 1 ms） |
| `log(fmt, ...)` | `vsnprintf` 进 512 字节缓冲 + `wsn_console_write()` |
| `console_flush()` | `wsn_console_flush()` |
| `unix_ms()` | `wsn_get_unix_msec()`（RTC） |
| `tz_offset_min()` | `wsn_get_tz_offset_min()` |
| `system_exit(code)` | `wsn_system_exit()` |
| `task_start(name, fn, prio, units)` | `wsn_task_create()`，栈与 TCB 由移植层持有 |

这些 `wsn_*` 本来就是**平台无关**的 wsnOS 接口，硬件差异早就在内核和 port 层吃掉了，
所以 `sys_os_hal.c` **只有一份实现，没有 pc / mcu 两个版本**，换板子一行都不用改。
框架其它 .c 里不再出现任何 `wsn_*`（连 `wsn_printf` 都没有，它是 `cpu_printf` 的
别名，属于 cpu 层）：`grep -rn "wsn_" sys_framework/*.c` 只会命中 `sys_os_hal.c`
和每份文件都有的 `#include "wsn_config.h"`。

UI 与小程序的唯一任务就是移植层 `task_start()` 建出来的那个（手表上是 `watch`，
优先级 6，栈 40 K 个 `PORT_STACK` 元素）。

## 1. 界面与操作

交互照着 HUAWEI WATCH 6 做：屏幕支持触摸，面板和主界面都跟手——三块边缘页面都
随手指实时移动，松手时再看要不要停在屏幕上，不是松手后才开始动画。

框架眼里只有三个**槽位**：左边缘 / 下边缘 / 上边缘各一块，每块只是一个停在
屏幕外、能跟手滑进来的容器；槽位里装什么由产品注册（见 1.5）。本节按手表的
注册结果叙述——左边缘是应用列表、下边缘是通知、上边缘是控制中心。

- **一级页面就是分页器**：主界面放在横向 pager 的第 0 页（和面板、应用列表的
  层级关系保持不变），右边按一级界面链表挂着用户的其它页（见 1.6）。左右滑就是
  翻页，画面跟着手指走、松手吸附；只有一页时左右滑既不会换页也不会弹出别的东西。
- **上拉 / 下拉面板**：输入设备层跟踪按下点（`lv_port_pointer_down_point()`，
  平台可能把按下时的位移一起塞进队列），16 ms 的定时器轮询当前点，把控制中心
  或通知中心按位移放到 `-466 … 0` 之间。松手时按位移量 + 速度一起判断：
  **拉过屏幕的十分之一（46 px），或者同方向甩得够快（≥ 700 px/s 且不低于 50 px）
  就算完成**，否则弹回原处。早先要拖过四分之一屏（116 px）才认，正常的上滑手势
  总是差一点、弹回去，看起来像卡在半路。
- **面板只能从屏幕边缘拉出来**（`press_from_edge()`，带子宽 = 宽度 / 高度 ÷ 15，
  `EDGE_PULL_X` / `EDGE_PULL_Y`）：控制
  中心从**上边缘**往下拉、通知中心从**下边缘**往上拉、应用列表从**左边缘**往右
  拉，和手机一样。判据是**按下点**在不在那条边 **1/15** 的带子里（`sys_input_x0/y0()`，
  在 `LV_EVENT_PRESSED` 时记下），不是松开点，所以斜着划也不会误判。在屏幕中间
  上下划什么都不会发生（纵向本来也没有别的用途）。
  - 已经打开的面板**不受这条限制**：在面板上随便哪个位置划都能把它推回去，
    否则只能从它进来的那条边去推，很难用。`edge_vertical_owner()` /
    `edge_left_owner()` 都是先判"页面还在屏幕上"就返回，边缘检查放在最后那个
    "三块都归位"的分支里。
  - 主界面脚本自己也可以调 `sys.open("apps")` 打开应用列表（快捷主界面就是这样
    做的），框架本身不再在主界面上放任何按钮。
- **纵向手势归哪块页面，看它在屏幕上的实际位置**（`edge_vertical_owner()` /
  `edge_cur()`，用 `lv_obj_get_y()` 而不是 `g_edge_pos`——后者是动画的目标
  值）。收起一块页面时 `g_view` 立刻回到主界面，可页面还要 220 ms 才滑出屏幕；
  这段时间里起手的手势如果按 `g_view` 判断就会当成"在主界面上拉通知"，于是在控制
  中心上滑的后果是通知中心弹起来。现在只要面板还在屏幕上，纵向手势就归它。
- 一块面板刚动过（打开、收起、或者拉了一把又弹回）之后的 **900 ms 内，主界面不拉
  另一块面板**：收掉控制中心后紧接着的那一下上滑是刚才手势的收尾，不是要通知
  中心。去拉同一块面板（比如把刚弹回的控制中心再拉一次）不受限制。
- **页面只属于主界面 / 页面自己**（`edge_vertical_owner()` 先看 `g_view`）：小程序和
  应用列表里的纵向拖动是应用自己的事，不会去动页面。
  这条和下面的"应用打开时把面板归位"一起，保证从控制中心打开应用后，在应用里
  随便划也不会把一块看不见的面板收起来、顺手改写 `g_view` 把返回键吃掉。
- **应用接管屏幕时三块页面都归位**（`edges_park()`，在 `sys_ui_app_begin()`
  里调）：应用的屏幕盖过去以后，面板不能还挂在页面屏幕上等着被碰；归位后从应用
  一路退回主界面，主界面是干净的，不会突然露出一个开着的控制中心。
- **小程序里的右滑返回只在左边缘起手时成立**（`swipe_horizontal()` 的
  `VIEW_APP` 分支）：小程序可以有自己的横向手势（视频用左右滑快进快退），而
  框架原来的规则是"应用内右滑 = 返回"，于是视频里往右滑一下会**同时**快进并弹出
  结束 / 隐藏后台对话框，手势被两边都吃掉了。现在小程序里和主界面拉应用列表同一
  条规则：只有从小程序屏幕**左边缘**（同一条 1/10 宽的带子）起手的右滑才算返回，
  中间的横向手势归脚本。
  > 边缘那一下脚本自己的 `gesture` 事件照样会收到（LVGL 不区分是谁的），所以
  > 从左边缘起手的右滑视频会顺带快进 5 秒——边缘本来就归系统，可以接受。
- **控制中心的亮度条**：LVGL 的 slider 按下时会先把滑块跳到手指位置，拖起来
  还会在松手时再应用一次值——从上往下滑的途中压到亮度条上，这个手势就被它吃掉
  了。所以滑条设成 `非 clickable`，只当显示用；上面盖一块透明命中层，用
  `sys_ui_on_touch()` 注册自己的触摸回调（`cc_bright_touch()`），PRESS / MOVE
  里调 `bright_set_from_x()` 算百分比并返回 0（"归我"），框架因此不会翻页、
  也不会把控制中心收起来。
- 表格里剩下的（应用内返回、长按选主界面等）仍按按下 / 抬起两点位移识别，
  50 px 以内算点击。列表自己接管了拖动时不当作手势。
- **应用列表是左边缘那块页面**（`SYS_PAGE_EDGE_LEFT` 的容器，和上下两块同一个
  套路）：它挂在主界面屏幕 `g_scr_root` 上，平时停在 `x = -SCREEN_W`，从主界面**左边缘右滑**时
  跟着手指拉出来，松手按同一套规则（1/10 屏宽或 700 px/s）决定是留下还是弹回去；
  在面板上**左滑**把它推回去。所以主界面始终在底下跑（JS 主界面的秒针不会停），
  盖上去的只是这块面板，和真表从左边划出应用抽屉一样。
  - `edge_left_owner()` 决定横向手势归谁：面板没完全收起来时它吃所有横向拖动
    （这样才能推回去）；完全收起时只有**从主界面左边缘起手**的右滑才拉它。靠的是
    按下时记下的 `g_edge_base` / 拖动态（`g_edge_drag`）：拖动过程中 `g_view`
    可能已经变了，只看当前值
    会把这一下剩余的位移当成"在主界面上拉应用列表"。
  - **拉抽屉时主界面不动**：分页器不接受 LVGL 的输入滚动（`scroll_dir` 是
    `NONE`、容器不可滚），翻页只由框架驱动（`pager_drag()`）。框架没调用它，
    画面就一像素都不动。早期是 LVGL 在滚、框架每帧把它按回去，才需要那些 pin。
- **只能纵向滚的列表不吃横向手势**：应用列表的网格（`g_grid`）是纵向可滚的，
  手指横滑时总会带几十像素上下抖动，LVGL 就把这一下判给了网格——网格被拖动，
  手势被丢掉，于是只有横平竖直的横滑才收得回去，稍微斜一点就"划不动"。
  现在松手时先看两个方向的位移：横向占优，而抢到拖动的对象没有横向滚动方向
  （`!(lv_obj_get_scroll_dir(so) & LV_DIR_HOR)`），就照样当横滑处理。
  网格自己留下的滚动位置在 `tiles_rebuild()` 里归零，下次拉开第一排不会被
  切掉一截。

| 手势 | 位置 | 作用 |
|---|---|---|
| 右滑（拖动跟手） | 主界面**左边缘**起手 | 拉出**应用列表**（和上下两块面板一样跟手；拖过 1/10 屏或快速一甩即留下） |
| 下滑（拖动跟手） | 主界面，**上边缘**起手 | 拉下**控制中心**（拖过 1/10 屏或快速一甩即留下） |
| 上滑（拖动跟手） | 主界面，**下边缘**起手 | 拉上**通知中心**（同样的判定） |
| 上滑 / 下滑（拖动跟手） | 控制中心 / 通知中心 | 收起（同样 1/10 屏 / 快速一甩）；**不会**转而拉起另一块面板 |
| 上下滑 | 通知列表 / 主界面选择 | 滚动列表（列表在顶部时继续下拉才是收起通知中心） |
| 上下滑 | 应用内 / 应用列表 | 不归面板，也不切换页面；应用列表里是滚动网格 |
| 左滑（拖动跟手） | 应用列表 | 收起应用列表，回到主界面（主界面一直在底下跑：JS 脚本不中断，C 主界面照常 tick） |
| **长按** | 主界面（只有第 0 页） | 打开**主界面选择**，点一个切换主界面；一级页面 / 应用 / 边缘页面上的长按不归框架 |
| 右滑 | 小程序里，**左边缘**起手 | 和返回键一样走 `app_back()`：由应用决定（见 2.3）。中间的横向手势归小程序自己（视频用它快进快退），不再被框架截走 |
| 点击 | 主界面上的图标 | 主界面脚本自己的事（例如快捷主界面的五个图标调 `sys.open('<folder>')`） |

**触摸是一层一层往外冒泡的**（`sys_framework/sys_ui.c` 的 `touch_report()`）。
一次触摸从手指按下的那个控件开始，沿父链往外交给下一层：

```
最里层控件 → 父控件 → …… → 屏幕 → 系统框架
```

每一层都可以表态：**返回非零 / `true` = 交还给下一层继续处理，0 / `false` = 我
消费了，外层（包括框架）什么都不再做**。没有注册回调的层直接跳过；全程没人拦
就轮到框架 —— 翻页、拉 / 收边缘页面、长按、轻点。

每一层拿到的坐标都是**当前手指位置**（屏幕坐标）：C 回调是 `fn(obj, ev, x, y)`
的参数，脚本回调是 `function (x, y)` 的参数；脚本里 `lv.pointer_x()/pointer_y()`
在回调期间返回同一个值。

```c
/* C 控件：sys_ui_on_touch(obj, fn)，fn 收到 (obj, ev, x, y) */
static int my_slider_touch(lv_obj_t *obj, int ev, int32_t x, int32_t y)
{
    if (ev == SYS_TOUCH_MOVE) { follow(x); }
    return 0;                       /* 到了我这儿为止 */
}
sys_ui_on_touch(hit, my_slider_touch);

// 脚本控件：返回值就是"交给外层吗"（必须返回，不返回按 false 处理并告警）
lv.on(h, 'press', function (x, y) { return false; });   // 归我，框架别翻页
lv.on(h, 'move',  function (x, y) { return true;  });   // 我不管这一下，往上交
```

PRESS / MOVE / RELEASE 每一条都走同一条链；某一次返回 `false` 之后，那一层在
本次手势余下的部分仍然是消费状态（中途也可以改口）。**动态判定优先于静态声明**：
控件声明了横向拖动、回调却说"交还"，那就交还。只有**显示着**的控件会被问到 ——
后台应用的控件树不在活动屏幕上。

**返回值是硬性规范**：注册了 press / move / release 回调，就必须返回 `true` 或
`false`。框架会检查 —— 没有返回布尔值的回调按 `false`（归应用）处理，并打印
一条提醒：

```
[js] lv.on(..., 'press'|'move'|'release'): the handler must return true (pass outward) or false (consume)
```

不返回不等于"放行"：那样框架和应用会同时处理这一下（页面翻了、控件也跟着动），
比截住更难查。只想做视觉反馈（按钮按下变色、列表行高亮）就明确写 `return true;`
—— 表示"画一下，外面照常"。

**分页器只跟框架走**：它自己接管拖动与落点（`pager_drag_begin()` / `pager_drag()`
/ `pager_drag_end()`），LVGL 的滚动引擎完全不参与。所以"这根手指归应用"时，
框架只是不调用 `pager_drag()` —— 分页器连一个像素都不会动，不存在"锁住"这回事。

**边缘页面盖着面板时，一级界面不动**：分页器的位置只有框架在改（`pager_go()` /
`pager_drag()`），LVGL 不会因为焦点落到某一页的控件上就把它滚走，所以收回页面
时露出来的一定还是原来那一页。页号也不再从卷动位置反推 —— 它就是状态。

同一根手指起手于已经打开的边缘页面时，整根手指都归那个页面（`sys_input_mark_panel()`）：
它只能被推回去，不会重放成翻页、长按或拉出另一块页面。不过**轻点照常有效** ——
只有真的拖动过（超过 10 px）才压住随后那一下点击，否则页面里的磁贴、按钮
刚打开就点不动了。

**拖动不算点击**。LVGL 的规矩是"在哪个控件上按下、又在哪里松开，就给哪个控件发
CLICKED"，手指滑出去多远都不管——于是从主界面的快捷图标上起手往上/下/左/右划，
划完松手就顺手打开了那个应用。现在两处一起挡：

- 输入层记下按下点到每个采样点（含松开那一帧）的最远距离，
  `lv_port_pointer_dragged(px)`（`lv_port_display.c`）回答"这次按下是不是在拖"；
- `lv.on(h, "click", fn)` 的公共回调（`js_bindings_lvgl.c`，小程序和主界面共用）
  在收到 CLICKED 时，按下点移动超过 **10 px** 就直接丢掉这次点击；框架自己的 C
  回调走 `click_blocked()`，同样加了这一条（原来只挡"识别到滑动之后的 400 ms"）。

10 px 以内算手抖：真的点一下、或者按下去轻微抖动几像素，仍然照常触发。滑动本身
不受影响——面板照样跟手，从图标上起手也一样。

### 1.1 主界面

主界面是分页器的**第 0 页**，也是**一级界面链表的表头**（见 1.6），内容由
**主界面链表**决定：框架永远显示链表的**第一个节点**（`sys_home_first()`），
空表时显示一行提示（“没有主界面”），不会退回到某个写死的内容。

链表节点有两种，产品在 `sys_framework_run()` 之前注册：

| 节点 | 注册方式 | 内容 |
|---|---|---|
| 内置 C UI（`SYS_HOME_C`） | `sys_home_register(&home)`，可注册多个 | 产品自己的 C 函数画整屏：`build(root)` / `show()` / `hide()` / `tick()` |
| JS 应用（`SYS_HOME_JS`） | `sys_home_index_dir("目录")`，框架扫描该目录 | 目录里每个含 `main.js` 的子目录是一个主界面（阻塞脚本，见 1.3） |

手表就是这么做的（`app/watch/watch.c`）：三个内置 C 主界面（时钟 / 健康 / 日历）
加 7 个装在文件系统里的 JS 主界面，一共 10 个节点。

```c
(void)sys_home_register(&watch_home_clock);      /* app/watch/faces/home_clock.c     */
(void)sys_home_register(&watch_home_health);     /* app/watch/faces/home_health.c    */
(void)sys_home_register(&watch_home_calendar);   /* app/watch/faces/home_calendar.c  */
sys_home_index_dir("watch/faces");               /* 7 个 JS 主界面，装在文件系统里   */
```

内置节点按注册顺序排在扫描节点之前，所以**首次启动（没有 `home.cfg`）显示第一个
注册的时钟**；之后永远按 `home.cfg` 恢复用户选过的那个。

**链表不变量**（`sys_framework/sys_home.c`，这是这套机制的全部规矩）：

1. **表头即显示项**：框架只认 `g_head`，`sys_home_first()` 返回 `g_head->home`；
2. **尾节点必须是 `NULL`**：所有遍历都以 `next == NULL` 结束，不靠下标计数；
3. **选择 = 摘链插到表头**：`sys_home_select()` 把选中的节点从链中摘下来放到
   最前面，并把它的身份写进 `home.cfg`；
4. **重载 = 整链重建**：长度变了（装了新的主界面 / 删掉一个）之后重新串一遍
   —— 先内置（注册顺序），再扫描目录，最后一个节点以 `NULL` 收尾，最后按
   `home.cfg` 把记住的那个摘到表头。

**长按主界面 700 ms**（`LONG_PRESS_MS`）打开主界面选择器：这时链表**重新加载**
一次（所以运行中新拷进去、或删掉的主界面目录会立刻反映到选择器里），每个节点
一个磁贴，表头带描边，点一下就是一次 `sys_home_select()`。右滑（或选中一个）
返回主界面。

选择的持久化身份写在 `watch/home.cfg` 第一行，与显示文案无关 —— 改文案不会丢
用户的选择：

| 节点 | key |
|---|---|
| 内置 C | `c:<id>`（`id` 为空时退回 `name`），例如 `c:clock` |
| JS | `js:<脚本路径>`，例如 `js:watch/faces/aurora/main.js` |

文件不存在、写成垃圾、或者记住的那个已经不在了，都会安静地回落到表头（各记一行
日志），不会崩、也不会自动降级到别的节点 —— **永远显示表头**才是可预测的。

**C 主界面的生命周期**：进入视野物化一次（`build()` → `show()`），离开视野时框架
只调 `hide()` 并标记待清理，真正 `lv_obj_clean()` 发生在下一次物化之前 —— 长按
选择器是在指针回调里触发的，不能在那里销毁按下所在的控件树。停留期间框架的
100 ms tick 会调 `tick()`（按下 / 滑动动画期间自动暂停），C 主界面用它走字：

```c
static void clock_tick(void)
{
    sys_time_t t;
    char       buf[64];

    if (g_time == NULL) return;      /* 还没物化（或刚被拆掉） */
    sys_time_now(&t);
    snprintf(buf, sizeof(buf), "%02d:%02d", t.hour, t.minute);
    sys_ui_set_text(g_time, buf);    /* 只在变化时才有实际开销 */
}

const sys_home_t watch_home_clock = {
    .kind = SYS_HOME_C, .id = "clock", .name = "时钟", .icon = "钟",
    .color = SYS_UI_COL_ACCENT,
    .build = clock_build, .show = clock_tick, .tick = clock_tick,
};
```

`build()` 必须把它自己的静态控件句柄**重新赋值**：上一次的控件可能已经被框架
清掉了。C 主界面不阻塞 —— 主循环照常跑，窗口可拖动、toast 正常。

**JS 主界面**在 1.3；小程序和它共用 `lv.*` / `sys.*` API，区别只在运行模型。
没有装任何主界面时主界面页只显示“没有主界面 / 产品没有注册主界面”。

### 1.2 上边缘页面与下边缘页面（手表：控制中心 / 通知）

手表把**控制中心**注册在**上边缘**槽位，代码全在 `app/watch/control_center.c`
——磁贴、亮度、手电筒、后台应用行都是这一页自己的东西，框架一概不认识。

控制中心是独立屏幕，**从上边缘**（1/10 高的带子）往下拉才随手指拉下来，包含
7 个磁贴（勿扰模式、手电筒、飞行模式、蓝牙、静音、找手机、设置）和一
条**亮度滑条**（20 %–100 %）。开关按下弹出 toast，开启的磁贴高亮；**找手机**
是个动作；**设置**点开是一张设置列表卡（`settings.c`），其中「一级页面」进入
一级页面的增删 / 调序界面（见 1.6）。

- 面板位置跟着手指走（`y = 0` 完全展开，`y = -466` 收起）；松手时走过
  屏幕的十分之一（46 px）或者同一方向甩得够快（≥ 700 px/s）就完成这个动作，
  否则弹回原处。往回滑就是把面板推回去。
- 面板还在屏幕上的时候，纵向手势只归它：**在控制中心上滑只会收起控制中心**，
  不会变成"从主界面上拉通知"，哪怕收起动画还没走完；收掉之后的 900 ms 内也不会
  把通知中心带出来。
- 点底部后台应用图标把应用拉回前台时，控制中心先归位（`edges_park()`）：
  否则它会停在 `y = 0` 被应用屏幕盖住，既会抢走应用里的纵向拖动，从应用退回
  主界面时还会露出来。
- **亮度**这一页自己在 `lv_layer_top()` 上建一层半透明遮罩（`opa = (100 - 亮度) × 2`），
  所有屏幕一起变暗；框架不知道有亮度这回事。亮度条本身不接管拖动：
  LVGL 的 slider 按下会先跳到手指位置、松手再应用一次，压着它上滑就会把手势吃掉。
  现在按下点落在滑条附近时只记一个标记（`press()` 钩子返回 1，框架这一下不认
  手势），横向拖动自己算百分比，纵向移动立刻让位给页面——从亮度条上起手也能
  上滑收起控制中心，亮度不会变。
- **手电筒**打开后整个屏幕变白，点一下屏幕或滑动一下关闭——和真表一致。
- 底部一行是**后台应用图标**（这一页自己的控件，46 px 圆片，最近打开的在左，
  **此刻在响**的右下角带绿点）：一两个时居中，多到放不下就变成可左右拖动的一行，点一下把应用拉回
  前台。列表来自框架的 `sys_sessions.c`，每次打开控制中心、或应用进出后台时重建
  （框架调 `refresh()` 钩子，这一页自己重画）；详见 2.4。绿点跟着音频通道走：它表示“这个应用
  现在有声音在响”——前台有应用出声时后台被静音、绿点灭；前台只是**显示**而没出声
  （地图、还没到点的计时器）时后台照常响、绿点还在；判断“还在响”带 1.5 秒宽限，
  循环曲目补数据的那一拍不会让绿点闪。

**通知**是手表注册在**下边缘**槽位的页面（`app/watch/messages.c`），同样是从
下边缘随手指拉上的独立屏，列表里 12 条通知（日程、空气、微信、周会、评审、话费、
步数、取件、阵雨、邮件、流量、目标）。列表是一个纵向滚动容器：上下滑看剩下的
条目，**在列表顶部继续下拉**就收起通知中心（在中间下拉只是滚回顶部）。表冠也能
滚它：一格一行、滑过去缓慢停下，滚到顶 / 底就停住（`sys_page_t.encoder` 里调
`sys_ui_encoder_scroll()`，页面把转动消费掉），详情卡片开着时不滚（见 2.5）。

一按下就定归属：这根手指是列表的还是框架的，只看起手时列表还能不能朝那个
方向滚，之后中途不再变（滚到头只是停下来，不会突然变成收页面）；想收页面要
重新按一次，而且必须从列表顶部开始。见 `sys_input.c` 的 `sys_input_takes()`。

点列表里的一条打开**详情卡片**（和列表同一块位置）：图标、标题、时间加一段
完整正文（自动换行），下面两个按钮——**删除**（收起详情、把这条从列表里移掉，
弹 toast）和**关闭**（回到列表）。详情卡片是建好之后只切换显示 / 隐藏，不在
点击回调里销毁控件，避免回调中删掉自己。关掉通知中心或“全部清除”时详情卡片
一起复位。

三块边缘页面里的**卡片同样半透**，和面板材质叠加成一层玻璃：每页顶部有一个
`C_CARD_OPA`（`control_center.c` / `messages.c` / `mini_apps.c`），当前 170
（≈67 %），比面板的 `bg_opa = 176` 再透一点——面板是那层玻璃，卡片是玻璃上
的浅色块，两层的比值决定卡片能不能透出底下的主界面。改一个数就能整体调深浅。

### 1.3 JS 主界面

JS 主界面和 JS 小程序是同一种东西，放在 `fs_win32/watch/faces/`（手表交给
`sys_home_index_dir()` 的索引目录），每个主界面一个目录（入口是目录里的
`main.js`，图片放这个目录下的 `res/`，规则和小程序完全一样 —— 见 2），
共享 `lv.*` / `sys.*` API，区别只在运行模型：主界面运行时独占屏幕，长按选择器
换主界面（见 1.1）。

扫描规则与小程序相同（`sys_apps_scan_dir()`）：含 `main.js` 的子目录、或者扁平的
`<name>.js`。选择器里的标题、图标和颜色来自脚本头部的 manifest 注释
（`// @name 极光`、`// @color 0x34d399`、`// @icon 极`，见 2.2）；`@resident` 之类的
运行期标记对主界面**没有意义**（主界面本来就跑在主界面页里）。

自带的七个 JS 主界面（手表另外还注册了一个内置 C 时钟，排在选择器最前面）。它们
全部用 `lv.panel` / `lv.label` / `lv.arc` 这类元件画出来，**没有图片文件**，所以目录里
只有 `main.js` 和一个空的 `res/`；哪天某个主界面要用 PNG，就把图丢进 `res/` 再引用
（选择器里的图标也认 `res/logo.png`，规则同 2.1）：

| 目录 | 名字 | 样子 |
|---|---|---|
| `astronaut/main.js` | 太空人 | 星空 + 用圆角面板拼出来的航天员，时间在下方，右侧秒数 |
| `wuji/main.js` | 无极 | 外圈 60 个刻度，蓝点沿圆环走完一圈是一分钟，中间只有大字时间和日期 |
| `aurora/main.js` | 极光 | 深色底 + 绿色极光带，一条进度条按秒走，底部步数 / 心率两张小卡 |
| `classic/main.js` | 经典 | 大号时间 + 秒、日期、步数、心率、电量，最接近出厂主界面 |
| `gilded/main.js` | 金表 | 复古机械表：深蓝盘 + 放射状丝光、鎏金表圈、罗马数字、上下两个红色镂空轮、左侧金齿轮、右侧小秒盘、4 点半方向日期窗 |
| `speed/main.js` | 极速 | 运动 GT 风：黑底、橙色大号 12/3/6/9、外圈 60 格刻度、顶部彩色竖条、步数 / 心率 / 日期 / 时间四块数据格，银色时针分针 + 红秒针 |
| `quick/main.js` | 应用 | 墨绿底 + 五枚彩色图标围成一圈，中间时间与血氧读数；**点图标直接进应用**，见 1.4 |

金表和极速的秒针是**无极走**的（机械表那种连续扫秒，不是一秒一跳）：`sys.sec()`
只给整秒，于是每帧再读一次 `Date.now() % 1000`——它和 `sys.sec()` 是同一个时钟，
余数正好是当前这一秒已经走过的毫秒：

```js
var frac = (Date.now() % 1000) / 1000;           // 0.000 ~ 0.999
lv.set_angle(secHand, (sys.sec() + frac) * 6); // 每帧都设，60 帧/秒
```

这也要求 `lv.set_angle()` 认小数：C 侧把度数 ×10 后交给 LVGL（0.1° 分辨率），
否则仍会一秒卡 6 下。时针分针只在一分钟或一秒钟变化时才重设，省掉每帧重画长针的开销。

主界面的骨架和其它脚本一样，只是循环条件用 `sys.exited()`：

```js
while (!sys.exited()) {
  var t = sys.time();
  if (t !== lastTime) { lv.set_text(time, t); lastTime = t; }   // 文案变了才刷
  if ((tick % 300) === 0) { ... }                               // 传感器约 5 秒一次
  tick++;
  lv.update();
  os.sleep(16);
}
```

脚本占着 UI 任务时，LVGL 只有在 `lv.update()` 里才跑一次 `lv_timer_handler()`，
所以主界面脚本的周期同时决定了界面刷新率。自带主界面用 **16 ms**（和 LVGL 的刷新
周期一致，约 60 帧/秒上限）：之前用 60 ms（约 16 帧/秒），左右翻页时手指已经
移动了一段、画面才跳一帧，看起来就是一卡一卡的。16 ms 下实测在 466 × 466 全屏
滚动时约 35–40 帧/秒（Win32 每帧整屏 BitBlt 的开销），翻页已经跟手。

循环跑得快，就不能每轮都 `lv.set_text()`：它会重新分配字符串，60 帧/秒地刷会把
8 MB 的堆和 JS 的 GC 拖垮。所以时间 / 日期用 `lastTime`、`lastDate` 之类的变量
做**变化检测**，步数、心率这类慢数据按 `tick % 300`（300 × 16 ms ≈ 5 秒）刷新。

框架在打开应用、启动小程序、长按换主界面时会 `sys_apps_force_exit()` +
`js_engine_request_stop()`，脚本在下一轮循环看到 `sys.exited()` 就自己结束。
（只靠 `js_engine_request_stop()` 不够：VM 每 1000 次回跳才检查一次；好在
16 ms 的循环现在只等 1–2 秒就能停下来。）

**主界面是唯一的一级页面**：脚本一直跑到框架真的要干别的事为止（拉应用列表、
打开小程序、长按换主界面），没有被翻页打断的机会。早先主界面旁边还并有七张健康
卡片，左右翻页时主界面脚本不得不一直跑着；现在这些页面删掉了，主界面脚本只在主界面
可见时运行。

#### 主界面上的快捷入口

`lv.panel()` 做的图形默认**不接收点击**（它只是画上去的，手势要能穿过去）。想在
主界面上摆可点的图标，三步：

```js
var icon = lv.panel(x - 30, y - 30, 60, 60, 0x2f7bf6, 30);
lv.set_clickable(icon, true);          // 让它接收点击
lv.on(icon, 'click', function () {
  sys.open('music');                 // 离开主界面，启动音乐小程序
});
```

`sys.open(name)` 不能当场切屏——主界面脚本正占着 UI 任务。框架把请求记下来
（`sys_ui_home_open()`），再走和滑动离开同一条路：置退出标志 → 脚本下一轮
`sys.exited()` 为真 → 脚本结束 → 框架在 `sys_ui_home_start()` 返回后执行
记下的跳转。所以点完图标是先结束主界面，再切页，不会两边同时画。

能打开的名字（`sys_ui_home_open()`）：

| 类别 | 名字 |
|---|---|
| 应用列表 | `apps` |
| 小程序 | `watch/apps` 下的目录名：`music` `map` `video` `meituan` `weixin` `douyin`（单文件小程序则用去掉 `.js` 的文件名） |

名字不认识时 `sys.open()` 抛 `TypeError`：`lv.on()` 的回调由 C 侧调用
（`lvjs_event_cb()`），捕获到异常只打印一行 `[js] exception in lv event
handler: ...`，脚本继续跑，只是不会切屏。

`quick/main.js` 就是这么做的：五枚图标分别启动音乐、地图、视频、微信、抖音。
图标下面的中文标签不是可点对象（`lv.label()` 不接收点击），点击会落到图标上。


### 1.4 应用程序

应用列表 = 从 `watch/apps` 扫出来的 JS 小程序，框架**没有内置的 C 应用**：
原来的 7 个内置应用（锻炼 / 秒表 / 闹钟 / 设置 / 计时器 / 呼吸训练 / 指南针）
已经删除，同一类功能都交给小程序实现。

应用统一由框架画标题栏（**返回** + 应用名），内容区从 `y = 56` 开始；返回键和
小程序里**从左边缘起手**的右滑都走 `app_back()` —— 弹不弹询问框由应用决定，
见 2.3。中间的横向手势留给小程序自己，见第 1 节的手势表。

传感器数据是**假数据**，但走的是真设备的契约：`bdd/bdd_sensors/`
在 `/vbus/sensors` 上注册一台模拟传感器设备，自己一个任务每秒用 LCG 推进一步
（心率 62–94、血氧 96–99、步数递增、电量缓慢下降……）。

**框架不读传感器**：框架只负责界面与交互，`sys` 对象上除了时钟、toast、返回键、
应用生命周期之外不带任何业务数据。值是产品注册进去的——手表的
`app/watch/watch_sensors.c` 打开 `/vbus/sensors`、`read()` 拿快照，再用
`sys_bindings_add_number("hr", …)` 等 8 次注册，脚本就得到 `sys.hr()` /
`sys.spo2()` / `sys.steps()` / `sys.stepGoal()` / `sys.calories()` / `sys.sleep()` /
`sys.stress()` / `sys.battery()`。换成真实传感器只需换掉这台 BDD 设备；换一个产品
（比如只测温度的手环）只需要换掉注册的那几个 getter，框架、界面都不用动。

时钟不进 BDD：`sys_time.c` 通过移植层的 `SYS_HAL->unix_ms()` / `tz_offset_min()`
（即 `wsn_get_unix_msec()` / `wsn_get_tz_offset_min()`）换算
（`sys.time()` / `sys.date()` / `sys.sec()`）。

### 1.5 页面注册接口（`sys_interface.h`）

框架对三个槽位的全部认知就是「左 / 下 / 上边缘各有一块会滑进来的容器」，
外加一张注册表（声明在 `sys_framework/sys_interface.h`，实现在 `sys_page.c`）：

```c
typedef enum
{
    SYS_PAGE_EDGE_LEFT = 0,     /* 从左边缘向右拉出 */
    SYS_PAGE_EDGE_BOTTOM = 1,   /* 从下边缘向上拉出 */
    SYS_PAGE_EDGE_TOP = 2,      /* 从上边缘向下拉出 */
    SYS_PAGE_COUNT
} sys_page_id_t;

typedef enum { SYS_PAGE_C = 1, SYS_PAGE_APP = 2 } sys_page_kind_t;

typedef struct sys_page_s
{
    sys_page_kind_t kind;       /* 普通 C 页面 / 由小程序担任 */
    const char     *name;       /* 日志名，例如 "watch/control_center" */
    const char     *app;        /* SYS_PAGE_APP：小程序名字或脚本路径 */

    void (*build)(lv_obj_t *root);  /* C 页面：把内容画进框架给的容器 */
    void (*on_show)(void);
    void (*on_hide)(void);
    void (*tick)(void);             /* 页面可见且框架空闲时每秒一次 */
    void (*refresh)(void);          /* 数据源变化（后台会话等）时调 */

    /* 触摸不在这里：页面里的控件用 sys_ui_on_touch() 注册回调，
     * 逐层往上冒泡（见 1.0）。要整页否决就在页面根部铺一块可点面板。 */
    void *ctx;
} sys_page_t;

int  sys_page_register(sys_page_id_t id, const sys_page_t *page);
void sys_page_set_return(sys_page_id_t id); /* 小程序结束后回哪一页（默认回主界面） */
```

- `sys_page_register()` 必须在 `sys_framework_run()` 之前调用；重复注册以后者
  为准，`sys_framework_run()` 之后再注册返回 -1。
- **没有注册的槽位就是一块纯黑的页面**：框架照样把它滑进来，只是上面什么都没有，
  不会崩。
- `SYS_PAGE_C`：`build()` 在 `sys_ui_init()` 末尾被调一次；容器由框架创建、定位、
  裁剪（圆屏下跟着主界面裁成圆），页面只管往里画。
- `SYS_PAGE_APP`：槽位**划出来时**才把小程序加载进容器（`sys_apps_run_page()`），
  **收起来就结束它**（`sys_apps_page_end()`）——不转后台、不产生会话记录，再
  划出来是重新加载。只支持 `// @resident 1` 的帧应用（阻塞脚本会占住 UI 任务，
  框架会拒绝并在日志里说明）。
- `sys_page_set_return()` 决定**没有来源**时（开机就启动的应用）小程序结束后回到
  哪一页，同时也是 JS 主界面 `sys.open("apps")` 的目标；不设就回主界面。从三个
  边缘页面启动的应用不按它走 —— 见下面的返回落点表。
- 手势钩子只有 `touch()` 一个（见前面的触摸归属）：页面在回调里返回"已消费"
  就接管这一下，返回非零就还给框架。列表滚到头继续下拉收起面板这类"看情况"
  的判断不用页面写代码 —— 框架按几何自己判（容器朝这个方向还有内容可滚吗，
  见 `sys_ui.c` 的 `scroll_owns_drag()`）。

手表的三块页面就是这么注册的（`app/watch/watch.c`）：

```c
(void)sys_page_register(SYS_PAGE_EDGE_LEFT,   &watch_mini_apps_page);
(void)sys_page_register(SYS_PAGE_EDGE_BOTTOM, &watch_messages_page);
(void)sys_page_register(SYS_PAGE_EDGE_TOP,    &watch_control_center_page);
sys_page_set_return(SYS_PAGE_EDGE_LEFT);   /* 没有来源时回应用列表，也是 sys.open("apps") 的目标 */
```

想让某个槽位直接跑一个小程序，注册一个 `SYS_PAGE_APP` 条目即可：

```c
static const sys_page_t music_page = {
    .kind = SYS_PAGE_APP,
    .name = "watch/music",
    .app  = "watch/apps/music/main.js",   /* 或 manifest 里的 @name */
};
```

### 1.6 一级界面（链表 + 分页器）

主界面右边那几页就是**一级页面**：用户左右滑动在它们之间切换，分页器跟着手指
走、松手吸附。一级页面是一张**链表**，表头永远是主界面：

```
g_head ──► 主界面（哨兵，固化） ──► 音乐（JS）──► 计时器（C）──► NULL
  页 0                              页 1          页 2
```

分页器是**环形**的：最后一页继续左滑回到主界面，主界面右滑直接到最后一页。两端
本来没有页可去，所以停在一端时**按下那一刻**先转一格（`deck_rotate()`）—— 把另
一头的页面挪到这一头，页面换槽位、偏移同步挪一格，画面完全不动。于是手指拖出来
的是真实的下一页。跟手与落点由框架自己算（`pager_drag()` / `pager_drag_end()`），
LVGL 只负责把页面画出来。
内部只多一个旋转量：物理槽位 `k` 上摆的是第 `(k + g_page_off) % 页数` 页
（`deck_of_slot()` / `slot_of_deck()`），预加载半径、`deck_warm_evict_far()`
的远近也都按环形算。每按一下停在端点上的页面就转一次，所以一次手势最多只转
一格、也只会在端点转。

**链表不变量**（`sys_framework/sys_deck.c`）：

1. **表头固化**：`g_head` 是框架自己造的主界面哨兵（`SYS_DECK_HOME`），不下发给
   产品，也不在 `home.cfg` 里占一行以外的位置 —— `del` / `move` 指向表头一律
   返回 -1，主界面**不可删、不可移**；
2. **尾节点 `next == NULL`**：所有遍历都以它结束，`add / del / move / reload`
   之后都显式收尾；
3. **节点身份 = 持久化的 key**，与显示文案无关：`c:<id>`（内置 C 应用页）/
   `js:<入口路径>`（JS 小程序）。

产品在 `sys_framework_run()` 之前用 `sys_deck_register()` 注册**内置 C 应用页**，
已安装的常驻小程序（`// @resident 1`）自动成为候选：

```c
typedef struct sys_deck_app_s
{
    const char *id;         /* 持久化为 "c:<id>"                        */
    const char *name;       /* 列表标题（UTF-8）                          */
    const char *icon;       /* 一个字形，可为 NULL                        */
    uint32_t    color;      /* 图标底色 0xRRGGBB                          */
    void (*build)(struct _lv_obj_t *page);  /* 画进分页器的这一页      */
    void (*show)(void);     /* 进入视野                                   */
    void (*hide)(void);     /* 离开视野                                   */
    void (*tick)(void);     /* 这一页可见时约 100 ms 一次                 */
} sys_deck_app_t;

int sys_deck_register(const sys_deck_app_t *app);
```

运行期用 `sys_deck_add(key)` / `sys_deck_del(key)` / `sys_deck_move(from, to)`
增删、调序；`sys_deck_count/name/key/index()` 读链表；`sys_deck_candidates()`
给出「已注册的 C 应用 + 已安装的小程序」全集与它们是否已在链表里——设置界面
就靠它画列表。每次成功改动都会**整份写回 `home.cfg`** 并请框架重建分页器。

**持久化**（沿用 `home.cfg`，第 0 行仍是主界面）：

```
c:clock                                  ← 第 0 行：主界面（规则同 1.1）
js:watch/apps/music/main.js              ← 之后一行一个一级页面，按显示顺序
c:timer
```

认不出来的行（应用已卸载、key 拼错）在重载时跳过并记日志，下次保存自然清掉；
主界面选择器写文件时也是整份重写，不会把一级页面行冲掉。

**同一份应用、两种视图**。一级页面里的 JS 应用和从应用网格打开的是**同一个
实例**：它的控件树固定长在一个 466×466 的 `body` 容器里，`body` 只在两个父节点
之间换 —— 分页器的那一页（页视图，无标题栏）或带标题栏的全屏屏幕（应用视图）：

```
SYS_DECK_VIEW_PAGE   body 的父 = 分页器第 i 页        → 左右滑动看到它
SYS_DECK_VIEW_APP    body 的父 = 带标题栏的全屏屏幕    → 从应用网格直接打开
```

**从应用网格打开永远是整屏直接打开**，不会"先滑过去"；反过来，用户滑到某一页
时如果那个应用正在整屏视图里（比如刚隐藏到后台），`body` 会被搬回页里、全屏
屏幕被删掉，播放进度、滚动位置全都连续 —— 它从来没有重启过。

**生命周期规则**（用户滑到一页 / 滑走一页）：

| 时刻 | 判定 | 动作 |
|---|---|---|
| 进入页 | 应用**已经在跑**（前台或后台） | 唤起它；离开时按下面「原本就在后台」那一行处理 |
| 进入页 | 没在跑 | 以这一页为宿主启动（正常情况已经被预加载好了）；离开时**挂起**它 |
| 离开页 | 这一页的应用是框架为它起的（含预加载） | `js_bg_pause_path()`：**挂起**——界面留着、帧与声音停，不占后台、控制中心没有 chip |
| 离开页 | 原本就在后台跑的应用 | `js_bg_hide_path()`：转入后台继续跑，控制中心出现它的 chip |

**挂起 ≠ 后台**：挂起的应用既不在前台（`js_bg_foreground()` 跳过它、
`js_bg_focus()` 返回 0 —— 脚本的 `sys.audioFocus()` 为假、扬声器不出声），
也不在后台跑帧；它只是把界面留在那一页里等着。滑回相邻页时
`js_bg_resume_path()` 把它叫醒，第一帧就把声音与进度接上；滑到离它两页以外
（半径 `DECK_WARM_RADIUS` = 2 之外），空闲预加载会结束它（`js_bg_exit_path()`），
槽位还回去。

打开边缘页面（控制中心 / 通知 / 应用列表）**不算离开**：应用继续在前台跑，
页面盖在它上面。

**边缘页面只在主界面（第 0 页）上有效**：左 / 上 / 下三条边缘手势是主界面的
功能。分页器停在第 1..N 页时 `edge_pages_available()` 为假——横向拖动用来
翻页，纵向拖动交给那一页自己的控件，三条边缘手势一概不响应（`swipe_horizontal()`
的右滑、`edge_vertical_owner()`、`edge_left_owner()` 三处都先问它）。主界面上
**从左边 1/15 以内**开始的右拖仍然是拉应用列表，从中间开始的右拖是翻页
（环形：到最后一页）。

**预加载：空闲时只建界面，露出才跑数据**。滑一级页面时最贵的两件事是「启动
那一页的应用」（建引擎、解析脚本、建控件树，~200 ms）和「它的数据开始跑」，
两者都不该压在手指上。框架把第一件挪到**停稳之后的空闲里**
（`deck_warm_idle()`：没有按着、分页器不滚、已对齐、距上次落定 ≥ 30 ms），
把**左右各两页**（半径 `DECK_WARM_RADIUS`）按由近到远的顺序准备好，一次只做
一页（启动脚本会把 UI 任务占住一两百毫秒，连着做两页就是连着卡两下）：

半径取 2 是为了**连划**：手指从主界面一路划过去（0→1→2→3）时，下一页在最开
始那两页的扇区之外，只备相邻的一页是来不及的 —— 你要去的那一页就会先是空白、
落到它的时候才开始启动脚本，看上去正是「黑屏之后应用界面才出来」。半径 2 让
落定时它已经在扇区里；落定后立刻补远处那一页（30 ms 只留给这一帧画完）。

预加载**不抢槽位**：没有空闲槽位时（`js_bg_free_slots()` 为 0）就不启动，
宁可少备一页，也不把正在放歌的后台应用挤掉、更不让两个预加载互相挤来挤去。

- C 应用页：调一次 `build(page)`；
- JS 应用页：`sys_apps_run_path_as_page_paused()` —— 脚本照常在顶层把控件树
  建到那一页里，然后就地**挂起**：不泵帧、`sys.audioFocus()` 为假（音乐停在
  `muted` 分支，不出声），也不挤掉屏幕上正在跑的应用。

第二件由手指自己触发：`deck_wake_peeking()` 在分页器的 `SCROLL` 事件里算出
哪几页**露出了**（哪怕 1 px），对它们调 `js_bg_resume_path()` —— 恢复帧，下一
帧数据与声音就接上。所以滑进音乐页是「UI 早就画好了，露头的一瞬间开始放」，
既没有黑页，也不会为了让音乐出声而卡住手势。



**落定在动画结束时发生**：松手后 `pager_drag_end()` 按位移 + 甩动速度算出落点，
`pager_go()` 用一段 `lv_anim` 滑过去；动画的完成回调里才调用 `deck_after_settle()`
（进入 / 离开一级页面、启动那一页的小程序）。没有动画可等时（松手已经对齐）
当场落定。整个过程不再依赖 LVGL 的滚动事件，也就没有"松手时的位置不是最终
位置"那种时序问题。

**C 应用页**不阻塞：`build(page)` 在空闲预加载时调用一次（设备重建分页器时
还会再调，所以静态句柄要重新赋值），`show()` / `hide()` 跟随进入 / 离开，
`tick()` 只在用户正看着这一页时由框架的 100 ms tick 转发——计时器因此不必
关心自己是否可见。示例见 `app/watch/deck_apps.c`（计时器）；
`app/watch/deck_long_page.c` 则演示 `.encoder`：用 `sys_ui_encoder_scroll()`
一格滚 120 px、有界 + 缓停，步进速度和方向都是那一页自己的常量。

**只支持常驻小程序**：容器式应用会占住 UI 任务，启动后框架就停下等你退出，
和分页器的实时跟手是矛盾的。非 `@resident` 的小程序不会进候选（`sys_deck_reload`
解析 `js:` 行时也会拒绝）。

**「设置」不在框架里**。框架只提供链表和分页器；手表把「设置」磁贴放进控制中心
（`app/watch/control_center.c`），点开是一张设置列表卡，其中「一级页面」那一项
才进入上面这套增删 / 调序的界面（`app/watch/settings.c`）——和手电筒一样，是
产品自己的入口。

**JS 主界面与一级页面共存**：JS 主界面运行时独占 UI 任务，所以滑离第 0 页时框架
会先请它停下（主循环要腾出手来启动页里的应用 / 跑 C 应用页的 tick），滑回第 0
页时照常重新物化它。

---

## 2. 安装小程序

小程序就是普通文本文件，**一个目录一个小程序**：`watch/apps/` 下每个子目录就是一个
小程序，入口固定叫 `main.js`，这个小程序自己的素材（图片、音频、片源……）也放在
同一个目录里，整个目录搬走就是卸载干净。素材按类型分目录：**图片一律放 `res/`**
（脚本里用 `lv.image('watch/apps/<名字>/res/x.png')` 这样的设备路径引用），音频放
`audio/`，片源放 `clips/`。**每个应用还必须在 `res/` 下放一个 `logo.png`**，它就是
这个应用的图标（见 2.1）。**热加载**：拷进
`fs_win32/watch/apps/`（或删掉其中一个目录）不用重新编译，也不用重启模拟器，
应用列表开着的时候一秒内就会多出 / 少掉那个图标：

```
fs_win32/
└── watch/
    ├── apps/
    │   ├── weixin/main.js      微信（res/logo.png 是它的图标）
    │   ├── map/main.js         地图导航（res/logo.png）
    │   ├── meituan/main.js     美团（res/logo.png）
    │   ├── douyin/main.js      抖音（res/logo.png）
    │   ├── music/main.js       音乐（带 PNG 封面、滚动列表、手势、真实声音）
    │   │   ├── res/            logo.png + cover1..4.png (176×176) / thumb1..4.png (48×48)
    │   │   └── audio/          8 首循环曲目（WAV，16 kHz 单声道，见 3.6）
    │   ├── video/main.js       视频（MP4 / MPEG-TS，画面进 lv.canvas，声音走喇叭）
    │   │   ├── res/            logo.png
    │   │   └── clips/          demo.mp4 / demo.ts（3 秒素材，见 3.7）
    │   ├── gifdemo/main.js     GIF 演示（四个 lv.gif() 动画，素材见 3.3）
    │   │   └── res/            logo.png + spin/beat/bounce/wave.gif（88×88）
    │   ├── encoder/main.js     表冠（旋转编码器）演示（无 logo，用 @icon 字形）
    │   └── longpage/main.js    长页：一整页文章式内容，跟手 / 惯性 / 表冠步进
    ├── faces/                  JS 主界面的索引目录（sys_home_index_dir 注册的）
    │   ├── astronaut/main.js   太空人（res/ 空，纯元件绘制）
    │   ├── wuji/main.js        无极（res/ 空）
    │   ├── aurora/main.js      极光（res/ 空）
    │   ├── classic/main.js     经典（res/ 空）
    │   ├── gilded/main.js      金表（res/ 空）
    │   ├── quick/main.js       应用（点图标直接进小程序；res/ 空）
    │   └── speed/main.js       极速（res/ 空）
    └── home.cfg                选中的主界面（运行态，可删）
```

每个小程序 / JS 主界面的目录里都有 `res/`，图片只能放这里。JS 主界面目前都是
纯元件绘制，`res/` 是空的；哪天要加图，直接往里丢就行。

### 2.1 应用图标：`res/logo.png`

**规则：每个 JS 小应用都必须在自己的 `res/` 下放一个 `logo.png`。** 它是这个应用的
图标，凡是显示应用入口的地方都用它——启动器网格（右拉）、JS 主界面上的应用图标
（比如 `faces/quick` 那一圈的五个入口）都是同一张图。

- 尺寸 52×52、圆角方块、四角透明（启动器磁贴上的图片槽位就是 52×52）；
- 放在 `<应用目录>/res/logo.png`，**不要**塞进 `main.js` 旁边或 `main.js` 里；
- 框架用 `sys_apps_logo()` 把入口路径（`…/main.js`）换成图标路径并检查文件是否存在，
  产品代码拿它去 `sys_ui_image()` 画图；
- 少了这个文件不会报错，启动器会**退回**脚本头部的 `// @icon 微` 字形 + `@color`
  底色（扁平的单文件应用 `watch/apps/foo.js` 没有自己的目录，永远走退路）；
- 示例图标由 `python -I tools/scripts/gen_app_logos.py` 生成（微信双气泡、抖音音符、
  美团袋鼠、地图定位针、音乐八分音符、视频播放三角——**照着各家风格的近似图，不是
  官方素材**，官方 logo 有商标版权）。想换官方图，直接覆盖同名的 52×52 PNG，代码
  不用动。

```bat
xcopy /E /I  我的小程序  fs_win32\watch\apps\我的小程序
xcopy /E /I  我的主界面  fs_win32\watch\faces\我的主界面
```

**JS 主界面和 JS 小程序一样是热安装的**：拷进 `fs_win32/watch/faces/`（或删掉）
之后，长按主界面打开选择器，链表就在那一刻重新加载，新目录立刻出现（或消失）；
不用重新编译，也不用重启模拟器。内置 C 主界面是产品代码，要新增得写一份
`sys_home_t` 并在 `watch.c` 里注册（见 1.1）。注意扫描只认
`sys_home_index_dir()` 给出的那一个目录，放在 `apps/` 里的脚本不会出现在主界面
选择器里，反之亦然。

只有一个文件、没有素材的小程序也可以直接放 `fs_win32/watch/apps/我的小程序.js`，
扫描时两种形式都认（有 `main.js` 的子目录优先按目录处理）。

启动时会扫描 `watch/apps` 并打印数量：

```
[sys] 4 mini-program(s) installed in watch/apps
```

热加载怎么做的：`tiles_rebuild()` 每次重建网格时算一个目录签名
（`apps_dir_sig()`，对 `fs_list()` 返回的每个名字做 FNV-1a，文件再加上大小，
子目录则把里面一层也算进去），存在 `g_apps_sig` 里。
左边缘页的 `tick()` 钩子在**页面可见、手指没按着**的时候每秒重算一次签名，
变了就 `tiles_rebuild()` 重画——日志会打印
`[page] watch/apps changed, rebuilding the app grid`。所以：

- 列表开着时加 / 删 / 改（大小变化）小程序，约 1 秒内图标出现或消失；
- 手指正按在网格上时不动手，等松手后那一秒再刷新（重建网格会删掉被按住的
  控件，LVGL 会发 `PRESS_LOST`，手势就收不到 `RELEASED` 了）；
- 应用列表每次打开（`on_show` 钩子）都会重算一次签名，所以哪怕热加载没赶上，
  退回列表再进来也一定是新的。

> 注意只改文件内容、大小不变（比如 `aa` → `bb`）时签名不变，列表不会刷新；
> 而且小程序是**启动时才读文件内容**的，所以改了内容要退出再重新打开那个应用
> 才会生效。改名字或改长度都会触发刷新。

列表最多显示 12 个（`WATCH_APP_MAX`），多的从 `fs_list()` 的顺序里截断。

### 2.2 文件头（manifest）

入口脚本开头的 `// @xxx` 注释是安装信息，宿主用它画图标：

```js
// @name 音乐          显示在图标下方的名字（缺省用目录名 / 文件名）
// @color 0x07c160     图标圆圈的背景色，0xRRGGBB 或 #RRGGBB
// @icon 音           图标里的一个字（缺省取名字第一个字符）
// @resident 1         帧应用：隐藏后台后继续运行（见 2.4）
```

没有 manifest 也能运行：目录型小程序用目录名，单文件小程序用去掉 `.js` 的
文件名，颜色用默认蓝 `0x3d8bfd`。不加 `@resident` 就是老式阻塞脚本，隐藏后台
等于结束。

### 2.3 `sys.onBack`：把返回键留给自己

**返回键归应用决定，框架只提供询问框。** 宿主标题栏的 **返回** 键（以及从左边缘
起手的右滑）走 `app_back()` → `sys_apps_request_exit()`，规则只有三条：

| 应用做了什么 | 结果 |
|---|---|
| `sys.onBack(fn)` 返回 `true` | 应用自己处理了（例如微信从聊天页退回会话列表） |
| 在 `fn` 里调了 `sys.askBack()` | 框架弹 **结束应用 / 隐藏后台**，等用户选（调用后应 `return true`） |
| 两者都没有 | **默认结束应用** —— 框架不替应用猜 |

```js
sys.onBack(function () {
  if (detailOpen) { closeDetail(); return true; }   // 先弹掉自己的详情页
  sys.askBack();                                    // 再问用户
  return true;
});
```

C 应用要自定义两个答案的动作时用 `sys_ui_app_ask_background(on_exit, on_hide)`；
框架自己的标准询问框是 `sys_apps_ask_exit()`（`sys.askBack()` 就走它）。

### 2.4 后台运行：结束应用还是隐藏后台

按返回键后宿主弹一个对话框（点空白处取消，小程序继续运行）：

- **结束应用**：脚本的帧回调、控件、屏幕、喇叭/视频设备一起释放。
- **隐藏后台**：**应用并没有停**。只是把它的那块屏幕从面板上取下来——逻辑、计时、
  数据更新、声音都照旧跑，屏幕交回框架。应用在控制中心的图标行里留一个
  图标（带绿点表示它的声音还在响），点一下就回到前台，看到的是**跑到了哪一步**
  的实时画面，不是重新开始。

**落点：回到进入应用之前站的地方。** 框架在应用接管面板时（`edges_park()` →
`app_origin_capture()`）记下来源，两个答案都按它恢复（`app_origin_restore()`）：

| 进来之前在哪儿 | 返回（两种答案）之后 |
| --- | --- |
| 应用列表 / 控制中心 / 通知（三个边缘页面） | 主界面 —— 边缘页面是临时层，收起后不重新拉开 |
| 一级页面某一页（`g_page_idx > 0`） | 滑回那一页；页里的应用顺手接回页内视图 |
| 开机就启动、没有来源 | 产品指定的落点（`sys_page_set_return()`，手表是应用列表） |

隐藏后台时如果那一页正是一级页面而且应用还活着，它的控件树会从全屏屏幕搬回页里
（`deck_js_attach_page()`）——否则用户回到那一页看到的是一张空页。

这两条都走标准框架 `third_party/os_port/js/js_background_service.c`，框架只提供
“建屏幕 / 收屏幕 / 桌面上的图标 / may_sound() 仲裁”这几个钩子，框架自己不认识
任何具体应用。

#### 帧应用的写法（`// @resident 1`）

隐藏后还应该继续运行的小程序，在文件头加一行 `// @resident 1`，并把原来的
`while (!sys.exited()) { ...; lv.update(); os.sleep(50); }` 换成一个帧回调：

```js
// @name 我的应用
// @color 0x3d8bfd
// @icon 我
// @resident 1

var lbl = lv.label('心率 -', 40, 80);
lv.set_text_color(lbl, 0xf2f6ff);

// 顶层只跑一次：建界面、读初始数据。
// 之后框架每隔 500ms 调一次这个函数，前台后台一样。
sys.frame(function (dt) {
  lv.set_text(lbl, '心率 ' + sys.hr());
}, 500);

// 可选：回到前台时补画一次（后台期间框架旁路了 lv.* 的写操作）
sys.onShow(function () { lv.set_text(lbl, '心率 ' + sys.hr()); });
```

- `dt` 是上一帧到这一帧的毫秒数（隐藏期间也连续），计时用 `dt` 或 `os.uptime()`
  都行；
- 帧周期最小 16ms；`sys.frame()` 必须在顶层注册一次（重复注册会替换）；
- **没注册 `sys.frame()` 的脚本按“一次性脚本”处理**：顶层跑完就结束（日志里
  出现 `registered no frame, leaving`）。老式的阻塞脚本仍然能跑，只是隐藏 =
  结束（见下）；
- 同时运行的小程序最多 **6 个**（`JS_BG_MAX_APPS`）：一级页面会在空闲时把左右
  各两页（半径 2）预加载成暂停状态，四个预加载加上用户正在用的应用才装得下；
  再开一个会先按最久没用的顺序结束**预加载起来、还没人用**的那一个，实在没有
  才动真正的后台应用。

#### 框架是怎么保证“后台真的在跑”的

JerryScript 每个进程只有一个引擎（一份全局上下文、一个堆），同一瞬间只能执行
一个脚本——所以并发靠**协作式调度**：框架在两个“泵”里轮流调用每个应用登记的那
个帧回调：

```
框架主循环 (sys_task) ──┐
                          ├─ js_bg_pump(now) ── 对每个（前台/后台）应用：
主界面脚本 os.sleep 的 tick ─┘      enter(slot) → jerry_call(frame) → leave(slot)
```

- 主循环每圈调一次 `js_bg_pump()`；主界面脚本在跑的时候主循环被它占着，于是
  `os.sleep()` 里也调一次同一个泵——主界面照常走，后台的帧也不会断；
- 每个应用有自己的槽位（slot）和上下文：句柄表按 owner 打标签，`lv.*` 的句柄、
  `sys.onBack/show/hide` 回调、音频/视频的脚本级状态都是**每个应用一份**；
- 帧回调抛异常会计数，连续 3 次就结束该应用，不会让一个坏掉的脚本拖住其它；
- 每 10 s 日志打一行 `[bg] fg=<名字> apps=<n> frames=<n> 应用=帧数 ...`，这就是
  “隐藏后它还在跑”的直接证据。

#### 后台期间界面去哪了

屏幕对象**保留**（每个应用一块自己的 screen），只是不加载——不显示、收不到触摸。
后台期间框架把 `lv.*` 的**写操作**（set_text / set_pos / set_color / …）全部旁路，
但**创建/删除控件、注册回调、`lv.update()` 不受影响**：应用照样按自己的逻辑重画、
重组界面，只是画的都在那块看不见的屏幕上。回到前台时正常加载这块屏幕，再用
`sys.onShow` 补一次整页刷新即可。`lv.screen()` 永远返回**本应用自己的屏幕**，
后台应用拿不到主界面。

#### 音频通道：谁在响谁占（新增 focus 仲裁）

喇叭只有一个。帧应用各自跑自己的 `os.audio` / `os.video`，所以由框架仲裁。优先级
从高到低就三档：**屏幕上的应用（当它需要音频时）> 最近隐藏、还要用音频的那个后台
应用 > 其余应用**——最后这档只在跑数据，不出声。

| 谁 | 能不能出声 |
| --- | --- |
| 屏幕上的应用（需要音频时） | **优先**；它一出声音，后台的循环曲目 / 片源就被停掉 |
| 后台应用，屏幕上的应用不响（地图、还没到点的计时器） | 可以——音乐在后台继续放，不会被“切到地图”打断 |
| 后台应用，但最近隐藏的那个又要用音频并且正在响 | 不行——通道归那个应用，它就是这个通道上“最近关闭的应用”；别的后台应用照样跑帧、推进数据，只是 PCM 被丢掉 |
| 全都在后台，此刻没有声音在响 | 最近隐藏、还需要音频的那个接上（谁先出声谁占，直到它自己停） |

- 切换对用户不可见：被静音的后台应用**不重启、不回到开头**，它的解码/进度一直在
  推进（只是写不进喇叭），通道拿回来时从当前进度接着放——`adopt()` 接手正在播放的
  那条音轨，而不是从头 `play()`；

- `os.audio.play()` / `tone()` 在被仲裁拒掉时返回 `false`（不是抛异常），脚本可以
  据此把“静音等待”当正常状态处理；
- 视频片源的 PCM 在没拿到通道时**照样解码、照样抽走**（不抽会让解码器卡住画面），
  只是不写进喇叭——所以后台视频会继续放，只是没声音；
- 重试取数之前先问一句 `sys.audioFocus()`：`true` = 现在轮到本应用出声；
- 混音器是有格式的：只有拿到通道的应用才会调 `video_use_audio_format()` /
  `os.audio.play()` 去切采样率。被仲裁拒掉的应用不去动格式，所以不会出现“后台
  视频把前台音乐的采样率改掉、音乐变调/卡住”的情况；
- 判断“还在响”带 1.5 秒宽限（`BG_SOUND_HOLD_MS`，和前台那套 `FG_QUIET_MS` 同理）：
  循环曲目在驱动补数据的那一拍队列是空的，不能当成“停了”。

```js
// 后台也可能被别的应用抢走通道：拿回来时接着放
if (sys.audioFocus && !sys.audioFocus()) {
  return;                       // 这一帧不出声，先把界面和数据推进
}
```

#### 旧式的阻塞脚本（兼容）

没有 `// @resident 1` 的脚本仍然按老办法跑：`while (!sys.exited())` +
`lv.update()` + `os.sleep()`。它一旦“隐藏后台”就等于被结束——脚本在下一个检查点
被中止，宿主只保留原生侧的会话（`sys_sessions.c`，最多 8 个，按最近隐藏排序）。
这类会话需要自己用 `sys.background()` / `sys.resume()` 传递续播状态：

```js
if (sys.background) {
  sys.background(songIdx + '|' + Math.floor(posMs));
}
var resumed = sys.resume();      // "" 表示这次不是从后台回来
```

视频、音乐的旧兼容路径（宿主持有的循环 WAV、后台 tick 替已中止的脚本泵 PCM、
片源冻结/解冻、`playlist` 自动换片等）也还在 `sys_sessions.c` 里，只是新写的
小程序都用帧模型，用不到它们了。

### 2.5 `sys.onEncoder`：表冠（旋转编码器）

手表上的表冠在模拟器里是**鼠标的滚轮**（滚 = 转，滚轮按下 = 按键）。设备在
BDD 总线上（`/vbus/encoder`，见 `docs/BDD_LCD.md` 4.4），框架轮询它，按**和
触摸一样的规矩从里到外冒泡**：

```
屏幕上那个小程序  sys.onEncoder()            返回 true = 交还
当前页面（C）     sys_home_t.encoder /
                  sys_page_t.encoder /
                  sys_deck_app_t.encoder     返回 true = 交还
框架             转动 = 左右切换一级界面
```

谁返回 `false`（或干脆不返回）就到此为止：框架什么都不做。返回 `true` 才
继续往外走，直到框架——框架接住的一次转动就是**翻到相邻的一级界面**
（右转下一页、左转上一页，环形，越过末端也继续翻）。

```js
sys.onEncoder(function (type, delta, heldMs) {
  if (type === 'rotate') { volume += delta; }      // 正 = 顺时针 / 向前
  if (type === 'click')  { toggle(); }             // 短按，300 ms 后确认
  if (type === 'double') { skip(); }               // 两下短按
  if (type === 'long')   { hold(heldMs); }         // 每秒一次：1000, 2000, ...

  return true;       // 交还框架：转轮同时也会翻一级界面
  // return false;   // 这个应用消费掉，框架不动（不写 return 等于 false）
});
```

| `type` | 什么时候来 | `delta` / `heldMs` |
|---|---|---|
| `"rotate"` | 转过几格（一次读取内的同向转动合并） | `delta` = 格数，正 = 顺时针 / 向前 |
| `"down"` / `"up"` | 按下 / 松开，**立刻**给 | 0 |
| `"click"` | 短按，且连击窗口（300 ms）里没有第二下 | 0 |
| `"double"` | 两下短按，间隔不超过 300 ms | 0 |
| `"long"` | 按住期间每 1 s 一次 | `heldMs` = 已经按住的毫秒数 |

- `click` 比 `up` 晚最多 300 ms（要等连击窗口）；要“按下去”的即时反馈用
  `down` / `up`；
- 两下短按只产生一个 `double`，不会先来一个 `click`；
- **只有屏幕上的应用收得到**：进后台、退出、换一级页面之后事件就断了，
  换屏幕时队列会被清空，按下 / 松开不会跨屏。
- C 主界面 / 边缘页面 / C 一级页面用 `sys_home_t.encoder` /
  `sys_page_t.encoder` / `sys_deck_app_t.encoder` 注册同一套回调（签名
  `int (*)(int type, int32_t delta, uint32_t held_ms)`，事件码见
  `SYS_ENCODER_*`），返回值语义相同。
- 只有常驻小程序（`// @resident 1`）能注册，和 `sys.frame()` 一样。
- 框架只在**一级界面本身是当前视图**时翻页（应用全屏、边缘页面、主界面
  选择器前面时不翻）；落点动画、屏幕切换、手指按着的时候到来的一格忽略。
- **表冠不参与边缘页面 / 主界面选择器**：左 / 下 / 上三块页面和选择器只有
  触摸手势能拉出来，编码器永远不会打开它们（框架只动分页器）。
- JS 主界面脚本运行时独占 UI 任务（见 1.3），框架主循环不转，表冠要等
  脚本停下之后才恢复处理；C 主界面和一级页面不受影响。

**转动反向防抖。** 编码器（模拟器里就是滚轮）顺着一个方向转的时候，偶尔会
蹦出一格反方向的噪声 —— 往下滚突然识别到一次"往上回滚"。框架在
`sys_encoder.c` 里过滤它，产品通过 `sys_framework_config_t.encoder_debounce_ms`
给**防抖系数**（窗口长度，毫秒；0 = 默认 `SYS_ENCODER_DEBOUNCE_DEFAULT_MS`，
目前 120）：

- 同向的一格：立刻放行（不攒、不延迟）；
- 反方向、且距上一次接受的转动**不足窗口**：当噪声丢掉；
- 反方向、但已经隔了窗口：用户真的要反向，照常放行并改向；
- 窗口越大越不容易被反跳干扰（真实反向也要等这么久才认），越小越跟手；
  传 1 基本等于不防抖；
- 只作用于转动。按下 / 松开 / 单击 / 连击 / 长按立刻走，不经过它；
- 运行期也可以调 `sys_encoder_set_debounce(ms)`（框架内部接口，产品一般只在
  配置里给一次）。手表示例在 `app/watch/watch.c` 里显式写了一个值；
- 启动日志里有生效值：`[enc] rotary encoder ready (... reverse debounce N ms)`。

**列表 / 长页的步进怎么滚。** 不要自己算像素，用框架提供的两个同名接口：
C 的 `sys_ui_encoder_scroll(scroll, detents, stepPx, reverse)`、脚本的
`lv.scroll_step(h, detents[, stepPx[, reverse]])`。它们都是**有界**（到顶 /
底停住，不会滚出内容留下空白）+ **缓停动画**，步进速度和方向是每个列表 /
长页自己的配置：

```c
/* deck_long_page.c：一格 120 px，正转往下 */
#define LP_STEP     120
#define LP_REVERSE  0
sys_ui_encoder_scroll(g_scroll, delta, LP_STEP, LP_REVERSE);
```

```js
/* longpage/main.js：一格 120 px，想反向就把 REVERSE 改成 true */
var STEP = 120, REVERSE = false;
lv.scroll_step(list, delta, STEP, REVERSE);
```

（通知页一格 58 px、音乐列表一格 68 px；`stepPx` <= 0 时用默认 64。）

完整示例见 `fs_win32/watch/apps/encoder/main.js`（应用列表里的「编码器」）。

---

## 3. 小程序能用的 JavaScript API

### 3.1 宿主对象 `sys`

前 8 个是**手表产品**注册进来的取值函数（`app/watch/watch_sensors.c` →
`sys_bindings_add_number()`）；框架本身只提供 `sys.time()` 之后的那部分。产品没
注册的名字在脚本里就是 `undefined`，框架不会替它编一个值。

| 调用 | 返回 |
|---|---|
| `sys.hr()` | 心率 bpm |
| `sys.spo2()` | 血氧 % |
| `sys.steps()` / `sys.stepGoal()` | 今日步数 / 目标步数 |
| `sys.calories()` | 今日消耗千卡 |
| `sys.sleep()` | 昨夜睡眠（分钟） |
| `sys.stress()` | 压力值 |
| `sys.battery()` | 电量 % |
| `sys.time()` | `"09:41"` |
| `sys.sec()` | 秒 `0..59` |
| `sys.date()` | `"11月11日 星期三"` |
| `sys.notify(text)` | 在应用上方弹一个 2.5 s 的 toast（中文自动按 UTF-8 截断） |
| `sys.onBack(fn)` | 注册返回键处理，见 2.3 |
| `sys.askBack()` | 在 `sys.onBack` 里调：请框架弹 **结束应用 / 隐藏后台**，见 2.3 |
| `sys.frame(fn[, periodMs])` | **帧应用**：注册帧回调，之后框架每 `periodMs`（默认 33，最小 16）毫秒调一次 `fn(dt)`，前台后台都一样。见 2.4 |
| `sys.onShow(fn)` | 回到前台时调用（后台期间 `lv.*` 的写被旁路，回来在这里补画一次） |
| `sys.onHide(fn)` | 转入后台时调用（可用来记一笔“最后到哪儿了”，状态本来就在脚本里，不是必须） |
| `sys.onEncoder(fn)` | **表冠**：`fn(type, delta, heldMs)`，`type` 是 `"rotate"` / `"down"` / `"up"` / `"click"` / `"double"` / `"long"`；返回 `true` 交还框架（转动 = 翻一级界面），`false` 消费，见 2.5 |
| `sys.audioFocus()` | `Boolean`：现在轮到本应用出声吗（别的应用占着喇叭时为 `false`，见 2.4） |
| `sys.background(state)` | **旧式阻塞脚本用**：隐藏后台前把状态（字符串，≤127 字节）交给宿主，见 2.4 |
| `sys.resume()` | **旧式阻塞脚本用**：从后台被点回来时返回上次的 `sys.background()` 内容，否则 `""` |
| `sys.open(name)` | **主界面专用**：离开主界面，打开应用列表或启动一个小程序（名字见 1.3）；没有主界面在跑时抛 `TypeError` |
| `sys.exit()` | 请求退出（帧应用调用后由框架结束；阻塞脚本可旁观 `sys.exited()`） |
| `sys.exited()` | 用户按了返回键或调用了 `sys.exit()` 时为 `true`（帧应用一般不查它，框架会结束掉） |

### 3.2 绘图对象 `lv`

| 调用 | 说明 |
|---|---|
| `lv.init()` | 初始化 LVGL + 显示器（幂等） |
| `lv.update()` | 跑一次 `lv_timer_handler()`，返回建议等待毫秒数；**必须循环调用**，否则界面不刷新、也收不到点击 |
| `lv.label(text, x, y)` | 建标签，返回句柄（整数） |
| `lv.button(text, x, y)` | 建按钮，返回句柄 |
| `lv.panel(x, y, w, h, rgb[, radius])` | 纯色圆角方块，主界面里拼图形的积木；`rgb < 0` 是透明。默认不接收点击、不滚动 |
| `lv.image(path, x, y[, w, h[, radius]])` | 从设备文件系统画 PNG（见 3.3）；给了 `w, h` 就拉伸，圆角只在**不缩放**时生效 |
| `lv.gif(path, x, y[, w, h[, radius]])` | 从设备文件系统播放 GIF 动画，参数同 `lv.image`；由 GIF 自带的帧延时可驱动（`CONFIG_GIF`，关掉时这个函数不存在） |
| `lv.set_gif(h, path)` | 换掉某个 `lv.gif` 的动画（`lv.set_image` 换不了） |
| `lv.canvas(x, y, w, h)` | RGB565 画布，交给 `os.video` 播视频（见 3.7）；**会盖住压在它上面的控件** |
| `lv.scroll(x, y, w, h[, rgb[, radius]])` | 带裁剪的滚动容器，内容比它高时跟手上下滚、松手带惯性 |
| `lv.arc(x, y, size, width, rgb, rgb_bg)` | 一圈进度环，`lv.set_value(h, 0..1000)` 填 |
| `lv.parent(h)` | 之后创建的控件挂到 `h` 下（`0` = 当前屏幕的根），用来分页 / 放进滚动容器 |
| `lv.screen()` | 当前活动屏幕的句柄——手势必须绑在它上面（见 3.4） |
| `lv.set_text(h, text)` | 改文字（文字没变时**不重建**缓冲，循环里可以放心每秒调） |
| `lv.set_image(h, path)` | 换掉 `lv.image()` 的图（路径规则同 `lv.image`） |
| `lv.set_pos(h, x, y)` / `lv.set_size(h, w, h)` | 位置 / 尺寸 |
| `lv.align(h, "center" \| "top_mid" \| … [, dx, dy])` | 按父对象对齐，省得自己算坐标 |
| `lv.set_font(h, 14 \| 20 \| 28 \| 48)` | 字号，用 Montserrat（数字/英文） |
| `lv.set_font(h, "cjk16" \| "cjk22")` | 用宿主注册的两套中文字体（第 5 节）；不调则继承 16 px |
| `lv.set_color(h, 0xRRGGBB)` | 背景色（也会变成不透明） |
| `lv.set_gradient(h, 0xRRGGBB[, "ver"\|"hor"])` | 双色渐变，另一种颜色是当前背景色 |
| `lv.set_text_color(h, 0xRRGGBB)` | 文字色（会向下继承给子标签） |
| `lv.set_border(h, width, 0xRRGGBB)` | 描边 |
| `lv.set_radius(h, r)` | 圆角半径（`w/2` 就是圆） |
| `lv.set_opa(h, 0..255)` | 整体不透明度（连同子控件） |
| `lv.set_scale(h, percent)` | 以中心缩放，100 = 原大；按下放大到 106 是很好的“按下去”反馈 |
| `lv.set_hidden(h, on)` | 显示 / 隐藏（不删除；隐藏的控件不接收触摸） |
| `lv.set_value(h, 0..1000)` | 进度环 / 进度条的值 |
| `lv.scroll_to(h, x, y)` | 直接跳到滚动容器的某个位置 |
| `lv.scroll_by(h, dx, dy[, anim])` | 在当前位置上挪：**有界**（滚到顶 / 底停住，不会滚出内容留下空白），默认带**缓停动画**（第 4 个参数传 `false` 则直接跳）。符号同 LVGL：`dy < 0` 往下滚 |
| `lv.scroll_step(h, detents[, stepPx[, reverse]])` | **表冠步进**：一格滚 `stepPx` 像素（默认 64），`reverse` 为真时反向；有界 + 缓停。每个列表 / 长页自己设速度和方向，C 版是 `sys_ui_encoder_scroll()` |
| `lv.set_width(h, w)` | 只改宽度；配给会换行的段落标签用（高度按内容自动撑开） |
| `lv.set_angle(h, deg[, px, py])` | 顺时针旋转 `deg` 度（0 = 原方向），绕控件的 `(px, py)` 点转，默认控件中心；主界面指针就是一根细面板绕自己的下端正转。`deg` 可以是小数，内部按 0.1° 输出，所以秒针能「无极走」——每帧把毫秒也算进角度即可 |
| `lv.set_clickable(h, on)` | 让面板接收点击（`lv.panel()` 默认不接收，手势会穿过去） |
| `lv.on(h, "click", fn)` | 事件回调，支持 `click` / `press` / `release` / `long` / `change` / `gesture` |
| `lv.gesture()` | 在 `gesture` 回调里返回方向：`"up"` / `"down"` / `"left"` / `"right"` |
| `lv.del(h)` | 删一个控件 |
| `lv.clear()` | 删掉脚本建在当前屏幕上的所有控件（整屏重绘时用） |

`lv.*` 建的控件都挂在**当前活动的屏幕**上：小程序是 `y ≥ 56` 的标题栏下方区域，
主界面是整块 466 × 466 圆屏（自己画背景，自己摆位置）。句柄是小整数，引擎销毁后
自动失效，不需要手动清理。帧应用的屏幕在后台也保留着（见 2.4），`lv.screen()`
永远返回它自己那块；后台期间上表中所有**写**操作都被框架旁路（不报错、直接返回），
控件创建/删除和回调注册照常。

### 3.3 图片：`A:` 盘

`lv.image()` / `lv.set_image()` 的路径是**设备文件系统**里的相对路径，不需要
写盘符；绑定会补上 `A:`：

```js
var IMG = 'watch/apps/music/res/';
var cover = lv.image(IMG + 'cover1.png', 145, 67, 176, 176, 88);
```

这条路径由 `third_party/os_port/lvgl/lv_port_fs.c` 注册的 LVGL 文件系统驱动
解析，底层就是 `port/fs`（模拟器上是 `fs_win32/`，板子上是挂载点），所以图片
和 `.js` 一样是**真文件**，拷进去就能用，不用编译进固件。C 侧（页面、主界面）
用 `sys_ui_image(parent, "watch/apps/…/res/x.png", …)`，它也接受不带盘符的路径、
自己补 `A:`。注意：

- 需要 `LV_USE_LODEPNG`（`lv_conf.h` 已打开），只支持 PNG（不做缩放解码）；
- 解码结果进 LVGL 的图片缓存（`LV_CACHE_DEF_SIZE`，这里 1 MB）。**不要设成 0**
  ——那样每帧重绘都会重新解码一张 176×176 的 PNG，CPU 直接跪。一张 176×176 的
  ARGB8888 贴图约 124 KB，所以板子上要把这个上限按实际内存调小（或者只在需要
  时换图）；
- 圆角裁剪只在**没有变换**的图上有用：想让封面是圆的，就把图片按原始像素尺寸
  摆放（`w, h` 和 PNG 一样大），不要用 `LV_IMAGE_ALIGN_STRETCH` 去缩放；
- 想自己生成示例素材，跑 `python -I tools/scripts/gen_music_art.py`（4 倍超采样出的
  四张专辑封面 + 缩略图）；应用图标是 `python -I tools/scripts/gen_app_logos.py`
  （见 2.1）。

**GIF 动画**（`CONFIG_GIF`，默认开）走同一套路径规则，帧率由 GIF 每帧自带的
延时可驱动，不需要谁去 tick：

```js
var spin = lv.gif('watch/apps/xx/res/loading.gif', 170, 170);       // 原始尺寸
var big  = lv.gif('watch/apps/xx/res/loading.gif', 120, 130, 100, 100, 18); // 拉伸 + 圆角
lv.set_gif(big, 'watch/apps/xx/res/other.gif');                     // 换一个动画
```

C 页面用 `sys_ui_gif(parent, path, x, y, w, h, radius)`，参数含义和
`sys_ui_image()` 一样。要点：

- 每个 gif 控件占一块**自己的**帧缓冲（默认 ARGB8888）：132×132 是 70 KB，
  176×176 是 124 KB，而且不进 `LV_CACHE_DEF_SIZE` 那个缓存，用完要
  `lv.del()`；
- 要透明背景就用带透明索引的 GIF（解码器按 ARGB8888 出图，透明区不画）；
  不需要透明、又要省一半内存的，C 侧可以先 `lv_gif_set_color_format(obj,
  LV_COLOR_FORMAT_RGB565)` 再设源（框架的 `sys_ui_gif()` 已经是设完源的，
  要换格式得自己 `lv_gif_set_src()` 重来一次）；
- 脚本里不要用 `lv.set_image()` 去换 gif 的图——那只换位图源，帧定时器还在
  按旧动画跑，用 `lv.set_gif()`；
- 关掉这个功能：`make -f Makefile.mingw GIF=0`。这时 `lv.gif` / `lv.set_gif`
  根本不存在（脚本调用报 “Expected a function”），C 的 `sys_ui_gif()` 返回
  `NULL`——产品代码不用写 `#if`。

### 3.4 手势：绑在 `lv.screen()` 上

LVGL 给每个“有父对象”的控件都开了 `LV_OBJ_FLAG_GESTURE_BUBBLE`，所以
`LV_EVENT_GESTURE` 会沿着父链一路冒泡，最后落在**屏幕**上——绑在被按的那个
面板或页面上收不到。正确写法：

```js
lv.on(lv.screen(), 'gesture', function () {
  var g = lv.gesture();          // "up" / "down" / "left" / "right"
  if (g === 'up') { /* 打开列表 */ }
});
```

两个前提：

- 手指下面得有个**可点中的**控件当起点（屏幕上的空白处也要垫一块
  `lv.set_clickable(bg, true)` 的背景板），否则 LVGL 根本不会开始手势识别；
- 已经在**滚动容器**里的滑动会被当成滚动消费掉，不会再变手势——所以列表页的
  “下拉返回”要从列表外面（标题下面 / 两侧留白）滑，列表里面是滚动。

小程序里的横向手势归小程序自己：框架只认**左边缘起手**的右滑为返回（见第 1 节
的手势表），所以视频的左右滑快进快退可以绑在整块屏幕上；上下滑同理，从来没有被
框架截走过。

### 3.5 系统对象

```js
console.log('hello');          // 打印到控制台
os.uptime();                   // 启动以来的毫秒数（单调递增）
os.sleep(100);                 // 让出 CPU 100 ms（会唤醒看门狗）
os.engine();                   // "JerryScript 3.0.0"
new Date(); Date.now();        // 墙钟时间（BSP 提供 Unix 毫秒 + 时区）
os.audio.play(...);            // 喇叭（见 3.6）
```

### 3.6 声音：`os.audio`

声音是唯一走 BDD 设备的小程序 API：`os.audio` 背后是虚拟总线上的
`/vbus/speaker`（PC 模拟器里就是声卡，见 [BDD_SPEAKER.md](BDD_SPEAKER.md)）。
脚本只给**设备文件系统里的 WAV 路径**：

```js
os.audio.available();                        // 喇叭可用吗（首次调用时打开设备）
os.audio.play('watch/apps/music/audio/star.wav');        // 播放一遍
os.audio.play('watch/apps/music/audio/star.wav', true);  // 循环播放
os.audio.stop();                             // 停掉
os.audio.tone(880, 150);                     // 蜂鸣音 880 Hz / 150 ms
os.audio.busy();                             // 还在响吗
os.audio.volume(60);                         // 0..100，返回当前值
```

`play()` 是**异步**的，返回时声音还在播。循环播放（第二个参数 `true`）靠驱动在
队列快空时重新排队，而驱动只在有人调用 `busy()` / `stop()` 时才检查——所以
UI 循环里要**每帧调一次 `os.audio.busy()`**（音乐小程序就是这么做的），否则
只响一遍。没有声卡 / 文件不存在时 `play()` 返回 `false`，脚本不抛异常，
小程序自动静音运行。

帧应用的帧回调在后台照跑，所以 `os.audio.busy()` 这条补数据链不会断。喇叭归谁
由框架的 **focus 仲裁**决定（见 2.4）：没轮到自己时 `play()` / `tone()` 直接返回
`false`（不抛异常），脚本可以 `sys.audioFocus()` 先看一眼再决定是“静音等”还是
“从头重放”。音乐小程序的写法就是这样：丢通道 → `muted = true` + `stop()`（脚本、
进度、界面都继续跑）；拿回通道 → 从当前进度重新 `play()`，进度条不归零。

曲目本身是 `tools/scripts/gen_music_audio.py` 生成的两小节循环（16 kHz 单声道 s16，
每首 3.7–6.7 秒，首尾样本为 0 所以循环接缝不“咔”），想换歌直接往
`watch/apps/music/audio/` 里放任意 16-bit PCM WAV 即可，不用重新编译。

### 3.7 视频：`os.video`

视频小程序（`video/main.js`，图标“视”）把画面画进 `lv.canvas()`，声音由
`os.video` 自己送进 `/vbus/speaker`——就是 3.6 那台喇叭，脚本不用管。

```js
// @resident 1

var canvas = lv.canvas(33, 76, 400, 268);       // 画面最多这么大
os.video.playlist(['watch/apps/video/clips/demo.mp4']);
os.video.open(canvas, 'watch/apps/video/clips/demo.mp4');
// os.video.open(canvas, 'http://host:8000/live.ts');   // 直播流也是同一个调用

sys.frame(function (dt) {
  os.video.tick();          // 拷新帧 + 打脏标记 + 泵 PCM，每帧都要调
  var st = os.video.status();
  if (st.eos) { os.video.open(canvas, nextClip()); }
}, 16);
```

| 调用 | 说明 |
|---|---|
| `os.video.available()` | `/vbus/video` 能不能打开 |
| `os.video.open(canvas, path)` | 按画布尺寸等比缩放，打开并播放（`path` 可以是本地文件 / `http` / `rtsp`） |
| `os.video.tick()` | 播放循环的主力：拷帧 + 给画布打脏标记 + 把 PCM 补进喇叭 |
| `os.video.play()` / `pause()` / `seek(ms)` / `stop()` | 播放控制（直播流 `seek()` 返回 `false`） |
| `os.video.info()` | `{ width, height, srcWidth, srcHeight, duration, fps, audio }`（每次调用都向设备现问，不是 LOAD 时的快照） |
| `os.video.status()` | `{ position, duration, playing, eos, frames, audioBytes }` |
| `os.video.playlist([paths])` | 隐藏后台时照着这个顺序连播；`[]` 清空 |
| `os.video.path()` | 设备里现在放的是哪一段（没有则 `""`） |
| `os.video.close()` | 卸载片源，把设备交还 |

`video/main.js` 是**帧应用**（16ms 一帧），隐藏后台后帧照跑：解码、`os.video.tick()`
（画面没人看，PCM 照常泵进喇叭或按 focus 仲裁丢帧）、片尾按 `playlist()` 的顺序
自动打开下一段都不停。被点回来时画面还是刚才那一帧的下一帧——脚本先看
`os.video.path()`，还在放就直接 `open(canvas)` 挂画布接着走（`adopt()`），
设备已经收了（清单里每一段都打不开）才重新 `open(path)` 并从当前进度继续。

喇叭是共享的：另一个应用在前台出声时，后台片源的 PCM 会被**抽走丢掉**（不抽会
把解码器憋住）——画面照解，只是没声音，见 2.4 的仲裁表。

画布尺寸照 `info()` 量就好：`width/height` 是设备**实际**的输出尺寸，而设备
可能在 LOAD 之后因为流里真正的媒体类型到了再微调几像素（MPEG-TS 常见），所以
`GRAB` 遇到装不下的画布是**裁掉放不下的行列**而不是报错——差一两行时画面照
常出来，不会整块黑掉。

片源素材只有 3 秒，是因为仓库里不该放一大段录屏：`tools/video/mf_cut.c` 从长视频里
切一段（不重编码），`tools/video/mp4_to_ts.py` 再封成真正的 MPEG-TS。两段素材对应
`video/main.js` 里 `CLIPS` 的两个片子，想换成自己的素材直接替换文件就行。

画布**会盖住压在它上面的控件**（有帧在流动的时候），所以 `video/main.js` 把片名和
状态放在画布上方那一行，这也是写画布界面时最容易踩的坑——详见
[JS_PORT.md](JS_PORT.md) 第 10.5 节。

---

## 4. 小程序的运行模型

- 一个 wsnOS 任务同时拥有 LVGL 和小程序引擎（和 `app/test/js_ui_demo.c` 相同的单任务
  约定），所以脚本里直接操作控件**不需要任何锁**。
- 点击事件是在框架的 `lv_timer_handler()` 内部回调进来的，也就是在同一个任务里
  执行；回调进入的是**拥有那个控件的应用**的上下文。
- **帧应用的顶层只跑一次**（建界面、读初始状态、注册 `sys.frame()`），之后所有
  逻辑都在帧回调里。框架在主循环和主界面的 `os.sleep()` 两个泵里轮流调用每个应用
  的帧，前台后台一视同仁——这就是“隐藏后台后应用还在真跑”的机制（见 2.4）。
- **旧式阻塞脚本**（没有 `@resident`）仍然是 `while (!sys.exited()) { ...;
  lv.update(); os.sleep(50); }`，只是它不能真正进后台：隐藏即结束。
- **看门狗**：顶层脚本 15 s 不让出 CPU 会被强制中止；单个帧回调超过 250ms 也按
  一次异常计（连续 3 次结束该应用）。阻塞脚本正常写 `lv.update() + os.sleep()`
  可以无限运行。
- 退出分两层：
  1. 协作式：`sys.exit()` 或返回键置位 `sys.exited()`，脚本自己结束；
  2. 强制式：返回键在脚本不配合时用 `js_engine_request_stop()` 让 VM 在下一个
     安全检查点抛异常退出——脚本写死循环也不会卡住手表。

  帧应用的“隐藏后台”**不**走这两条：脚本不中止、引擎不关闭，只是不再加载它的
  屏幕（见 2.4）。

**主界面**用的还是老的阻塞模型，由框架在主界面页可见时启动、离开时停掉；主界面脚本
自己循环直到 `sys.exited()`，不需要注册返回键。它的 `os.sleep()` 顺带充当后台
帧的第二个泵。

最小可用的帧应用骨架：

```js
// @name 我的应用
// @color 0x3d8bfd
// @icon 我
// @resident 1

var lbl = lv.label('Hello', 40, 80);
lv.set_text_color(lbl, 0xf2f6ff);

sys.frame(function (dt) {
  lv.set_text(lbl, '心率 ' + sys.hr());
}, 500);
```

只想跑一次、画个静态页面的老式写法也仍然有效（不加 `@resident`、不注册帧，顶层
跑完就结束），只是“隐藏后台”对它等于“结束应用”。

---

## 5. 中文字体

LVGL 自带的 Montserrat 只有拉丁字母，所以本项目带了两套**子集字体**，用
`lv_font_conv` 从 Noto Sans SC（SIL OFL 1.1）生成：

```
sys_framework/fonts/lv_font_sys_16.c    正文（16 px，约 920 KB）
sys_framework/fonts/lv_font_sys_22.c    标题（22 px，约 1.5 MB）
```

它们只包含项目里实际用到的字，所以体积才可控。字体在 `sys_ui_init()` 里
通过 `lv_theme_default_init(..., &lv_font_sys_16)` 设为默认字体，**并且**
`make_screen()` 在 `lv_obj_remove_style_all()` 之后又把 `text_font` 显式设回
`lv_font_sys_16`——因为去掉样式后 LVGL 会退回 `LV_FONT_DEFAULT`
（Montserrat 14），中文就会变成方框。小程序里还可以按名字点名这两套字体：
`lv.set_font(h, 'cjk16')` / `lv.set_font(h, 'cjk22')`（宿主在启动小程序时用
`js_bindings_lvgl_register_font()` 注册），数字字号 `14 / 20 / 28 / 48` 仍然是
Montserrat。

**新增中文文案（往产品里加小程序 / C 主界面、或改框架文案）后要重新生成字体**：

```bat
python -I tools\scripts\gen_sys_fonts.py
```

（`tools/scripts/gen_sys_fonts.ps1` 是同一件事的 PowerShell 版本。）

脚本会把 `sys_framework/*.c|*.h`、`app/watch/*.c|*.h`（产品 C，例如内置主界面）、
`fs_win32/watch/apps/` 和 `fs_win32/watch/faces/` 下所有 `.js`（含子目录，也就是
每个小程序 / 主界面目录，包括注释）里的非 ASCII 字符收集起来，调用
`npx lv_font_conv` 生成两个字体文件；生成的是普通 `.c` 源码，**编译时不需要
node**。生成后重新编译即可。

> 注意：字体是子集，机器上没有的字会显示成方框。放新的中文小程序时记得跑一遍
> 上面的脚本；纯英文/数字的小程序可以直接安装。

---

## 6. 源码结构

```
sys_framework/                 系统框架层（与产品无关）
├── sys_interface.h      **对外唯一头文件**：启动 / 主界面 / 页面槽位 / 控件包 /
│                        小程序 / 会话 / 一级界面 / 时间 / 脚本取值 / 移植层，分 10 组声明
├── sys_os_hal.c/.h      移植层：now/sleep/log/flush/RTC/exit/task 一张函数指针表，
│                        每项转调平台无关的 wsn_* 接口（只有这一份实现）
├── sys_framework.c/.h   任务、主循环、tick、启动分发（公开部分在 sys_interface.h）
├── sys_page.c/.h        三个边缘页面的注册表（C 页面 / 小程序页面），与产品无关
├── sys_ui.c/.h          LVGL 框架：主界面层、三个边缘页面槽位、手势路由、控件包
├── sys_encoder.c/.h    表冠输入：打开 /vbus/encoder，把事件交给屏幕上那个应用
├── sys_apps.c/.h        扫描 fs 上的小程序、解析 manifest、加载/运行/回收
├── sys_home.c/.h        主界面注册表：内置节点 + 扫描索引目录，链表与 home.cfg
├── sys_deck.c/.h        一级界面链表：表头恒为主界面，之后是内置 C 应用页与常驻
│                        小程序；增删 / 调序 / home.cfg 多行持久化（见 1.6）
├── sys_sessions.c/.h    后台会话 + 音频通道仲裁
├── sys_bindings.c/.h    小程序里的 `sys` 对象 + 返回键分发 + 产品取值注册
├── sys_time.c/.h        时钟换算（sys.time / sys.date / sys.sec）
├── sys_fonts.h          两套子集字体的声明
└── fonts/               生成的字体 C 源码（lv_font_sys_16 / lv_font_sys_22）

app/watch/                    手表这个产品特有的 C
├── watch.h            产品定义：尺寸 / 圆方 / 标题 / 任务参数 / 存储路径
├── watch.c            `wsnOS.exe watch` 入口：填 sys_framework_config_t、注册内置主界面
│                      与 JS 主界面索引目录、注册三块页面与传感器取值，然后
│                      sys_framework_run()
├── watch_homes.h      内置主界面的声明（clock / health / calendar）
├── faces/             内置 C 主界面，一个主界面一个 .c
│   ├── home_clock.c     时钟：大号时间、日期、步数与电量（不阻塞）
│   ├── home_health.c    健康：实时心率 + 血氧 / 消耗 / 睡眠 / 压力四张卡片
│   └── home_calendar.c  日历：大号日期 + 当月月历（今天带圆底高亮）
├── watch_pages.h      三块页面的声明（watch_mini_apps_page 等）
├── watch_deck.h       内置 C 一级页面的声明
├── deck_apps.c        内置 C 一级页面：计时器（build / show / tick）
├── deck_long_page.c   内置 C 一级页面：长页（整页内容 + 可配的步进速度 / 方向）
├── watch_settings.h   控制中心「设置」入口的声明
├── settings.c         设置列表卡 + 一级页面编辑器（增删 / 调序，写 home.cfg）
├── watch_sensors.c/.h 产品侧传感器：打开 /vbus/sensors，把 8 个值注册成 sys.<name>()
├── mini_apps.c        左边缘页面：应用网格、启动小程序、空状态、热加载
├── messages.c         下边缘页面：通知列表、详情卡片、删除 / 全部清除
├── control_center.c   上边缘页面：7 个磁贴（含「设置」）、亮度 + 遮罩、手电筒、后台应用行
└── README.md          目录用途

app/wsndemo/                  最小系统框架产品（和 app/watch/ 同级，没有应用）
├── wsndemo.h           产品定义：尺寸 / 标题 / 任务参数 / 三条存储路径
└── wsndemo.c           `wsnOS.exe wsndemo` 入口：注册一个纯色 C 主界面 +
                        左 / 下 / 上三块纯色边缘页面，然后 sys_framework_run()

bdd/bdd_sensors/           /vbus/sensors：模拟传感器设备（不依赖 LVGL/JS）

third_party/os_port/js/js_background_service.c/.h  帧应用的服务端：槽位、帧调度、
                       隐藏/恢复、引擎引用计数、音频通道仲裁（与具体应用无关）
third_party/os_port/lvgl/lv_port_fs.c   LVGL 的 'A:' 盘（图片走 port/fs）
fs_win32/watch/apps/   安装在“设备存储”里的示例小程序，一个目录一个（入口 main.js；
                       素材跟着自己的目录走：图片在 res/，音频 audio/，片源 clips/）
fs_win32/watch/faces/  七个 JS 主界面，同样一个目录一个（长按主界面切换）。这个目录名
                       是手表用 sys_home_index_dir() 注册的，不在框架里；扫描上限
                       16 个，内置节点另有 8 个位置。选中的主界面记在
                       fs_win32/watch/home.cfg
tools/                        开发与构建辅助（都不参与编译）
├── video/                    视频素材辅助（BDD_VIDEO.md 第 8 节）
│   ├── mf_probe.c                Media Foundation 能力探查
│   ├── mf_cut.c                  MP4 无损切片
│   └── mp4_to_ts.py              MP4 → MPEG-TS 重封装
├── scripts/                  辅助脚本
│   ├── gen_sys_fonts.ps1 / .py   字体子集生成脚本
│   ├── gen_app_logos.py          生成每个小应用的 res/logo.png 图标（见 2.1）
│   ├── gen_music_art.py          生成音乐小程序的专辑封面 PNG
│   ├── gen_music_audio.py        生成音乐小程序的循环曲目 WAV
│   ├── sys_input.ps1 / .py       无鼠标点按 / 滑动模拟器（见第 9 节）
│   ├── sys_dragshot.ps1          拖动中截图（验证跟手）
│   └── setup_mingw_linux.sh      Linux 端部署 MinGW-w64 工具链
└── dist/                     make dist / srcpkg 的打包输出（已 gitignore）
```

### 6.1 示例小程序

| 目录 | 内容 |
|---|---|
| `weixin/main.js` | 会话列表 → 聊天页；返回键先退回列表，再退出 |
| `map/main.js` | 步行导航：路线文字 + 12 秒走完 2.4 km 的进度，到达后 toast |
| `meituan/main.js` | 点餐：加购物车、合计金额、结算 toast |
| `douyin/main.js` | 视频流：点赞、上/下一条、30 秒自动切换 |
| `music/main.js` | 音乐播放器：PNG 圆形封面、进度环 + 跟手进度条、频谱条、上一首 / 暂停 / 下一首、上滑打开可滚动播放列表（表冠转一格滚一行，列表页消费掉转动）、点歌切歌、下拉返回、按下缩放反馈；每首歌真的出声（`os.audio` 循环播放 `music/audio/*.wav`） |
| `video/main.js` | 视频播放器：`os.video` 播 `video/clips/` 的 MP4 / MPEG-TS，画布 + 进度条 + 暂停 + 左右滑快进快退 + 上下滑切换片源，片尾自动下一段；隐藏后台后照常解码、出声 |
| `encoder/main.js` | **表冠演示**：`sys.onEncoder()` 收转动 / 按下 / 松开 / 单击 / 连击 / 长按，屏幕上是累计格数和最近事件；鼠标滚轮就是表冠，滚轮按下就是按键 |
| `longpage/main.js` | **长页演示（JS）**：一整页文章式内容（头图 + 段落卡片，不是列表），`lv.scroll()` 跟手 + 惯性缓停；`sys.onEncoder()` 用 `lv.scroll_step()` 步进（`STEP` / `REVERSE` 是这一页自己的配置）并消费掉转动；C 版见 `app/watch/deck_long_page.c` |

除 `encoder/`、`longpage/` 之外的六个示例小程序的 `res/logo.png` 是照着各家应用
图标风格手画的近似图（微信双气泡、抖音音符、美团袋鼠、地图定位针、音乐八分
音符、视频播放三角），`gen_app_logos.py` 生成；换成官方图只需覆盖同名文件。
这两个没有 `logo.png`，于是回退到文件头里的 `@icon` 字形。

八个示例小程序都是 **`// @resident 1` 的帧应用**：顶层建界面、注册 `sys.frame()`，
隐藏后台后帧照跑、状态和声音都在，点回来接着走（音乐 33ms、视频 16ms、微信 50ms、
抖音 100ms、地图 100ms、美团 1s、编码器 / 长页 500ms）。它们演示的正是新框架——
应用自己完全不需要写“保存/恢复”的代码。

`music/` 是“能用真实素材写出像样界面”的样板：所有素材都是 `fs_win32` 下的
普通 PNG，界面全是 `lv.*` 搭的，没有一行 C 代码为它定做。它把新加的 API 基本
都用了一遍——`lv.image` / `lv.scroll` / `lv.arc` / `lv.parent` / `lv.screen`，
以及 `set_image`、`set_gradient`、`set_opa`、`set_scale`、`set_hidden`、
`set_value`、`scroll_to`、`gesture`。声音也一样是“素材 + 脚本”：`play(path, true)`
循环播放曲目，帧回调里的 `os.audio.busy()` 负责给驱动补数据，暂停和退出时
`os.audio.stop()`。翻它之前值得先看一眼的几处坑：

- 页面（`playerPage` / `listPage`）挂在屏幕上（`lv.parent(0)`），**元件要
  `lv.parent(playerPage)` 才算“在页面里”**，否则切页时隐藏不掉；
- 封面按 PNG 原尺寸 176 px 摆放，圆形靠 `lv.image` 的 `radius`——拉伸过的图
  不会走圆角裁剪；
- 进度环的轨道和进度共用同一个 `lv.arc`，`lv.set_value(ring, p * 1000)` 每帧刷；
- 列表整行是 `lv.panel` + `lv.set_clickable(row, true)`，按下 / 松手改背景色，
  点击回调在 `bindRow(i, row)` 里创建，保证闭包拿到的是这一行的 `i`。

它们都是最普通的 `.js`，可以照抄改成自己的小程序。

---

## 7. 编译与上板

```bash
make -f Makefile.mingw LVGL=1 JS=1          # wsnOS.exe（默认 LVGL=1 JS=1）
make -f Makefile.mingw LVGL=1 JS=1 all      # 连同 dist 发布包一起打
```

`sys_framework/` 的源码、字体和 `fs_win32/watch/` 只在这两个开关都打开时才
参与编译/打包（`Makefile.mingw` 里 `ifeq ($(LVGL),1)` + `ifeq ($(JS),1)`）。

上板需要的条件：

1. 提供 `/vbus/lcd` 和 `/vbus/touch` 两个 BDD 设备（`bdd_lcd_init(466,466,...)`、
   `bdd_lcd_fb`、`bdd_lcd_flush`、`bdd_touch_read`；模拟器的实现见
   [BDD_LCD.md](BDD_LCD.md)）——尺寸和圆/方由产品的 `sys_framework_config_t`
   说明，面板本身按它初始化；圆屏的四角在真表上不存在；
2. `port/fs` 挂载一个可读的介质，并把小程序 / JS 主界面放进
   `<mount>/watch/apps/`、`<mount>/watch/faces/`（后者的路径由产品的
   `sys_home_index_dir()` 决定，换目录不用改框架）；
3. 内存：LVGL 缓冲 + JerryScript 堆（`JERRY_GLOBAL_HEAP_SIZE`）+ 任务栈
   （模拟器里手表任务 40×1024 个 `PORT_STACK`，x64 上等于 320 KB；MCU 上按实际
   裁剪）。

不需要改 `sys_framework/` 里的任何一行代码。

---

## 8. 已知限制 / 调试提示

- 圆屏：圆心 (233, 233)，半径 233。**越靠上下，能用的宽度越窄**——y = 100 处只
  有 ±210 px，y = 30 处只剩 ±120 px，所以标题栏、按钮都往里收。
- 小程序画布从 `y = 56` 开始到 466（上面是宿主标题栏），也就是 466×410。
- `lv.*` 是最小绑定：没有 flex / 样式表，复杂布局要自己算坐标（滚动用
  `lv.scroll()`，图片用 `lv.image()`，见 3.3 / 3.4）；需要更多能力时在
  `third_party/os_port/js/js_bindings_lvgl.c` 里按同样模式加函数。
- 同时最多 **6 个**帧应用（`JS_BG_MAX_APPS`），主界面另算：主界面在跑的时候它和帧应用
  共用同一个引擎，靠协作式调度轮流执行。再开第 7 个会先结束最久没用的预加载
  应用，然后才是后台应用。
  应用列表最多列出 16 个小程序（`WATCH_APP_MAX`）。
- 声音只有一个喇叭、一次一个声音（没有混音），且**循环播放依赖 `busy()` 轮询**；
  谁出声由框架的 focus 仲裁决定（见 2.4）。没有声卡时 `os.audio.play()` 返回
  `false`，小程序静音照跑（见 3.6）。
- 视频只在 PC 模拟器上有设备（Media Foundation），画布会盖住压在它上面的控件；
  片名之类的文字放在画布外面（见 3.7）。`video/clips/` 里只有 3 秒素材。
- 循环里改文字要**先比较再写**：`lv.set_text()` 对相同字符串是空操作（绑定里做了
  比较），否则每秒重建标签缓冲会把 8 MB 堆碎掉。
- 字体是静态子集，中文新文案必须重新生成（见第 5 节）。
- 模拟器里窗口标题是 `wsnOS 系统框架`（由 `sys_framework_config_t.title` 决定），
  关掉窗口进程会正常退出。

---

## 9. 用脚本驱动模拟器（手势回归测试）

`tools/scripts/sys_input.ps1`（Python 版 `tools/scripts/sys_input.py`，有些机器上
PowerShell 脚本执行被策略禁用）把鼠标消息直接投递给模拟器窗口，不需要窗口在
最前面，坐标按窗口 DPI 自动换算，所以可以用它把第 1 节的手势表逐条跑一遍：

```powershell
# 长按主界面 → 主界面选择
powershell -ExecutionPolicy Bypass -File scripts\sys_input.ps1 -Action hold -X 233 -Y 233

# 从主界面左边缘右滑 → 应用列表
powershell -ExecutionPolicy Bypass -File scripts\sys_input.ps1 -Action swipe `
    -X0 130 -Y0 233 -X1 350 -Y1 233

# 上滑打开通知中心，并保存截图（位移要过 1/10 屏，短滑只会弹回去）
powershell -ExecutionPolicy Bypass -File scripts\sys_input.ps1 -Action swipe `
    -X0 233 -Y0 430 -X1 233 -Y1 100 -Screenshot notif.png

# 点击某个界面坐标
powershell -ExecutionPolicy Bypass -File scripts\sys_input.ps1 -X 88 -Y 150
```

Python 版参数一样（`click` / `hold` / `swipe` / `drag` / `shot`，`-Screenshot`
用 `PrintWindow` 抓图）：

```bat
python -I scripts\sys_input.py swipe -X0 233 -Y0 430 -X1 233 -Y1 100 -Screenshot notif.png
python -I scripts\sys_input.py click -X 88 -Y 150

:: 控制中心上滑：收起控制中心，不会变成通知中心
python -I scripts\sys_input.py swipe -X0 233 -Y0 140 -X1 233 -Y1 380 -Steps 10 -StepMs 30 -SettleMs 700
python -I scripts\sys_input.py swipe -X0 233 -Y0 400 -X1 233 -Y1 250 -Screenshot cc_closed.png

:: 紧接着再上滑一次：900 ms 内还是停在主界面上（不拉通知中心）
python -I scripts\sys_input.py swipe -X0 233 -Y0 400 -X1 233 -Y1 250 -Screenshot still_face.png

:: 从控制中心进应用，在应用里纵向拖一下，再点返回：必须回到**控制中心**（进来
:: 的地方），不是应用列表；chip 重新刷出来，应用照旧在后台跑
python -I scripts\sys_input.py swipe -X0 233 -Y0 140 -X1 233 -Y1 380 -Steps 10 -StepMs 30 -SettleMs 700
python -I scripts\sys_input.py click -X 233 -Y 373 -SettleMs 900
python -I scripts\sys_input.py swipe -X0 233 -Y0 320 -X1 233 -Y1 170 -Steps 8 -StepMs 20 -SettleMs 500
python -I scripts\sys_input.py click -X 183 -Y 33 -SettleMs 900 -Screenshot app_back.png

:: 同一件事从应用列表进来：返回落在应用列表，左滑收起就是干净的主界面
python -I scripts\sys_input.py swipe -X0 233 -Y0 340 -X1 233 -Y1 60 -Steps 8 -StepMs 20
python -I scripts\sys_input.py swipe -X0 8 -Y0 233 -X1 380 -Y1 233
python -I scripts\sys_input.py click -X 380 -Y 158 -SettleMs 900
python -I scripts\sys_input.py click -X 183 -Y 33 -SettleMs 900
python -I scripts\sys_input.py click -X 233 -Y 215 -SettleMs 900 -Screenshot app_grid_back.png

:: 再从应用列表左滑收起：应该是干净的主界面，不能露出控制中心
python -I scripts\sys_input.py swipe -X0 330 -Y0 233 -X1 120 -Y1 233 -Screenshot dial_clean.png

:: 应用列表左滑带上下的抖动（人手真实的样子）：也必须收起
python -I scripts\sys_input.py swipe -X0 120 -Y0 233 -X1 380 -Y1 233
python -I scripts\sys_input.py swipe -X0 330 -Y0 250 -X1 120 -Y1 205 -Steps 8 -StepMs 20 -Screenshot close_drift.png

:: 主界面上左滑：没有下一页，主界面不能动
python -I scripts\sys_input.py swipe -X0 380 -Y0 233 -X1 120 -Y1 233 -Screenshot dial_left.png

:: 反过来，应用列表里纵向拖动只滚动列表，不能切换界面
python -I scripts\sys_input.py swipe -X0 120 -Y0 233 -X1 380 -Y1 233
python -I scripts\sys_input.py swipe -X0 233 -Y0 340 -X1 233 -Y1 190 -Steps 8 -StepMs 20 -Screenshot list_scroll.png
:: 再左滑收起、重新拉开（第一排图标要完整，没有被滚掉一截）
python -I scripts\sys_input.py swipe -X0 330 -Y0 233 -X1 120 -Y1 233
python -I scripts\sys_input.py swipe -X0 120 -Y0 233 -X1 380 -Y1 233 -Screenshot list_fresh.png

:: 小程序里右滑从中间起手：是视频自己的快进，不能弹出结束 / 隐藏对话框
python -I scripts\sys_input.py swipe -X0 150 -Y0 233 -X1 340 -Y1 233 -Screenshot video_seek.png
:: 同一页从左边缘起手：才算返回，弹出对话框
python -I scripts\sys_input.py swipe -X0 10 -Y0 233 -X1 260 -Y1 233 -Screenshot video_back.png

:: 快捷主界面上的图标：点一下直接启动对应小程序
python -I scripts\sys_input.py hold -X 233 -Y 233 -HoldMs 1200
python -I scripts\sys_input.py click -X 233 -Y 268 -SettleMs 1500   # 选「应用」主界面
python -I scripts\sys_input.py click -X 233 -Y 379 -SettleMs 2000   # 影 -> 视频
python -I scripts\sys_input.py click -X 233 -Y 33 -SettleMs 900     # 返回 -> 对话框
python -I scripts\sys_input.py click -X 233 -Y 215 -SettleMs 1500   # 隐藏后台
```

跟手效果用 `tools/scripts/sys_dragshot.ps1` 验证：它按下后分步移动、默认**不松手**，
可以 `-Screenshot` 抓下拖到一半的画面（应该能看到两页各露出一半，或面板停在
半路），`-Release` 才松手：

```powershell
# 从主界面左边缘往右拖出应用列表，拖到一半截图，再松手（应留下）
powershell -ExecutionPolicy Bypass -File scripts\sys_dragshot.ps1 `
    -X0 8 -Y0 233 -X1 260 -Y1 233 -Steps 12 -StepMs 30 -SettleMs 200 `
    -Screenshot mid.png -Release

# 从主界面往下拉控制中心，过 1/10 屏再松手（应留下）
powershell -ExecutionPolicy Bypass -File scripts\sys_dragshot.ps1 `
    -X0 233 -Y0 20 -X1 233 -Y1 330 -Steps 12 -StepMs 30 -Release
```

注意：抓图会让 PowerShell 变成 DPI 感知，脚本内部已经处理了这个换挡。

坐标都是界面坐标（0..465, 0..465，圆心 233,233）。常用的几个点：

| 位置 | 坐标 |
|---|---|
| 主界面中央（长按换主界面 / 点一下） | (233, 233) |
| 应用列表磁贴：第 k 列、第 r 行 | (88 + 95k, 150 + 108r)，k = 0..3，r = 0..1 |
| 主界面选择磁贴：第 k 列、第 r 行 | (115 + 118k, 162 + 124r)，k = 0..2 |
| 应用内 **返回** 键 | (183, 33) |
| 控制中心磁贴：第 k 列、第 r 行 | (113 + 80k, 140 + 80r)，k = 0..3 |
| 控制中心亮度滑条 | (63..403, 291) |
| 通知列表第 i 条（i = 0..6）/ 提示文字 | (233, 122 + 58i) / (233, 407) |
| 通知详情 **删除** / **关闭** | (149, 351) / (317, 351) |
| 设置 → 亮度滑条 | (72..404, 117) |
