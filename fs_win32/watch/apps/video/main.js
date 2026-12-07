// @name 视频
// @color 0xe0553f
// @icon 视
// @resident 1
//
// 视频 · 手表小程序示例
//
// 用 os.video 播放 MP4 / MPEG-TS（本地片源或 http/rtsp 直播流都行），画面
// 直接画进 lv.canvas 的画布，声音由 os.video 内部送进 BDD 喇叭设备
// （/vbus/speaker，os.audio 用的同一个），这里只做界面和交互。
//
// 为什么是画布：os.video 在 C 侧把解码好的 RGB565 帧按画布的 stride 直接
// 拷进 LVGL 的画布缓冲，所以每一帧只有一次拷贝，JS 里完全不用碰像素。
//
// 为什么片名写在画布外面：有帧在流动的时候，画布会把整块矩形盖在所有兄弟
// 控件上面（暂停、不再刷新之后它们才又露出来）。所以在画布上用别的控件压
// 字是看不见的，片名和状态放到画布上面那一行。
//
// 交互：点画面播放 / 暂停，左右滑动快进快退（整块屏幕都行——框架只把从左边缘
// 起手的右滑当返回，中间的横向手势归这里），上下滑动切换片源，放完自动播下一段。
//
// 运行模型：@resident 1——界面在顶层建好，之后每 16ms 由框架调用一次
// sys.frame()，前台后台都一样。「隐藏后台」只是把这块屏幕从面板上取下来：
// 解码、进度、片尾换片都继续，回到前台画面接着走。声音归通道仲裁：另一个
// 应用在前台出声时，画照解，PCM 会被丢掉（见 js_bindings_video 的 focus）。
//
// 本文件的非 ASCII 字符会被 scripts/gen_watch_fonts.ps1 收进中文字体子集，
// 所以加词以后要重新生成字体。

var W = 466;
var TOP = 48;          /* 标题栏高度，内容从这里往下排 */

/* 画布先按这个“框”建：设备只保证画面不超出框，并按比例缩放。
 * 真正适合这个片源的尺寸要 LOAD 之后才知道，见 openClip()。 */
var BOX_W = 400;
var BOX_H = 268;

var TITLE_Y  = TOP + 2;      /* 片名 / 状态行，在画布上方 */
var CANVAS_Y = TOP + 28;
var BAR_Y    = 358;
var LABEL_Y  = 366;
var BTN_Y    = 390;

/* 后台运行：脚本不再被停掉，片源、位置、播放状态都在下面的闭包里跟着帧
 * 走，不需要发布 / 恢复。adopt() 只在设备里已经挂着一段时用（见文件尾）。 */

var CLIPS = [
  { t: 'MP4 · demo', path: 'watch/apps/video/clips/demo.mp4' },
  { t: 'TS · demo',  path: 'watch/apps/video/clips/demo.ts'  }
  /* 直播流把 path 换成 'http://host:8000/live.ts' 或 'rtsp://...' 就行：
   * 设备用 Media Foundation 的源读取器打开，和本地文件走同一条路。 */
];

var ACCENT = 0xff7a5c;
var MUTED  = 0x7f8db0;
var TRACK  = 0x232c46;

var idx = 0;
var playing = false;
var loaded = false;
var canvas = 0;
var cw = 0;
var ch = 0;
var fitW = 0;           /* 上一个片源量准的画布尺寸 */
var fitH = 0;
var durMs = 0;
var posMs = 0;
var lastLabelMs = -1;
var eosAt = 0;
var seekStep = 5000;    /* 左右滑动一次跳多少毫秒 */

var titleLbl, stateLbl;
var track, fill, knob, elapsedLbl, totalLbl;
var playBtn, prevBtn, nextBtn;

function fmt(ms) {
  var sec = Math.floor(ms / 1000);
  if (sec < 0) {
    sec = 0;
  }
  var m = Math.floor(sec / 60);
  var s = sec % 60;
  return m + ':' + (s < 10 ? '0' : '') + s;
}

function clip() {
  return CLIPS[idx];
}

/*------------------------------------------------------------ 画布与片源 */
function setState(text) {
  lv.set_text(stateLbl, text);
}

