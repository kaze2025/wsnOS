// @name 地图导航
// @color 0x2f7cf6
// @icon 导
// @resident 1
//
// 地图导航 · 手表小程序示例
//
// 模拟一次步行导航：路线文字 + 进度，每 12 秒走完 2.4 公里
// （真实产品里这些数据来自手机端推送或 GPS 服务）。
//
// 运行模型：@resident 1——界面在顶层建好，之后每 100ms 由框架调用一次
// sys.frame()，前台后台都一样。「隐藏后台」只是把这块屏幕从面板上取下来：
// 导航继续走，到点照样弹通知，点回去看到的是当前进度。
//
// 圆表盘 466 × 466，标题栏占掉顶部 48 像素，下面的内容按圆的宽度收窄。

var steps = [
  '1. 从 深圳湾公园 出发，向东 300 米',
  '2. 左转进入 滨海大道，直行 1.2 公里',
  '3. 右转进入 白石路，直行 600 米',
  '4. 到达 欢乐海岸，在道路右侧'
];

var TOTAL_KM = 2.4;
var SIM_MS = 12000;
var started = os.uptime();
var arrived = false;

var title = lv.label('深圳湾公园 → 欢乐海岸', 76, 62);
lv.set_text_color(title, 0xf2f6ff);

var sub = lv.label('全程 2.4 公里 · 预计步行 12 分钟', 76, 88);
lv.set_text_color(sub, 0x8b98ad);

for (var i = 0; i < steps.length; i++) {
  var s = lv.label(steps[i], 76, 122 + i * 34);
  lv.set_text_color(s, 0xc9d3e6);
}

var prog = lv.label('准备出发 ...', 76, 268);
lv.set_text_color(prog, 0x2f7cf6);

var big = lv.label('0.0 km', 76, 292);
lv.set_text_color(big, 0xf2f6ff);

var stop = lv.button('结束导航', 76, 330);
lv.set_size(stop, 180, 52);
lv.set_color(stop, 0x2f7cf6);
lv.set_text_color(stop, 0xffffff);
lv.on(stop, 'click', function () {
  sys.exit();
});

/* 每帧：进度只看钟点（os.uptime），所以隐藏到后台也不会停，回来接着走。
 * 界面写入在后台被框架旁路，前台的头一帧就会把最新的进度补上。 */
sys.frame(function (dt) {
  var elapsed = os.uptime() - started;
  if (elapsed > SIM_MS) {
    elapsed = SIM_MS;
  }

  var doneKm = TOTAL_KM * elapsed / SIM_MS;
  var leftKm = TOTAL_KM - doneKm;

  lv.set_text(prog, '已行进 ' + doneKm.toFixed(1) + ' 公里 · 剩余 ' +
                    leftKm.toFixed(1) + ' 公里');

  if (!arrived && elapsed >= SIM_MS) {
    arrived = true;
    sys.notify('已到达 欢乐海岸');
  }

  /* 到达后不能再被下面的进度文本覆盖 */
  lv.set_text(big, arrived ? '已到达' : doneKm.toFixed(1) + ' km');
}, 100);
