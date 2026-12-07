// @name 太空人
// @color 0x9ad0ff
// @icon 太
//
// 太空人主界面 · JS 主界面示例
//
// 航天员用一堆圆角面板拼出来（lv.panel），背景是手摆的星点。
// 时间在航天员下方，右侧是秒数；底部是日期和步数。
//
// 布局按 466 × 466 的圆屏摆：圆心 (233, 233)，半径 233，越靠下越窄。

var SUIT  = 0xe6edf8;
var VISOR = 0x0f2a4a;
var SHINE = 0x2f6fa8;
var ACC   = 0x9ad0ff;

function two(n) {
  return n < 10 ? '0' + n : '' + n;
}

lv.panel(0, 0, 466, 466, 0x050912);

/* 星点：x, y, 边长, 颜色 */
var stars = [
  [ 60, 120, 3, 0x5b6f96], [ 96,  60, 2, 0x8b98ad],
  [390,  90, 4, 0x5b6f96], [420, 180, 2, 0x8b98ad],
  [ 70, 250, 2, 0x5b6f96], [ 50, 320, 3, 0x8b98ad],
  [400, 300, 3, 0x5b6f96], [360, 230, 2, 0x8b98ad],
  [140, 340, 2, 0x5b6f96], [330, 340, 2, 0x8b98ad],
  [120, 180, 2, 0x8b98ad], [350, 140, 2, 0x5b6f96]
];
for (var i = 0; i < stars.length; i++) {
  var s = stars[i];
  lv.panel(s[0], s[1], s[2], s[2], s[3], 2);
}

/* 航天员 */
lv.panel(162, 184, 24, 56, SUIT, 12);            /* 左臂 */
lv.panel(280, 184, 24, 56, SUIT, 12);            /* 右臂 */
lv.panel(202, 248, 28, 46, SUIT, 14);            /* 左腿 */
lv.panel(236, 248, 28, 46, SUIT, 14);            /* 右腿 */
lv.panel(192, 180, 82, 72, SUIT, 28);            /* 躯干 */
lv.panel(211, 196, 44, 16, 0x3d8bfd, 8);         /* 胸前仪表 */
lv.panel(168,  46, 130, 130, SUIT, 65);          /* 头盔 */
lv.panel(186,  72, 94, 70, VISOR, 35);           /* 面罩 */
lv.panel(204,  86, 26, 12, SHINE, 6);            /* 面罩反光 */

var time = lv.label(sys.time(), 0, 0);
lv.set_font(time, 48);
lv.set_text_color(time, 0xf2f6ff);
lv.align(time, 'center', 0, 92);

var sec = lv.label(two(sys.sec()), 0, 0);
lv.set_font(sec, 20);
lv.set_text_color(sec, ACC);
lv.set_pos(sec, 305, 306);

var date = lv.label(sys.date(), 0, 0);
lv.set_text_color(date, 0x8b98ad);
lv.align(date, 'center', 0, 130);

var steps = lv.label(sys.steps() + ' 步', 0, 0);
lv.set_text_color(steps, 0x6b7c96);
lv.align(steps, 'center', 0, 158);

var tick = 0;
var lastTime = '';
var lastSec = '';
var lastDate = '';

while (!sys.exited()) {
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
    lv.align(date, 'center', 0, 130);
    lastDate = d;
  }

  /* 步数每 5 秒刷一次（300 × 16 ms）。 */
  if ((tick % 300) === 0) {
    lv.set_text(steps, sys.steps() + ' 步');
    lv.align(steps, 'center', 0, 158);
  }
  tick++;

  lv.update();
  os.sleep(16);
}