function setTitle(text) {
  lv.set_text(titleLbl, text);
}

/* 建一块 w×h 的 RGB565 画布，水平居中放在片名行下面。 */
function makeCanvas(w, h) {
  if (canvas) {
    lv.del(canvas);
  }
  canvas = lv.canvas(Math.floor((W - w) / 2), CANVAS_Y, w, h);
  lv.set_clickable(canvas, true);
  lv.on(canvas, 'click', togglePlay);
  cw = w;
  ch = h;
}

function setProgress(p) {
  if (p < 0) {
    p = 0;
  }
  if (p > 1) {
    p = 1;
  }
  var w = Math.floor(280 * p);
  lv.set_size(fill, w, 4);
  lv.set_pos(knob, 89 + w, BAR_Y - 2);
}

function updateLabels() {
  lv.set_text(elapsedLbl, fmt(posMs));
  lv.set_text(totalLbl, durMs > 0 ? fmt(durMs) : '直播流');
}

function fail(reason) {
  loaded = false;
  playing = false;
  lv.set_text(playBtn, '播放');
  setState(reason);
  setProgress(0);
}

/* 打开第 i 个片源。autoplay 为 false 时打开后停在暂停状态（首次打开默认
 * 是这样，用户按了播放 / 换了片 / 片尾自动续播才 autoplay）：
 * os.video.open() 的第三段参数就是它，C 侧会先解出第一帧再按下暂停，
 * 期间不占音频通道 —— 画面停在首帧，声音不打断别人。
 *
 * 两遍走：先拿上一个片源量准的尺寸（第一次用 BOX）当框，LOAD 之后
 * os.video.info() 才给出真正的输出尺寸；差得多的时候（比如 16:9 的片子
 * 放进 4:3 的框）按实际尺寸重建画布再开一次，免得画布底下留一条黑边。
 * 差几个像素就直接用，不为了几像素多解一遍。 */
function openClip(i, autoplay) {
  idx = ((i % CLIPS.length) + CLIPS.length) % CLIPS.length;
  loaded = false;
  playing = false;
  durMs = 0;
  posMs = 0;
  lastLabelMs = -1;
  eosAt = 0;

  setTitle(clip().t);
  lv.set_text(playBtn, '播放');
  setState('正在缓冲');
  setProgress(0);
  updateLabels();

  /* 有上一段量准的尺寸就用它当框，第一次才用 BOX。 */
  makeCanvas(fitW > 0 ? fitW : BOX_W, fitH > 0 ? fitH : BOX_H);
  if (!os.video.open(canvas, clip().path, autoplay !== false)) {
    fail('打不开');
    return false;
  }

  var info = os.video.info();
  if (!info) {
    fail('打不开');
    return false;
  }
  if (info.width + 8 < cw || info.height + 8 < ch) {
    makeCanvas(info.width, info.height);
    if (!os.video.open(canvas, clip().path, autoplay !== false) ||
        !(info = os.video.info())) {
      fail('打不开');
      return false;
    }
  }

  /* 记住量准的尺寸，下一个片源（比例相同时）就只需要解一遍。 */
  fitW = cw;
  fitH = ch;

  if (info.duration > 0) {
    durMs = info.duration;
  }
  loaded = true;
  if (autoplay === false) {
    /* 首次打开：C 侧解出第一帧就停，界面这边同样是暂停状态。 */
    playing = false;
    lv.set_text(playBtn, '播放');
    setState('暂停');
  } else {
    playing = true;
    lv.set_text(playBtn, '暂停');
    setState('');
  }
  updateLabels();
  return true;
}

/* 设备里可能已经挂着一段（上一次会话留下的片源）：把画布重新挂上、界面
 * 状态对齐，不重新加载——画面和声音都不中断。返回 false 表示设备是空的。 */
