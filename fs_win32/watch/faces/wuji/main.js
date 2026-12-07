// @name 无极
// @color 0xb9c6dc
// @icon 无
//
// 无极时钟 · JS 主界面示例
//
// 极简：外圈 60 个刻度点，一个亮点沿圆周走完一圈就是一分钟；
// 中间只留大号时间和日期。不用指针，用圆环表示时间流逝。
//
// 刻度只创建一次，循环里只挪动那个亮点（lv.set_pos），因此每秒只有
// 一次屏刷新，不产生新的控件和文字缓冲。

var RING_R = 194;            /* 刻度所在半径 */
var CX = 233, CY = 233;

lv.panel(0, 0, 466, 466, 0x000000);

for (var m = 0; m < 60; m++) {
  var a = m * 6 * Math.PI / 180;
  var big = (m % 5) === 0;
  var d = big ? 8 : 3;
  var x = Math.round(CX + RING_R * Math.sin(a) - d / 2);
  var y = Math.round(CY - RING_R * Math.cos(a) - d / 2);

  lv.panel(x, y, d, d, big ? 0x5b6f96 : 0x1d2740, d / 2);
}

var time = lv.label(sys.time(), 0, 0);
lv.set_font(time, 48);
lv.set_text_color(time, 0xf2f6ff);
lv.align(time, 'center', 0, -30);

var date = lv.label(sys.date(), 0, 0);
lv.set_text_color(date, 0x8b98ad);
lv.align(date, 'center', 0, 22);

var steps = lv.label('步数 ' + sys.steps(), 0, 0);
lv.set_text_color(steps, 0x6b7c96);
lv.align(steps, 'center', 0, 56);

/* 亮点：沿圆环走的秒针 */
var dot = lv.panel(0, 0, 14, 14, 0x3d8bfd, 7);

function placeDot(sec) {
  var a = sec * 6 * Math.PI / 180;
  lv.set_pos(dot, Math.round(CX + RING_R * Math.sin(a)) - 7,
                  Math.round(CY - RING_R * Math.cos(a)) - 7);
}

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
    lv.align(date, 'center', 0, 22);
    lastDate = d;
  }

  if (s !== lastSec) {
    placeDot(s);
    lastSec = s;
  }

  /* 步数每 5 秒刷一次（300 × 16 ms）。 */
  if ((tick % 300) === 0) {
    lv.set_text(steps, '步数 ' + sys.steps());
    lv.align(steps, 'center', 0, 56);
  }
  tick++;

  lv.update();
  os.sleep(16);
}
