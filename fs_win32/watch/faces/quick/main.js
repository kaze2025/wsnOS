// @name 应用
// @color 0x35d39a
// @icon 快
//
// 快捷主界面 · 应用环
//
// 墨绿底，五枚应用图标围成一圈，中间是时间 + 血氧读数。
// 图标就是每个应用自己的 res/logo.png（和应用列表里显示的是同一张图），
// 用 lv.set_clickable() 打开点击，点一下调用 sys.open(name)：
// 主界面先退出，再启动对应的 JS 小程序——和从应用列表里点开是同一条路径。
// name 是 "watch/apps" 下的文件夹名（见 fs_win32/watch/apps）。
//
//   10 点方向  音乐 -> sys.open('music')
//    8 点方向  地图 -> sys.open('map')
//    6 点方向  视频 -> sys.open('video')
//    4 点方向  微信 -> sys.open('weixin')
//    2 点方向  抖音 -> sys.open('douyin')

var ACC   = 0x35d39a;
var WHITE = 0xf2f6ff;
var DIM   = 0x6f8f80;

var CX = 233, CY = 233;

/* name 同时是应用目录名，图标就是那个目录里的 res/logo.png */
var APPS = [
  { deg: 300, name: 'music'  },
  { deg: 240, name: 'map'    },
  { deg: 180, name: 'video'  },
  { deg: 120, name: 'weixin' },
  { deg: 60,  name: 'douyin' }
];

/* 点一下图标就离开主界面，打开对应界面 */
function bind(icon, name) {
  lv.set_clickable(icon, true);
  lv.on(icon, 'click', function () {
    sys.open(name);
  });
}

/*-----------------------------------------------------------------*/
/* 背景：三层同心圆做出墨绿的呼吸光晕 */
lv.panel(0, 0, 466, 466, 0x020604);
lv.panel(48, 48, 370, 370, 0x082014, 185);
lv.panel(78, 78, 310, 310, 0x0b2a1c, 155);

/* 中间的时间 / 血氧 / 日期 */
var time = lv.label(sys.time(), 0, 0);
lv.set_font(time, 48);
lv.set_text_color(time, WHITE);
lv.align(time, 'center', 0, -60);

var spo2 = lv.label('血氧 ' + sys.spo2() + '%', 0, 0);
lv.set_text_color(spo2, ACC);
lv.align(spo2, 'center', 0, -20);

var date = lv.label(sys.date(), 0, 0);
lv.set_text_color(date, DIM);
lv.align(date, 'center', 0, 14);

var hint = lv.label('点击图标进入', 0, 0);
lv.set_text_color(hint, 0x4f7a68);
lv.align(hint, 'center', 0, 88);

/* 五枚应用图标 */
for (var i = 0; i < APPS.length; i++) {
  var a = APPS[i];
  var x = Math.round(CX + Math.sin(a.deg * Math.PI / 180) * 155);
  var y = Math.round(CY - Math.cos(a.deg * Math.PI / 180) * 155);

  lv.panel(x - 34, y - 34, 68, 68, 0x0e2a20, 34);

  var icon = lv.image('watch/apps/' + a.name + '/res/logo.png',
                      x - 30, y - 30, 60, 60, 14);
  bind(icon, a.name);
}

/*-----------------------------------------------------------------*/
var lastTime = '';
var lastDate = '';
var tickNo = 0;

while (!sys.exited()) {
  var t = sys.time();
  if (t !== lastTime) {
    lv.set_text(time, t);
    lastTime = t;
  }

  /* 血氧和日期 5 秒刷一次 */
  if ((tickNo % 300) === 0) {
    lv.set_text(spo2, '血氧 ' + sys.spo2() + '%');
    var d = sys.date();
    if (d !== lastDate) {
      lv.set_text(date, d);
      lastDate = d;
    }
  }
  tickNo++;

  lv.update();
  os.sleep(16);
}
