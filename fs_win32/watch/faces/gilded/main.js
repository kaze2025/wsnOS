// @name 金表
// @color 0xd9b25f
// @icon 金
//
// 鎏金主界面 · 复古机械风
//
// 深蓝主界面 + 鎏金外圈 + 罗马数字，上下两个镂空红色小轮，左边一枚金齿轮，
// 右边小秒盘，4 点半位置一个日期窗。没有数字时间——和参考的机械表一样，
// 只看指针。
//
// 指针都是细长的 lv.panel()，用 lv.set_angle() 绕自己的下端（也就是主界面
// 圆心）旋转，所以每秒只改三次角度、重画三根手指大小的区域。

var GOLD  = 0xd9b25f;
var GOLD2 = 0xf2d391;
var DIAL  = 0x0b1a33;
var INK   = 0x050c18;
var RED   = 0xc2453a;
var RED2  = 0x932f26;

var CX = 233, CY = 233;

function two(n) {
  return n < 10 ? '0' + n : '' + n;
}

function rad(d) {
  return d * Math.PI / 180;
}

/* 圆环：外圆盖内圆 */
function ring(cx, cy, r, w, color, fill) {
  lv.panel(cx - r, cy - r, 2 * r, 2 * r, color, r);
  lv.panel(cx - r + w, cy - r + w, 2 * (r - w), 2 * (r - w), fill, r - w);
}

/* 从 (cx,cy) 向外伸的一根条：底边在圆心，deg 顺时针（0 = 指向上方） */
function ray(cx, cy, len, w, deg, color) {
  var h = lv.panel(cx - w / 2, cy - len, w, len, color, Math.floor(w / 2));
  lv.set_angle(h, deg, w / 2, len);
  return h;
}

/* 时标：底边贴在半径 r 的圆周上，向外 */
function tickOnRing(r, len, w, deg, color) {
  var a = rad(deg);
  var bx = Math.round(CX + Math.sin(a) * r);
  var by = Math.round(CY - Math.cos(a) * r);
  var h = lv.panel(bx - w / 2, by - len, w, len, color, 0);
  lv.set_angle(h, deg, w / 2, len);
  return h;
}

/* 镂空小轮：红圈 + 深色内圈 + 放射状辐条 */
function wheel(cx, cy, r, color, fill, spokes) {
  lv.panel(cx - r, cy - r, 2 * r, 2 * r, color, r);
  lv.panel(cx - r + 9, cy - r + 9, 2 * (r - 9), 2 * (r - 9), fill, r - 9);
  for (var i = 0; i < spokes; i++) {
    ray(cx, cy, r - 12, 4, i * (360 / spokes), color);
  }
  lv.panel(cx - 6, cy - 6, 12, 12, color, 6);
}

/* 主界面放射细纹（guilloché）：从 r0 到 r1 的一小段，绕表心旋转 */
function spoke(r0, r1, w, deg, color) {
  var a = rad(deg);
  var rm = (r0 + r1) / 2;
  var len = r1 - r0;
  var sx = Math.round(CX + Math.sin(a) * rm);
  var sy = Math.round(CY - Math.cos(a) * rm);
  var h = lv.panel(sx - w / 2, sy - len / 2, w, len, color, 0);
  lv.set_angle(h, deg, w / 2, len / 2);
  return h;
}

/* 罗马数字 */
function roman(text, dx, dy) {
  var l = lv.label(text, 0, 0);
  lv.set_font(l, 28);
  lv.set_text_color(l, GOLD2);
  lv.align(l, 'center', dx, dy);
}

/*-----------------------------------------------------------------*/
lv.panel(0, 0, 466, 466, INK);

/* 外圈：18 px 鎏金边，里面一圈细金线 */
ring(CX, CY, 233, 18, GOLD, DIAL);
ring(CX, CY, 204, 2, 0x7a6534, DIAL);

/* 放射细纹：深蓝里再亮一点的一圈丝光 */
for (var g = 0; g < 30; g++) {
  spoke(74, 198, 2, g * 12, 0x13294a);
}

