// @name 极速
// @color 0xff7a18
// @icon 速
//
// 极速主界面 · 运动 GT 风
//
// 黑底、橙色大号 12/3/6/9、白色小字、外圈 60 格刻度，顶部一条彩色竖条，
// 四块数据格（步数 / 心率 / 日期 / 时间），银色时针分针 + 细红秒针。
// 指针用 lv.set_angle() 旋转，一秒最多改三根指针。

var BG      = 0x050608;
var ORANGE  = 0xff7a18;
var SILVER  = 0xf2f5f8;
var MUTED   = 0x9aa3ad;
var TILE    = 0x11161d;
var RED     = 0xff3b30;
var GREEN   = 0x35d39a;

var CX = 233, CY = 233;

function rad(d) {
  return d * Math.PI / 180;
}

/* 一圈刻度 */
function tick(r, len, w, deg, color) {
  var a = rad(deg);
  var bx = Math.round(CX + Math.sin(a) * r);
  var by = Math.round(CY - Math.cos(a) * r);
  var h = lv.panel(bx - w / 2, by - len, w, len, color, 0);
  lv.set_angle(h, deg, w / 2, len);
  return h;
}

/* 数字：以表心为原点，deg 方向、半径 r 处居中 */
function numeral(text, deg, r, size, color) {
  var a = rad(deg);
  var l = lv.label(text, 0, 0);
  lv.set_font(l, size);
  lv.set_text_color(l, color);
  lv.align(l, 'center', Math.round(Math.sin(a) * r),
                     Math.round(-Math.cos(a) * r));
  return l;
}

/* 数据格：底板 + 标题 + 数值，返回数值 label */
function tile(x, y, w, h, title) {
  lv.panel(x, y, w, h, TILE, 12);
  var t = lv.label(title, x + 12, y + 6);
  lv.set_text_color(t, MUTED);
  var v = lv.label('--', x + 12, y + 22);
  lv.set_font(v, 20);
  lv.set_text_color(v, SILVER);
  return v;
}

/*-----------------------------------------------------------------*/
lv.panel(0, 0, 466, 466, BG);

/* 外圈 60 格：每个分钟一格，整 5 分加长 */
for (var i = 0; i < 60; i++) {
  var major = (i % 5) === 0;
  tick(214, major ? 16 : 8, 2, i * 6, major ? 0x5a626c : 0x2a2f36);
}

/* 大号橙色 12/3/6/9，其余白色小号 */
for (var n = 1; n <= 12; n++) {
  var deg = n * 30;
  var big = (n % 3) === 0;
  numeral('' + n, deg, big ? 168 : 176, big ? 48 : 28,
          big ? ORANGE : SILVER);
}

/* 顶部彩色竖条：红 橙 黄 绿 青 蓝 紫 */
var BAR = [0xff3b30, 0xff7a18, 0xffd21a, 0x35d39a, 0x2fd3d3, 0x2f7bf6, 0x9b5cf6];
for (var b = 0; b < BAR.length; b++) {
  lv.panel(228, 112 + b * 10, 10, 8, BAR[b], 3);
}

/* 四块数据格（避开 9 点、3 点的大数字和指针的中缝） */
var vSteps = tile(96, 196, 96, 46, '步数');
var vHr    = tile(274, 196, 96, 46, '心率');
var vDate  = tile(96, 288, 96, 46, '日期');
var vTime  = tile(274, 288, 96, 46, '时间');

/*-----------------------------------------------------------------*/
/* 指针 */
var hourHand = lv.panel(CX - 5, CY - 104, 10, 104, 0xc9d1d9, 5);
lv.set_angle(hourHand, 0, 5, 104);

var minHand = lv.panel(CX - 4, CY - 150, 8, 150, SILVER, 4);
lv.set_angle(minHand, 0, 4, 150);

var secHand = lv.panel(CX - 1, CY - 160, 2, 160, RED, 1);
lv.set_angle(secHand, 0, 1, 160);

/* 中心轴：深色底盘 + 绿色小点（参考图中间那个小图标位） */
lv.panel(CX - 17, CY - 17, 34, 34, 0x0a0d11, 17);
lv.panel(CX - 10, CY - 10, 20, 20, 0x18202a, 10);
lv.panel(CX - 4, CY - 4, 8, 8, GREEN, 4);

/*-----------------------------------------------------------------*/
var lastMin = '';
var tickNo = 0;

while (!sys.exited()) {
  var t = sys.time();
  var s = sys.sec();

  if (t !== lastMin) {
    lv.set_text(vTime, t);
    var hm = t.split(':');
    var hh = parseInt(hm[0], 10) % 12;
    var mm = parseInt(hm[1], 10);
    lv.set_angle(hourHand, Math.round(hh * 30 + mm * 0.5), 5, 104);
    lv.set_angle(minHand, mm * 6, 4, 150);
    lastMin = t;
  }

  /* 秒针无极走：Date.now() % 1000 是当前秒已经走过的毫秒数，
     和 sys.sec() 同源，所以角度能连续变化。 */
  var frac = (Date.now() % 1000) / 1000;
  lv.set_angle(secHand, (s + frac) * 6, 1, 160);

  /* 数据 5 秒刷一次，日期一天刷一次 */
  if ((tickNo % 300) === 0) {
    lv.set_text(vSteps, '' + sys.steps());
    lv.set_text(vHr, '' + sys.hr());
    var d = new Date();
    lv.set_text(vDate, (d.getMonth() + 1) + '-' + d.getDate());
  }
  tickNo++;

  lv.update();
  os.sleep(16);
}
