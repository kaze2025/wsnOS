// @name 长页
// @color 0x2fb6a8
// @icon 长
// @resident 1
//
// 长页 · 一整页内容的演示（JS 版，C 版见 app/watch/deck_long_page.c）
//
// 它不是列表，而是一张比屏幕高得多的"文章页"：头图、段落卡片、色带排成
// 同一条长页。和 C 那一页演示同样三件事：
//
//   手指拖动    lv.scroll() 是 LVGL 的滚动容器：自己跟手，松手带惯性、
//               慢慢停下，不需要脚本写任何东西；
//   表冠        sys.onEncoder() 里用 lv.scroll_step() 步进：有界（到顶 /
//               底停住，不会滚出内容留下空白）+ 缓停动画；
//   步进配置    STEP / REVERSE 是这一个页面自己的选择 —— 一格滚多少像素、
//               正转是往下还是往上。每个列表 / 长页各选各的。
//
// 表冠转动被本页消费（回调返回 false），框架不会同时去翻一级界面。
//
// 本文件的非 ASCII 字符会被 tools/scripts/gen_sys_fonts.py 收进中文字体
// 子集，所以加词以后要重新生成字体。

var W = 466;
var CX = 233;

var CARD   = 0x121b2c;
var CARD_HI = 0x17223a;
var TEXT   = 0xf2f6ff;
var MUTED  = 0x8b98ad;

/* 这个页面的表冠配置：一格滚多少像素、方向正反。 */
var STEP    = 300;           /* 步进速度：一格 120 px */
var REVERSE = true;         /* true = 反向（正转往上滚） */

var list;

/* 一张卡片：标题 + 一段会换行的正文。 */
function card(y, h, color, title, body) {
  lv.parent(list);

  var c = lv.panel(0, y, 340, h, color, 18);
  lv.parent(c);

  var t = lv.label(title, 18, 14);
  lv.set_font(t, 'cjk22');
  lv.set_text_color(t, TEXT);

  var b = lv.label(body, 18, 54);
  lv.set_text_color(b, MUTED);
  lv.set_width(b, 304);       /* 宽度定下来，标签自己折行、高度撑开 */

  lv.parent(list);
  return c;
}

function build() {
  lv.parent(0);

  var title = lv.label('长页 · JS', 0, 0);
  lv.set_font(title, 'cjk22');
  lv.set_text_color(title, TEXT);
  lv.align(title, 'top_mid', 0, 56);

  var hint = lv.label('拖动滚动 · 表冠步进', 0, 0);
  lv.set_text_color(hint, MUTED);
  lv.align(hint, 'top_mid', 0, 86);

  list = lv.scroll(63, 112, 340, 292, -1, 0);

  /* 头图：一整块渐变，长页的"封面"。 */
  lv.parent(list);
  var hero = lv.panel(0, 0, 340, 230, 0x1a2a4a, 22);
  lv.set_gradient(hero, 0x2f5f9e, 'ver');
  lv.parent(hero);

  var h1 = lv.label('长页', 22, 104);
  lv.set_font(h1, 'cjk22');
  lv.set_text_color(h1, TEXT);

  var h2 = lv.label('一整页内容 · 上下滚动', 22, 140);
  lv.set_text_color(h2, 0xcddcff);

  card(246, 176, CARD, '关于这一页',
       '这不是列表，而是一整页内容：标题、段落、色块都排在同一条长页上。' +
       '手指拖动它，松手后会带着惯性慢慢停下。');

  card(438, 176, CARD_HI, '表冠怎么用',
       '滚轮转一格，页面就前进一格的距离。步进速度由页面自己定（这里 ' +
       '120 像素），滚到顶或底会停住，不会出现空白。');

  /* 一条色带，长页滚动时给个明显的参照。 */
  lv.parent(list);
  var strip = lv.panel(0, 630, 340, 110, 0x1d3a2e, 22);
  lv.set_gradient(strip, 0x2f7a56, 'hor');
  lv.parent(strip);

  var sl = lv.label('步进速度 · 方向都可以改', 0, 0);
  lv.set_text_color(sl, TEXT);
  lv.align(sl, 'center', 0, 0);

  card(756, 176, CARD, '方向可以反过来',
       '把 reverse 参数设成 true，正转就变成往上滚。每个列表和长页各选' +
       '各的。');

  lv.parent(list);
  var foot = lv.label('到底了 · 反向再转回去', 18, 950);
  lv.set_text_color(foot, MUTED);
}

build();

/* 表冠：一格 STEP 像素，方向由 REVERSE 决定。lv.scroll_step 自己按内容
 * 范围夹住（滚到头停住）并带缓停动画。返回 false = 这个应用消费，
 * 框架不翻页。 */
sys.onEncoder(function (type, delta, heldMs) {
  if (type === 'rotate' && delta !== 0) {
    lv.scroll_step(list, delta, STEP, REVERSE);
    return false;
  }
  return true;
});

/* 常驻：没有帧的脚本会被当成一次性脚本。长页不需要每帧做事。 */
sys.frame(function (dt) {
}, 500);

/* 返回键：弹标准的「结束应用 / 隐藏后台」。 */
sys.onBack(function () {
  sys.askBack();
  return true;
});
