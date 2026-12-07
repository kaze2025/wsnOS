// @name 编码器
// @color 0x8a6cff
// @icon 旋
// @resident 1
//
// 旋转编码器（表冠）演示
//
// 模拟器把鼠标当编码器：
//   滚轮          = 转动（一格一格，正 = 顺时针 / 向前）
//   滚轮按下      = 按键（单击 / 连击 / 长按）
//
// 事件来自 BDD 设备 /vbus/encoder（bdd/bdd_encoder/），由框架轮询后交给
// **屏幕上这个应用**的 sys.onEncoder() 回调：
//
//   type   "rotate" | "down" | "up" | "click" | "double" | "long"
//   delta  转动：转过的格数，正 = 顺时针 / 向前（别的事件为 0）
//   heldMs 长按：已经按住的毫秒数（每秒一次；别的事件为 0）
//
// 回调的返回值决定事件往哪儿去，和触摸回调一个约定：
//
//   return false   这一下归我，框架什么都不做
//   return true    交还外层（页面 → 框架）；框架接住后，转动 = 左右切换
//                  一级界面（右转下一页、左转上一页，环形）
//   不返回         按 false 处理
//
// 单击是从"松开"开始算的：系统要等 300ms 的连击窗口过去才报告，所以它
// 比 DOWN / UP 晚一点到。要"按下去"的即时手感用 down / up。
//
// 本文件的非 ASCII 字符会被 tools/scripts/gen_sys_fonts.py 收进中文字体
// 子集，所以加词以后要重新生成字体。

var W = 466;

var ACCENT = 0x8a6cff;
var MUTED  = 0x7f8db0;

var steps = 0;                  /* 累计转过的格数 */
var logText = [];               /* 最近几条事件的文字（[0] 最新） */
var logLines = [];              /* 对应的标签控件 */
var LOG_MAX = 5;

var bigLbl;

/* 事件名（显示用）。 */
function typeName(type) {
  switch (type) {
    case 'rotate': return '转动';
    case 'down':   return '按下';
    case 'up':     return '松开';
    case 'click':  return '单击';
    case 'double': return '连击';
    case 'long':   return '长按';
    default:       return type;
  }
}

/* 一条事件的说明文字。 */
function describe(type, delta, heldMs) {
  var s = typeName(type);

  if (type === 'rotate') {
    return s + ' ' + (delta > 0 ? '+' : '') + delta + ' 格';
  }
  if (type === 'long') {
    return s + ' ' + Math.round(heldMs / 100) / 10 + ' 秒';
  }
  return s;
}

/* 新的在最上面，最老的一行被挤掉。lv 没有 "读标签文字" 的接口，所以
 * 自己维护一份文字表，画面只是它的投影。 */
function pushLog(text) {
  logText.unshift(text);
  if (logText.length > LOG_MAX) {
    logText.length = LOG_MAX;
  }
  for (var i = 0; i < logLines.length; i++) {
    lv.set_text(logLines[i], i < logText.length ? logText[i] : '');
    lv.set_text_color(logLines[i], i === 0 ? 0xeaf1ff : 0x6f7d9a);
  }
}

function refreshBig() {
  lv.set_text(bigLbl, String(steps));
}

function onEncoder(type, delta, heldMs) {
  /* 演示程序把收到的事件打一行到控制台，方便对照手势。 */
  console.log('[enc-demo] ' + type + ' delta=' + delta + ' held=' + heldMs);

  if (type === 'rotate') {
    steps += delta;
    refreshBig();
  }
  pushLog(describe(type, delta, heldMs));

  /* 按下 / 松开时让大数字换个颜色，"能感觉到按键" */
  if (type === 'down') {
    lv.set_text_color(bigLbl, ACCENT);
  } else if (type === 'up' || type === 'click') {
    lv.set_text_color(bigLbl, 0xf2f6ff);
  }

  /* 这个演示把每一下都吃掉。把它放进一级界面（home.cfg）以后，想让转动
   * 交给框架去翻页，把这里改成 return true —— 那样转轮会先在这里显示，
   * 再让框架翻到相邻的一级界面。 */
  return false;
}

/*---------------------------------------------------------------- 界面 */
lv.parent(0);

var bg = lv.panel(0, 48, W, W - 48, 0x0c1526);
lv.set_gradient(bg, 0x04070f);

var title = lv.label('旋转编码器', 0, 0);
lv.set_font(title, 'cjk22');
lv.set_text_color(title, 0xf2f6ff);
lv.align(title, 'top_mid', 0, 64);

hintLbl = lv.label('滚轮 = 转动，中键 = 按下', 0, 0);
lv.set_text_color(hintLbl, MUTED);
lv.align(hintLbl, 'top_mid', 0, 96);

/* 大数字：累计格数。 */
bigLbl = lv.label('0', 0, 0);
lv.set_font(bigLbl, 48);
lv.set_text_color(bigLbl, 0xf2f6ff);
lv.align(bigLbl, 'top_mid', 0, 146);

var unit = lv.label('格', 0, 0);
lv.set_font(unit, 'cjk22');
lv.set_text_color(unit, MUTED);
lv.align(unit, 'top_mid', 0, 206);

/* 最近事件 */
var hdr = lv.label('最近事件', 0, 0);
lv.set_text_color(hdr, MUTED);
lv.set_font(hdr, 'cjk16');
lv.align(hdr, 'top_mid', 0, 250);

for (var i = 0; i < LOG_MAX; i++) {
  var line = lv.label('', 0, 0);
  lv.set_font(line, 'cjk16');
  lv.set_text_color(line, i === 0 ? 0xeaf1ff : 0x6f7d9a);
  lv.align(line, 'top_mid', 0, 278 + i * 26);
  logLines.push(line);
}

/* 常驻：没有帧的脚本会被当成一次性脚本。这个演示不需要每帧做事，
 * 事件到了直接改标签，下一帧 LVGL 自然重画。 */
sys.frame(function (dt) {
}, 500);

/* 返回键：弹标准的「结束应用 / 隐藏后台」。 */
sys.onBack(function () {
  sys.askBack();
  return true;
});

/* 回到前台：后台期间 lv.* 的写操作被框架旁路，把大字和日志补画一次。 */
sys.onShow(function () {
  refreshBig();
  for (var j = 0; j < logLines.length; j++) {
    lv.set_text(logLines[j], j < logText.length ? logText[j] : '');
  }
});

/* 编码器：只有屏幕上的应用收得到（切走 / 进后台就自动断）。 */
sys.onEncoder(onEncoder);