function adopt() {
  if (!os.video.path) {
    return false;
  }
  var p = os.video.path();
  if (!p) {
    return false;
  }
  var i = -1;
  for (var k = 0; k < CLIPS.length; k++) {
    if (CLIPS[k].path === p) {
      i = k;
    }
  }
  var info = os.video.info();
  if (i < 0 || !info) {
    return false;
  }

  idx = i;
  setTitle(clip().t);
  makeCanvas(info.width, info.height);
  if (!os.video.open(canvas)) {
    return false;
  }
  fitW = cw;
  fitH = ch;
  loaded = true;
  durMs = info.duration > 0 ? info.duration : 0;

  var st = os.video.status();
  posMs = st ? st.position : 0;
  playing = !!(st && st.playing && !st.eos);
  lv.set_text(playBtn, playing ? '暂停' : '播放');
  setState(playing ? '' : '暂停');
  updateLabels();
  setProgress(durMs > 0 ? posMs / durMs : 0);
  return true;
}

/*------------------------------------------------------------ 播放控制 */
function togglePlay() {
  if (!loaded) {
    openClip(idx);
    return;
  }
  if (playing) {
    os.video.pause();
    playing = false;
    lv.set_text(playBtn, '播放');
    setState('暂停');
  } else {
    /* EOS 之后再 PLAY 会自己倒回开头；暂停之后则从当前位置继续。 */
    os.video.play();
    playing = true;
    eosAt = 0;
    lv.set_text(playBtn, '暂停');
    setState('');
  }
}

function step(delta) {
  if (!loaded || durMs <= 0) {
    return;
  }
  var target = posMs + delta;
  if (target < 0) {
    target = 0;
  }
  if (target > durMs) {
    target = durMs;
  }
  if (os.video.seek(target)) {
    posMs = target;
    eosAt = 0;
    lastLabelMs = -1;
    updateLabels();
    setProgress(posMs / durMs);
  }
}

function changeClip(delta) {
  openClip(idx + delta);
}

/* 按下时轻微缩小，松手还原。 */
function pressFx(h) {
  lv.on(h, 'press', function () {
    lv.set_scale(h, 94);
    return true;                   /* 只是画一下，外面照常处理 */
  });
  lv.on(h, 'release', function () {
    lv.set_scale(h, 100);
    return true;
  });
}

/*---------------------------------------------------------------- 界面 */
function build() {
  lv.parent(0);

  var bg = lv.panel(0, TOP, W, W - TOP, 0x0c1526);
  lv.set_gradient(bg, 0x04070f);
  /* 空白处也得有个可点中的元件，手势才有出发点（透明页面不接收触摸）。 */
  lv.set_clickable(bg, true);

  /* 片名行：片名居中，状态（正在缓冲 / 暂停）靠右。这一行离圆边近，
   * 两边的可视宽度只有一百多像素，所以别往两头贴。 */
  titleLbl = lv.label('', 0, 0);
  lv.set_font(titleLbl, 'cjk16');
  lv.set_text_color(titleLbl, 0xf2f6ff);
  lv.align(titleLbl, 'top_mid', 0, TITLE_Y);

  stateLbl = lv.label('', 0, 0);
  lv.set_font(stateLbl, 'cjk16');
  lv.set_text_color(stateLbl, ACCENT);
  lv.align(stateLbl, 'top_right', -100, TITLE_Y);

  /* 进度条 */
  track = lv.panel(93, BAR_Y, 280, 4, TRACK, 2);
  fill = lv.panel(93, BAR_Y, 0, 4, ACCENT, 2);
  knob = lv.panel(89, BAR_Y - 2, 8, 8, 0xf2f6ff, 4);

  elapsedLbl = lv.label('0:00', 93, LABEL_Y);
  lv.set_font(elapsedLbl, 14);
  lv.set_text_color(elapsedLbl, MUTED);

  totalLbl = lv.label('0:00', 347, LABEL_Y);
  lv.set_font(totalLbl, 14);
  lv.set_text_color(totalLbl, MUTED);

  /* 上一段 / 播放 / 下一段 */
  prevBtn = lv.button('<', 131, BTN_Y + 4);
  lv.set_size(prevBtn, 56, 56);
  lv.set_radius(prevBtn, 28);
  lv.set_color(prevBtn, 0x1b2440);
  lv.set_text_color(prevBtn, 0xeaf1ff);
  lv.set_font(prevBtn, 28);
  pressFx(prevBtn);
  lv.on(prevBtn, 'click', function () {
    changeClip(-1);
  });

  playBtn = lv.button('播放', 201, BTN_Y);
  lv.set_size(playBtn, 64, 64);
  lv.set_radius(playBtn, 32);
  lv.set_color(playBtn, 0xc4442f);
  lv.set_gradient(playBtn, ACCENT);
  lv.set_text_color(playBtn, 0xf2f6ff);
  lv.set_font(playBtn, 'cjk22');
  pressFx(playBtn);
  lv.on(playBtn, 'click', togglePlay);

  nextBtn = lv.button('>', 279, BTN_Y + 4);
  lv.set_size(nextBtn, 56, 56);
  lv.set_radius(nextBtn, 28);
  lv.set_color(nextBtn, 0x1b2440);
  lv.set_text_color(nextBtn, 0xeaf1ff);
  lv.set_font(nextBtn, 28);
  pressFx(nextBtn);
  lv.on(nextBtn, 'click', function () {
    changeClip(1);
  });

  /* 手势挂在屏幕上：没被控件吃掉的手势会沿父链冒泡到这里。 */
  lv.on(lv.screen(), 'gesture', function () {
    var g = lv.gesture();
    if (g === 'left') {
      step(-seekStep);
    } else if (g === 'right') {
      step(seekStep);
    } else if (g === 'up') {
      changeClip(1);
    } else if (g === 'down') {
      changeClip(-1);
    }
  });
}

