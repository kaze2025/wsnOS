# 框架回归测试

`gesture_test.py` 把"这一次手势该落在哪一页"变成可重放的断言：起一个
`output/wsnOS.exe watch`（带 `WSN_UI_DBG=1`），用投递鼠标消息做手势，再读
`[ui] ...` 日志判断结果 —— 不需要截图比对，也不依赖窗口焦点。

```bat
python -I tools\tests\gesture_test.py
python -I tools\tests\gesture_test.py --only edge_fast,edge_normal
python -I tools\tests\gesture_test.py --no-launch      REM 对已开着的窗口跑
```

用例：

| 名字 | 验证什么 |
|---|---|
| `home` | 起点在第 0 页 |
| `paging` | 左右翻一级页面，最后回到第 0 页 |
| `edge_normal` | 拉开左侧应用列表再推回：落在主界面 |
| `edge_fast` | 拉开后立刻推回（0~250 ms，撞上打开动画与 `nav_busy`）：十次都必须落在主界面 |
| `edge_other` | 上 / 下两块面板开与关：都回到主界面 |
| `grid_tap` | 打开应用列表点磁贴能启动；返回 → 隐藏后台后回主界面 |
| `music_seek` | 音乐页进度条上横向拖：页号不变（控件声明了横向拖动，分页器被锁住） |

坐标是 466x466 的面板像素（脚本先 `SetProcessDPIAware()`，所以客户区就是
它）。窗口类名是 `wsnOS_LCD_Window`，没有标题栏也能找到。

**为什么读日志而不是截图**：截图比对对字体、抗锯齿、动画帧都敏感；而框架在
`SYS_UI_DBG` 打开时会打印按下 / 松开 / 页号与边缘页的开合，正是回归关心的
那几个数。运行期开关是环境变量 `WSN_UI_DBG=1`，不用重新编译（见
`sys_framework/sys_ui_internal.h`）。

## 稳定性上的几个约定

- **等日志，不等时间**：`Log.wait()` 等到某一行出现再往下走。框架的轮询是
  8 ms、落点动画 240 ms、边缘页滑动 260 ms、点击屏蔽 400 ms —— 固定 sleep
  既慢又会在边界上偶发失败。
- **两次拉起不同边缘的页面之间要等 `SHEET_SETTLE_MS`（900 ms）**：页面刚
  动过之后不允许拉起**另一条**边的页面（同一条拉回来是允许的），这是设计行为。
- **测试开始时把主界面固定成 `c:calendar`**：JS 主界面一启动就独占 UI 任务，
  手势时序不可控。用户的 `home.cfg` 选择在退出时恢复。
- 启动前会 `taskkill` 残留的 `wsnOS.exe`：旧窗口会让新进程找不到自己的窗口。

## 旋转编码器（表冠）

`encoder_test.py` 走的是另一条链路：窗口消息 → `/vbus/encoder` →
`sys.onEncoder()`。它打开应用列表里的「编码器」演示，然后投递
`WM_MOUSEWHEEL`（滚轮 = 转动）和 `WM_MBUTTONDOWN/UP`（滚轮按下 = 按键），
读演示程序打出的 `[enc-demo] ...` 日志：

```bat
python -I tools\tests\encoder_test.py
```

| 名字 | 验证什么 |
|---|---|
| `device` | `/vbus/encoder` 注册成功、框架打开了它 |
| `shell` | 主界面上转一格：框架接住冒出泡的事件，翻到相邻一级界面，再转回来 |
| `wrap` | 继续从第 0 页往左转：环形分页器落到最后一页，再往右转回主界面 |
| `open` | 应用列表里能打开「编码器」演示 |
| `rotate` | +3 / -3 格合成一个事件，方向和格数都对 |
| `debounce` | 反向防抖：顺转时蹦出的一格反向被丢掉，安静过窗口后的真实反向放行 |
| `click` | down / up 立刻到，click 等过 300 ms 连击窗口 |
| `double` | 两下短按 → 一个 double，且不夹一个 click |
| `long` | 按住 2.4 s → 每 1 s 一次 long，held = 1000、2000 |

`WM_MOUSEWHEEL` 用的是屏幕坐标，脚本用 `ClientToScreen()` 换算面板中心；
驱动只认落在面板里的滚轮（这正是"鼠标在这个界面上，滚轮才是这个应用的
编码器"）。

## 纯逻辑自检（不用开窗口）

框架里最容易算错、又不依赖任何状态的两块算术在 `sys_framework/sys_deck_math.h`
（环形槽位换算、松手落点），由 `wsnOS.exe selftest` 直接断言：

```bash
make -f Makefile.mingw test        # 等价于：编译 + output/wsnOS.exe selftest
```

失败时打印 `FAIL <检查项> (got X, want Y)` 并返回码 1，可以直接挂到 CI 上。
它跑在调度器启动之前，不建窗口、不碰 LVGL。
