// @name GIF
// @color 0x3d8bfd
// @icon 动
// @resident 1
//
// GIF 演示 · 手表小程序示例
//
// 四个动画一起播，展示 lv.gif()：素材是设备文件系统里的真 .gif（不是
// 编进固件的数组），帧率由 GIF 每帧自带的延时可驱动 —— 界面上没有一个
// 定时器，动画自己会走。
//
// 为什么是 @resident 1：常驻应用的界面建好之后由框架持有，脚本返回不会
// 关掉它（旧式应用是"脚本跑完 = 应用结束"）。而框架是靠"脚本有没有注册
// 帧"判断它还活着的，所以最后给一个 1 秒一次的空帧 —— 动画本身在 GIF
// 控件自己的定时器里跑，这个空帧不做任何事。
//
// 四张图都由 tools/scripts/gen_gif_demo.py 生成（改素材跑那个脚本）：
//   spin.gif    转圈        beat.gif    心跳
//   bounce.gif  弹跳        wave.gif    波形
//
// 注意素材是不透明的：它们把自己的边缘画成了下面的卡片色（0x121b2c），
// 所以卡片和 GIF 的底色必须一致 —— 换颜色要两边一起改，否则卡片上会
// 出现一个方形的色块。

var RES = 'watch/apps/gifdemo/res/';

var CARD = 0x121b2c;        // 和 gen_gif_demo.py 的 BG 一致
var MUTED = 0x8b98ad;

var CENTER = 233;           // 圆表盘中心 x
var CARD_SIZE = 112;
var PAD = 12;               // GIF 在卡片里的内边距

var items = [
  { file: 'spin.gif',   label: '转圈', x: 105, y: 92  },
  { file: 'beat.gif',   label: '心跳', x: 249, y: 92  },
  { file: 'bounce.gif', label: '弹跳', x: 105, y: 232 },
  { file: 'wave.gif',   label: '波形', x: 249, y: 232 }
];

for (var i = 0; i < items.length; i++) {
  var it = items[i];

  // 卡片：GIF 自己的底色就是这块颜色，圆角露出来的地方才是卡片边。
  lv.panel(it.x, it.y, CARD_SIZE, CARD_SIZE, CARD, 26);

  // 不传 w/h：按 GIF 自己的 88x88 播，不缩放（缩放每帧都要重采样）。
  lv.gif(RES + it.file, it.x + PAD, it.y + PAD);

  // 说明文字在卡片下面一行，按卡片中线居中（top_mid 的 dx 是相对屏幕中线）。
  var cap = lv.label(it.label, 0, 0);
  lv.set_text_color(cap, MUTED);
  lv.align(cap, 'top_mid', it.x + CARD_SIZE / 2 - CENTER, it.y + CARD_SIZE + 4);
}

// 返回键：请框架弹「结束应用 / 隐藏后台」，由用户选。
// 应用自己不留状态要问的，所以不去接管这一下 —— askBack() 之后返回
// true 只是告诉框架"我请过框架了，别直接把我关掉"。
sys.onBack(function () {
  sys.askBack();
  return true;
});

// 只为"活着"：界面和动画都不需要它。
sys.frame(function () {}, 1000);