/* 12 个时标，3/6/9/12 位置加长 */
for (var i = 0; i < 12; i++) {
  var major = (i % 3) === 0;
  tickOnRing(208, major ? 22 : 12, major ? 6 : 2, i * 30, GOLD);
}

roman('XII', 0, -158);
roman('III', 158, 0);
roman('VI', 0, 158);
roman('IX', -158, 0);

/* 上下两个红色镂空轮 */
wheel(233, 146, 40, RED, DIAL, 8);
wheel(233, 320, 32, RED2, DIAL, 8);

/* 左边金齿轮 */
wheel(140, 233, 27, GOLD, 0x122441, 8);

/* 右边小秒盘 */
lv.panel(326 - 40, 233 - 40, 80, 80, GOLD, 40);
lv.panel(326 - 32, 233 - 32, 64, 64, 0x0d2138, 32);
for (var k = 0; k < 12; k++) {
  var ka = rad(k * 30);
  var kx = Math.round(326 + Math.sin(ka) * 26);
  var ky = Math.round(233 - Math.cos(ka) * 26);
  lv.panel(kx - 1, ky - 1, 2, 2, GOLD, 1);
}
var ssHand = lv.panel(326 - 1, 233 - 30, 2, 30, GOLD2, 1);
lv.set_angle(ssHand, 0, 1, 30);

/* 日期窗（4 点半方向） */
lv.panel(298, 292, 68, 36, GOLD, 8);
lv.panel(302, 296, 60, 28, 0x0d2138, 6);
var day = lv.label('12', 0, 0);
lv.set_font(day, 20);
lv.set_text_color(day, 0xffeccc);
lv.align(day, 'center', 99, 77);

/*-----------------------------------------------------------------*/
/* 指针：底边在圆心，绕底边转 */
var hourHand = lv.panel(CX - 4, CY - 100, 8, 100, GOLD2, 4);
lv.set_angle(hourHand, 0, 4, 100);

var minHand = lv.panel(CX - 3, CY - 145, 6, 145, GOLD2, 3);
lv.set_angle(minHand, 0, 3, 145);

var secHand = lv.panel(CX - 1, CY - 158, 2, 158, RED, 1);
lv.set_angle(secHand, 0, 1, 158);

lv.panel(CX - 14, CY - 14, 28, 28, GOLD, 14);
lv.panel(CX - 6, CY - 6, 12, 12, 0x1a2c47, 6);

/*-----------------------------------------------------------------*/
var lastH = -1;
var lastSec = -1;
var lastDay = '';
var tick = 0;

while (!sys.exited()) {
  var hm = sys.time().split(':');
  var hh = parseInt(hm[0], 10) % 12;
  var mm = parseInt(hm[1], 10);
  var s  = sys.sec();

  /* 秒针无极走：把这一秒里已经走过的毫秒也算进角度。
     Date.now() 和 sys.sec() 读的是同一个时钟，
     所以 Date.now() % 1000 正好是当前秒的小数部分。 */
  var frac = (Date.now() % 1000) / 1000;
  var secVal = s + frac;
  var sdeg = secVal * 6;

  var hdeg = Math.round(hh * 30 + mm * 0.5);

  if (hdeg !== lastH) {
    lv.set_angle(hourHand, hdeg, 4, 100);
    lastH = hdeg;
  }
  /* 分针每秒挪 0.1°，不必每帧重画那根 145 px 的长针 */
  if (s !== lastSec) {
    lv.set_angle(minHand, mm * 6 + secVal * 0.1, 3, 145);
    lastSec = s;
  }
  lv.set_angle(secHand, sdeg, 1, 158);
  lv.set_angle(ssHand, sdeg, 1, 30);

  /* 日期每天变一次 */
  if ((tick % 300) === 0) {
    var d = sys.date().split(' ')[0];
    if (d !== lastDay) {
      lv.set_text(day, '' + new Date().getDate());
      lastDay = d;
    }
  }
  tick++;

  lv.update();
  os.sleep(16);
}
