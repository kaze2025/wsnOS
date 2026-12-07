// @name 经典
// @color 0x3d8bfd
// @icon 经
//
// 经典主界面 · 内置示例
//
// 一个 JS 主界面就是 fs_win32/watch/faces 下的一个目录（入口是 main.js）：
// 用 lv.* 画界面，用 sys.* 取时间和传感器，然后一直循环。
// 长按主界面可以切换到别的主界面。
//
// 主界面停在一个死循环里，所以每条循环都调 lv.update() 让 LVGL 处理触摸，
// 并调 os.sleep() 让出 CPU；退出由宿主用 js_engine_request_stop() 触发，
// 脚本不用自己处理。

var C_TEXT   = 0xf2f6ff;
var C_MUTED  = 0x8b98ad;
var C_ACCENT = 0x3d8bfd;

function two(n) {
  return n < 10 ? '0' + n : '' + n;
}

// 背景：圆屏会把四角裁掉，所以整块 466 × 466 的底板就够了
lv.panel(0, 0, 466, 466, 0x0a1424);

var time = lv.label('09:41', 0, 0);
lv.set_font(time, 48);
lv.set_text_color(time, C_TEXT);
lv.align(time, 'center', 0, -86);

var sec = lv.label('07', 0, 0);
lv.set_font(sec, 28);
lv.set_text_color(sec, C_ACCENT);
lv.align(sec, 'center', 0, -30);

var date = lv.label(sys.date(), 0, 0);
lv.set_text_color(date, C_MUTED);
lv.align(date, 'center', 0, 14);

var steps = lv.label('步数 ' + sys.steps(), 0, 0);
lv.set_text_color(steps, C_TEXT);
lv.align(steps, 'center', 0, 52);

var hr = lv.label('心率 ' + sys.hr() + ' 次/分', 0, 0);
lv.set_text_color(hr, C_MUTED);
lv.align(hr, 'center', 0, 86);

var batt = lv.label('电量 ' + sys.battery() + '%', 0, 0);
lv.set_text_color(batt, C_MUTED);
lv.align(batt, 'center', 0, 120);

var tick = 0;
var lastTime = '';
var lastSec = '';
var lastDate = '';

while (!sys.exited()) {
  /* 文案没变就不碰标签：set_text 会重新分配字符串，60 帧/秒地刷会把
   * 2 MB 的堆和 JS 的 GC 拖垮。 */
  var t = sys.time();
  if (t !== lastTime) {
    lv.set_text(time, t);
    lastTime = t;
  }

  var s = two(sys.sec());
  if (s !== lastSec) {
    lv.set_text(sec, s);
    lastSec = s;
  }

  var d = sys.date();
  if (d !== lastDate) {
    lv.set_text(date, d);
    lv.align(date, 'center', 0, 14);
    lastDate = d;
  }

  /* 传感器值本来就不快：每 5 秒刷一次（300 × 16 ms）。 */
  if ((tick % 300) === 0) {
    lv.set_text(steps, '步数 ' + sys.steps());
    lv.set_text(hr, '心率 ' + sys.hr() + ' 次/分');
    lv.set_text(batt, '电量 ' + sys.battery() + '%');
    lv.align(steps, 'center', 0, 52);
    lv.align(hr, 'center', 0, 86);
    lv.align(batt, 'center', 0, 120);
  }
  tick++;

  lv.update();
  os.sleep(16);
}
