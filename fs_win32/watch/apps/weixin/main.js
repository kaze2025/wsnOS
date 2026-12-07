// @name 微信
// @color 0x07c160
// @icon 微
// @resident 1
//
// 微信 · 手表小程序示例
//
// 这是一个普通的文本文件：整个目录（apps/weixin/）就是一个小程序，
// main.js 是入口；把它放在 fs_win32/watch/apps/ 下，重启
// `wsnOS.exe watch`，它就会出现在手表的小程序列表里。
//
// 运行模型：@resident 1——界面在顶层建好，帧里按 dirty 重画。「隐藏后台」
// 只是把这块屏幕从面板上取下来：当前会话、聊天页位置都还在，回来时补画。
//
// 圆表盘 466 × 466：绘图坐标从 y = 60 开始，上面 48 像素是宿主画的标题栏
// （含返回键）；左右留白要照着圆的宽度来，越往下越窄。
// 界面用 lv.* 创建，数据用 sys.* 读取。

var chats = [
  { name: '项目组', last: '小王：明早十点评审，记得带原型', time: '09:12' },
  { name: '妈妈',   last: '记得吃饭，天冷加衣',             time: '08:40' },
  { name: '阿杰',   last: '[图片] 周末一起爬山？',          time: '昨天' },
  { name: '文件传输助手', last: 'Design_v3.sketch',         time: '昨天' }
];

var threads = [
  [['小王', '明早十点评审，记得带原型'],
   ['我', '好的，今晚发初稿'],
   ['小王', '收到，辛苦']],
  [['妈妈', '记得吃饭'],
   ['妈妈', '天冷加衣']],
  [['阿杰', '周末一起爬山？'],
   ['我', '走起']],
  [['文件传输助手', 'Design_v3.sketch 已保存']]
];

var view = 'list';
var chatIndex = 0;
var dirty = true;

function drawList() {
  var head = lv.label('消息', 80, 62);
  lv.set_text_color(head, 0x8b98ad);

  for (var i = 0; i < chats.length; i++) {
    var c = chats[i];
    var row = lv.button(c.name + '   ' + c.time + '\n' + c.last,
                        72, 96 + i * 64);
    lv.set_size(row, 322, 58);
    lv.set_color(row, 0x121b2c);
    lv.set_text_color(row, 0xf2f6ff);
    lv.on(row, 'click', makeOpen(i));
  }
}

function makeOpen(i) {
  return function () {
    view = 'chat';
    chatIndex = i;
    dirty = true;
  };
}

function drawChat() {
  var c = chats[chatIndex];
  var msgs = threads[chatIndex];
  var head = lv.label('与 ' + c.name + ' 的聊天', 80, 62);
  lv.set_text_color(head, 0x8b98ad);

  for (var i = 0; i < msgs.length; i++) {
    var m = msgs[i];
    var me = (m[0] === '我');
    var bubble = lv.label(m[0] + '：' + m[1], me ? 170 : 76, 96 + i * 56);
    lv.set_text_color(bubble, me ? 0x07c160 : 0xf2f6ff);
  }

  var hint = lv.label('返回键：回到会话列表', 76, 380);
  lv.set_text_color(hint, 0x8b98ad);
}

// 返回键先交给小程序处理：聊天页返回列表页，列表页交还给宿主退出。
sys.onBack(function () {
  if (view === 'chat') {
    view = 'list';
    dirty = true;
    return true;
  }
  /* 已经在列表：交给框架问「结束应用 / 隐藏后台」。 */
  sys.askBack();
  return true;
});

/* 每帧：状态变了就整页重画（dirty）。后台期间界面写入被框架旁路，所以
 * 回到前台时把 dirty 置回来，补画一次。 */
sys.onShow(function () {
  dirty = true;
});

sys.frame(function (dt) {
  if (dirty) {
    lv.clear();
    if (view === 'list') {
      drawList();
    } else {
      drawChat();
    }
    dirty = false;
  }
}, 50);
