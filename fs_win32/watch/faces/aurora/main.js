// @name 极光
// @color 0x34d399
// @icon 极
//
// 极光主界面 · JS 主界面示例
//
// 深色底 + 大号时间，下面一条进度条表示当前分钟走到了哪里（每秒变宽），
// 底部两块小卡片显示步数和心率。进度条只改宽度（lv.set_size），
// 不重新创建控件。

var GRID  = 0x0f2430;
var ACC   = 0x34d399;
var TEXT  = 0xf2f6ff;
var MUTED = 0x7f93a8;

lv.panel(0, 0, 466, 466, 0x04121a);

/* 极光：几层横向的绿色带子 */
lv.panel(48, 300, 370, 120, 0x07211f, 60);
lv.panel(80, 318, 306, 90, 0x0a3329, 45);

var time = lv.label(sys.time(), 0, 0);
lv.set_font(time, 48);
lv.set_text_color(time, TEXT);
lv.align(time, 'center', 0, -92);

var date = lv.label(sys.date(), 0, 0);
lv.set_text_color(date, MUTED);
lv.align(date, 'center', 0, -36);

/* 分钟进度条 */
lv.panel(103, 258, 260, 8, GRID, 4);
var bar = lv.panel(103, 258, 4, 8, ACC, 4);

/* 两张小卡片 */
lv.panel(80, 318, 140, 64, 0x0b1c26, 22);
lv.panel(246, 318, 140, 64, 0x0b1c26, 22);

var stepCap = lv.label('步数', 0, 0);
lv.set_text_color(stepCap, MUTED);
lv.set_pos(stepCap, 100, 330);

var stepVal = lv.label('' + sys.steps(), 0, 0);
lv.set_font(stepVal, 28);
lv.set_text_color(stepVal, TEXT);
lv.set_pos(stepVal, 100, 348);

var hrCap = lv.label('心率', 0, 0);
lv.set_text_color(hrCap, MUTED);
lv.set_pos(hrCap, 266, 330);

var hrVal = lv.label('' + sys.hr(), 0, 0);
lv.set_font(hrVal, 28);
lv.set_text_color(hrVal, ACC);
lv.set_pos(hrVal, 266, 348);

var unit = lv.label('次/分', 0, 0);
lv.set_text_color(unit, MUTED);
lv.set_pos(unit, 322, 356);

var lastSec = -1;
var tick = 0;
var lastTime = '';
var lastDate = '';

while (!sys.exited()) {
  var s = sys.sec();

  var t = sys.time();
  if (t !== lastTime) {
    lv.set_text(time, t);
    lastTime = t;
  }

  var d = sys.date();
  if (d !== lastDate) {
    lv.set_text(date, d);
    lv.align(date, 'center', 0, -36);
    lastDate = d;
  }

  if (s !== lastSec) {
    var w = Math.round(260 * (s + 1) / 60);
    lv.set_size(bar, w < 4 ? 4 : w, 8);
    lastSec = s;
  }

  /* 传感器值每 5 秒刷一次（300 × 16 ms）。 */
  if ((tick % 300) === 0) {
    lv.set_text(stepVal, '' + sys.steps());
    lv.set_text(hrVal, '' + sys.hr());
  }
  tick++;

  lv.update();
  os.sleep(16);
}
