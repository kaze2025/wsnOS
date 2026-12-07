// @name 抖音
// @color 0xfe2c55
// @icon 抖
// @resident 1
//
// 抖音 · 手表小程序示例
//
// 模拟视频流：一个播放区域（用带颜色的 label 当画布）、点赞、上下切换，
// 每 30 秒自动播放下一条。
//
// 运行模型：@resident 1——界面在顶层建好，之后每 100ms 由框架调用一次
// sys.frame()。「隐藏后台」只是把这块屏幕从面板上取下来：播放进度照走、
// 到 30 秒照样自动切下一条，点回来接着播。
//
// 圆表盘 466 × 466：画布与按钮都收在圆内，宽度约 340。

var videos = [
  { title: '雪山日出延时摄影', user: '@旅行的小张', likes: 12400 },
  { title: '三分钟学会糖醋排骨', user: '@厨房日记',   likes: 8600 },
  { title: '猫咪踩奶合集',     user: '@喵星人',     likes: 231000 }
];

var index = 0;
var pos = 0;
var last = os.uptime();
var liked = [false, false, false];
var dirty = true;

var progLbl = null;

function two(n) {
  return n < 10 ? '0' + n : '' + n;
}

function fmtTime(ms) {
  var s = Math.floor(ms / 1000);
  return two(Math.floor(s / 60)) + ':' + two(s % 60);
}

function fmtLikes(n) {
  if (n >= 10000) {
    return (n / 10000).toFixed(1) + '万';
  }
  return '' + n;
}

function draw() {
  var v = videos[index];

  // 画布：空 label 加上尺寸和背景色就是一块纯色矩形
  var canvas = lv.label('', 72, 64);
  lv.set_size(canvas, 322, 182);
  lv.set_color(canvas, 0x241536);

  var title = lv.label(v.title, 96, 100);
  lv.set_text_color(title, 0xf2f6ff);

  var user = lv.label(v.user, 96, 132);
  lv.set_text_color(user, 0x8b98ad);

  var likes = lv.label('赞 ' + fmtLikes(v.likes), 96, 164);
  lv.set_text_color(likes, liked[index] ? 0xfe2c55 : 0x8b98ad);

  progLbl = lv.label('00:00 / 00:30', 76, 254);
  lv.set_text_color(progLbl, 0xc9d3e6);

  var like = lv.button(liked[index] ? '已点赞' : '点赞', 70, 288);
  lv.set_size(like, 100, 50);
  lv.set_color(like, liked[index] ? 0xfe2c55 : 0x1a2540);
  lv.set_text_color(like, 0xf2f6ff);
  lv.on(like, 'click', function () {
    var item = videos[index];
    liked[index] = !liked[index];
    item.likes += liked[index] ? 1 : -1;
    dirty = true;
    sys.notify(liked[index] ? '已点赞' : '已取消点赞');
  });

  var next = lv.button('下一个', 183, 288);
  lv.set_size(next, 100, 50);
  lv.set_color(next, 0x1a2540);
  lv.set_text_color(next, 0xf2f6ff);
  lv.on(next, 'click', function () {
    index = (index + 1) % videos.length;
    pos = 0;
    dirty = true;
  });

  var prev = lv.button('上一个', 303, 288);
  lv.set_size(prev, 100, 50);
  lv.set_color(prev, 0x1a2540);
  lv.set_text_color(prev, 0xf2f6ff);
  lv.on(prev, 'click', function () {
    index = (index + videos.length - 1) % videos.length;
    pos = 0;
    dirty = true;
  });

  var hint = lv.label('30 秒自动切换 · 返回键退出', 76, 356);
  lv.set_text_color(hint, 0x8b98ad);
}

/* 每帧：播放进度按钟点推进，到 30 秒自动切下一条。后台期间界面写入被
 * 框架旁路，所以回前台先把画面补画一次。 */
sys.onShow(function () {
  dirty = true;
});

sys.frame(function (dt) {
  var now = os.uptime();
  pos += now - last;
  last = now;

  if (pos >= 30000) {
    pos = 0;
    index = (index + 1) % videos.length;
    dirty = true;
  }

  if (dirty) {
    lv.clear();
    draw();
    dirty = false;
  }

  lv.set_text(progLbl, fmtTime(pos) + ' / 00:30');
}, 100);