build();

/*------------------------------------------------------------ 主程序 */
/* 连播清单：片尾由这一段脚本自己换片（下面 frame 里的 eos 分支）。它同时
 * 交给 C 侧，好在脚本恰好在换片的瞬间被别的应用挤掉时接着往下走。 */
var paths = [];
for (var i = 0; i < CLIPS.length; i++) {
  paths.push(CLIPS[i].path);
}

if (!os.video || !os.video.available()) {
  fail('视频设备不可用');
} else {
  if (os.video.playlist) {
    os.video.playlist(paths);
  }
  if (adopt()) {
    /* 设备里已经挂着一段：接着走，不重开。 */
  } else {
    /* 首次打开默认暂停（见 openClip 的 autoplay）。 */
    openClip(0, false);
  }
}

/* 回到前台：后台期间 UI 写入被框架旁路，进度和按钮状态在这里补一次
 * （位置和播放状态一直跟着帧走，不会不准，只是没有画出来）。 */
sys.onShow(function () {
  lastLabelMs = -1;
  setTitle(clip().t);
  lv.set_text(playBtn, playing ? '暂停' : '播放');
  setState(playing ? '' : '暂停');
  updateLabels();
  setProgress(durMs > 0 ? posMs / durMs : 0);
});

/* 每 16ms 一帧，前台后台都一样。没有 lv.update() 和 os.sleep()：屏幕
 * 由框架的 lv_timer_handler 刷，睡眠由框架的主循环做。 */
sys.frame(function (dt) {
  var now = os.uptime();

  if (!loaded) {
    return;
  }

  /* 一次调用做完三件事：把最新一帧拷进画布、给画布打脏标记、把解码好的
   * PCM 补进喇叭队列（队列够长、或者通道在别人手里时它什么都不写）。 */
  os.video.tick();

  var st = os.video.status();
  if (!st) {
    loaded = false;
    fail('出');
    return;
  }

  posMs = st.position;
  if (st.duration > 0) {
    durMs = st.duration;
  }

  /* 片尾：先在最后一帧上停一会儿，再自动播下一段。 */
  if (playing && st.eos) {
    if (!eosAt) {
      eosAt = now;
    } else if (now - eosAt > 600) {
      eosAt = 0;
      openClip(idx + 1);
      return;
    }
  } else {
    eosAt = 0;
  }

  setProgress(durMs > 0 ? posMs / durMs : 0);

  /* 文字半秒刷一次就够，省得每帧都让 LVGL 重排标签。 */
  if (now - lastLabelMs >= 500) {
    lastLabelMs = now;
    updateLabels();
  }
}, 16);

/* 结束应用由框架负责：它关掉片源、停掉喇叭、删掉这块屏幕（见
 * js_background_service 的 teardown），这里不需要收尾。 */
