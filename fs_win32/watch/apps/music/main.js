// @name 音乐
// @color 0x4da3ff
// @icon 音
// @resident 1
//
// 音乐 · 手表小程序示例
//
// 一张完整的播放器界面：圆形封面（PNG，来自 watch/apps/music/res/），
// 一圈跟手走的进度环，频谱条、上一首 / 播放 / 下一首。播放页和播放列表
// 是同一张两屏高的长页：按住播放页往上拖，整页跟着手指上移，列表从下面
// 顶上来，松手按位置 / 速度吸附到两端；在列表标题上下拉收回。点一首切歌。
// 所有交互都在 JS 里完成，C 侧只提供 lv.image / lv.scroll / lv.arc 这些
// 基础元件。
//
// 声音走 os.audio（BDD 喇叭设备 /vbus/speaker）：曲目是设备文件系统里的
// WAV（watch/apps/music/audio/），play(path, true) 让驱动循环播放，
// 每帧的 os.audio.busy() 同时负责给循环补数据。没有音频文件时自动静音运行。
//
// 运行模型：@resident 1——界面在顶层建好，之后每 33ms 由框架调用一次
// sys.frame()，前台后台都一样。「隐藏后台」只是把这块屏幕从面板上取下来，
// 脚本、状态、进度和声音都还在跑，点回去时接着放。
//
// 本文件的非 ASCII 字符会被 scripts/gen_watch_fonts.ps1 收进中文字体子集，
// 所以加词以后要重新生成字体。

var W = 466;
var CX = 233;

var SONGS = [
  { t: '星河',           a: '晚风乐队',   d: 228, c: 'cover1', h: 'thumb1', f: 'star' },
  { t: '日落之前',       a: '陈屿',       d: 197, c: 'cover2', h: 'thumb2', f: 'sunset' },
  { t: '霓虹公路',       a: 'Neon Drive', d: 245, c: 'cover3', h: 'thumb3', f: 'neon' },
  { t: '山丘',           a: '李远',       d: 214, c: 'cover4', h: 'thumb4', f: 'hill' },
  { t: '星河 (Live)',    a: '晚风乐队',   d: 302, c: 'cover1', h: 'thumb1', f: 'star_live' },
  { t: '晚风 (钢琴版)',  a: '钢琴小夏',   d: 168, c: 'cover2', h: 'thumb2', f: 'breeze_piano' },
  { t: '霓虹公路 (Remix)', a: 'Neon Drive', d: 231, c: 'cover3', h: 'thumb3', f: 'neon_remix' },
  { t: '远山',           a: '李远',       d: 256, c: 'cover4', h: 'thumb4', f: 'farhill' }
];

var IMG = 'watch/apps/music/res/';
var AUD = 'watch/apps/music/audio/';

var ACCENT = 0x5ad1ff;
var MUTED  = 0x7f8db0;
var CARD   = 0x141b2e;
var CARD_SEL = 0x22305a;
var CARD_PRESS = 0x2c3b68;

var idx = 0;
/* 首次打开默认暂停（用户要求的默认状态）：脚本一启动不出声，等用户按
 * 「播放」。已经在后台运行的应用再回到前台（全屏或一级页面）不看这个
 * 变量 —— 同一份脚本实例继续跑，playing 就是它此刻真实的状态。 */
var playing = false;
/* 播放页 + 列表页是同一张长页（总高 2W）：pageY 是整页的 y 坐标，
 * 0 = 播放页在屏幕上，-W = 整页上移一屏、列表页占满屏幕。拖动时两页一起
 * 平移（播放页跟着上去），松手按位置 / 速度吸附到两端。 */
var pageY = 0;
var pageTarget = 0;
var pageStartY = 0;
var sheetPressX = 0;
var sheetPressY = 0;
/* 方向锁：0 = 还没定向，1 = 纵向（拉长页），2 = 横向（放手，交给框架翻页）。
 * 横滑时手指总会带一点纵向漂移，锁住之前那点 dy 不能去动页面。 */
var sheetLock = 0;
var SHEET_SLOP = 14;
var sheetLastY = 0;
var sheetLastT = 0;
var sheetV = 0;       /* px/ms，正值向下 */
var sheetDragging = false;
var posMs = 0;
var lastSec = -1;
var inList = false;
/* 拖动进度条：按住期间由手指决定位置，帧循环不再推进，松手才交给声音。 */
var scrubbing = false;

var bg, playerPage, listPage, list, listSub, sheetGrab;
var cover, titleLbl, artistLbl, ring, fill, knob, elapsedLbl, totalLbl;
var playBtn, orbitDot, seekHit;
var bars = [];
var rows = [];
var rowTitles = [];

function fmt(sec) {
  if (sec < 0) {
    sec = 0;
  }
  var m = Math.floor(sec / 60);
  var s = Math.floor(sec % 60);
  return m + ':' + (s < 10 ? '0' : '') + s;
}

function song() {
  return SONGS[idx];
}

function coverPath(i) {
  return IMG + SONGS[i].c + '.png';
}

function thumbPath(i) {
  return IMG + SONGS[i].h + '.png';
}

function durationMs() {
  return song().d * 1000;
}

function songPath() {
  return AUD + song().f + '.wav';
}

/*------------------------------------------------------------- 声音（os.audio）*/
/* 曲目是设备文件系统里的 WAV，交给 BDD 喇叭设备播放。play(path, true) 让
 * 驱动循环重放；没有声卡或文件缺失时 play() 返回 false，这里只记一次，
 * 之后静音运行，免得每帧刷日志、每帧读一次文件。 */
var audioOk = true;
/* 喇叭被别的应用占着（前台在出声）时置 1：通道回来之前不再 play()。 */
var muted = false;

function audioStart() {
  if (!audioOk) {
    return;
  }
  if (!os.audio) {
    audioOk = false;
    return;
  }
  if (sys.audioFocus && !sys.audioFocus()) {
    muted = true;               /* 通道不在手上，等它回来（见 audioWatchdog） */
    return;
  }
  muted = false;
  if (!os.audio.play(songPath(), true)) {
    audioOk = false;
    console.log('audio unavailable: ' + songPath());
    return;
  }
  /* 声音总是从曲目开头开始排队，位置却在别处（暂停后继续、或者从后台
   * 回来）：立刻挪到进度条指示的那一点，别让用户听回 0:00。 */
  if (posMs > 0 && os.audio.seek) {
    os.audio.seek(Math.floor(posMs));
  }
}

function audioStop() {
  if (os.audio) {
    os.audio.stop();
  }
}

/* 每帧问一次 BUSY：驱动的循环播放就靠这个调用补数据（相当于 DMA 半满中断）。
 * 顺带就是后台的“通道还在不在”探测（见 audioWatchdog）。 */

/* 按下时轻微放大，松手还原——比改颜色更有“按下去”的感觉。 */
function pressFx(h) {
  lv.on(h, 'press', function () {
    lv.set_scale(h, 106);
    return true;                   /* 只是画一下，外面照常处理 */
  });
  lv.on(h, 'release', function () {
    lv.set_scale(h, 100);
    return true;
  });
}

function nextSong(step) {
  idx = (idx + step + SONGS.length) % SONGS.length;
  posMs = 0;
  lastSec = -1;
  playing = true;
  refresh();
  audioStart();
}

function refresh() {
  var s = song();

  lv.set_image(cover, coverPath(idx));
  lv.set_text(titleLbl, s.t);
  lv.set_text(artistLbl, s.a);
  lv.set_text(totalLbl, fmt(s.d));
  lv.set_text(elapsedLbl, '0:00');
  lv.set_text(playBtn, playing ? '暂停' : '播放');

  lv.set_value(ring, 0);
  lv.set_size(fill, 0, 4);
  lv.set_pos(knob, 89, 322);

  for (var i = 0; i < rows.length; i++) {
    lv.set_color(rows[i], i === idx ? CARD_SEL : CARD);
    lv.set_text_color(rowTitles[i], i === idx ? ACCENT : 0xeaf1ff);
  }
}

/*--------------------------------------------------------- 后台运行（帧模型）*/
/* 这个应用是驻留（@resident 1）的：隐藏到后台时脚本不停、状态不丢，框架照常
 * 每 33ms 调用一次下面的 frame。唯一会变的是喇叭——音频通道前台优先，用户
 * 打开会出声的应用时，后台音乐的 track 会被停掉，而脚本还在跑。所以每帧
 * 问一次通道归属：
 *
 *   sys.audioFocus() 为 false：前台在用喇叭。把 track 收起来（进度照走），
 *   什么都不重试；通道一回来就接着放，不归零。
 *   busy() 连续 ~700ms 都问不到声音：没人占，但我们的 track 没了（设备被
 *   重开、格式改过……），重新开这一首、进度归零，画面和声音才对得上。 */
var silentSince = 0;
var SILENT_RESTART_MS = 700;

function audioWatchdog(now) {
  if (!playing || !audioOk || !os.audio) {
    silentSince = 0;
    muted = false;
    return;
  }
  if (sys.audioFocus && !sys.audioFocus()) {
    silentSince = 0;
    if (!muted) {
      muted = true;
      audioStop();
    }
    return;
  }
  if (muted) {
    audioStart();               /* 通道回来了：从头重放，进度不归零 */
    return;
  }
  if (os.audio.busy()) {
    silentSince = 0;
    return;
  }
  if (silentSince === 0) {
    silentSince = now;
    return;
  }
  if (now - silentSince >= SILENT_RESTART_MS) {
    silentSince = 0;
    /* 声音断了就重开，但位置不归零：audioStart() 会挪到进度条所在的那
     * 一点。 */
    audioStart();
  }
}

/* 整页（播放页 + 列表页）挪到 pageY：两页一起走，像一屏半的长页。 */
function pageApply() {
  if (pageY > 0) {
    pageY = 0;
  }
  if (pageY < -W) {
    pageY = -W;
  }
  lv.set_pos(playerPage, 0, pageY);
  lv.set_pos(listPage, 0, pageY + W);
}

/* 列表一打开就停在这首歌上，而不是永远从第一首开始。按整行对齐滚动，
 * 免得列表顶上出现被裁掉一半的一行。 */
function sheetScrollToSong() {
  var maxY = Math.floor((SONGS.length * 68 - 300) / 68) * 68;
  var y = (idx - 1) * 68;

  if (y > maxY) {
    y = maxY;
  }
  if (y < 0) {
    y = 0;
  }
  lv.scroll_to(list, 0, y);
}

/* 展开到列表页（整页上移一屏）。 */
function showList() {
  sheetScrollToSong();
  pageTarget = -W;
  inList = true;
  lv.set_text(listSub, '共 ' + SONGS.length + ' 首 · 下拉返回');
}

/* 收回播放页。 */
function showPlayer() {
  pageTarget = 0;
  inList = false;
}

/* 拖动开始 / 跟随 / 松手吸附。y 都是屏幕坐标。 */
function sheetPress(x, y) {
  sheetDragging = true;
  sheetLock = 0;
  pageStartY = pageY;
  sheetPressX = x;
  sheetPressY = y;
  sheetLastY = y;
  sheetLastT = os.uptime();
  sheetV = 0;
}

function sheetMove(x, y) {
  if (!sheetDragging) {
    return;
  }
  var dx = x - sheetPressX;
  var dy = y - sheetPressY;

  if (sheetLock === 0) {
    if (Math.abs(dx) < SHEET_SLOP && Math.abs(dy) < SHEET_SLOP) {
      return;                         /* 还在死区里：什么都不做         */
    }
    if (Math.abs(dy) > Math.abs(dx)) {
      sheetLock = 1;
      /* 抵消死区，锁定后从手指当前位置开始跟，避免页面跳一下 */
      pageStartY = pageY;
      sheetPressY = y;
    } else {
      sheetLock = 2;                  /* 横向手势：整个放手            */
      return;
    }
  }
  if (sheetLock !== 1) {
    return;
  }

  var t = os.uptime();
  var dt = t - sheetLastT;

  if (dt > 0) {
    sheetV = (y - sheetLastY) / dt;
    sheetLastY = y;
    sheetLastT = t;
  }
  pageY = pageStartY + (y - sheetPressY);
  pageApply();
}

function sheetRelease() {
  if (!sheetDragging) {
    return true;                      /* 没在拖长页：交给外面            */
  }
  sheetDragging = false;
  if (sheetLock !== 1) {
    sheetLock = 0;
    return true;                      /* 横向手势：页面没动，也不吸附   */
  }
  sheetLock = 0;

  /* 吸附：两个方向都只要 1/5 屏。
   *   从播放页往上拉    过 1/5 屏就展开；
   *   从列表往下拉      过 1/5 屏就收回；
   * 快速甩动（> 0.5 px/ms）按方向走，两种起点都一样。
   * 从半路开始（吸附动画途中又被按住）就按就近一端。 */
  var open;

  if (pageStartY <= -W + 1) {
    open = pageY < -W + W / 5 + 1;      /* 列表已开：拉回不足 1/5 屏就留着 */
  } else if (pageStartY >= -1) {
    open = pageY <= -W / 5;             /* 播放页：到 1/5 屏就展开 */
  } else {
    open = pageY < -W / 2;
  }

  if (sheetV < -0.5) {
    open = true;
  } else if (sheetV > 0.5) {
    open = false;
  }
  pageTarget = open ? -W : 0;
  inList = open;
  if (open) {
    sheetScrollToSong();
  }
  return false;                       /* 长页动过：整根手指归它          */
}

function select(i) {
  idx = i;
  posMs = 0;
  lastSec = -1;
  playing = true;
  refresh();
  audioStart();
  showPlayer();
}

/*---------------------------------------------------------------- 播放页 */
/* 进度条上的屏幕 x -> 曲目位置。只改画面，松手时再让声音跟上。 */
function seekPreview(sx) {
  var p = (sx - 93) / 280;
  if (p < 0) {
    p = 0;
  }
  if (p > 1) {
    p = 1;
  }
  posMs = p * durationMs();
  lv.set_value(ring, Math.floor(p * 1000));
  lv.set_size(fill, Math.floor(280 * p), 4);
  lv.set_pos(knob, 89 + Math.floor(280 * p), 322);
  lv.set_text(elapsedLbl, fmt(Math.floor(posMs / 1000)));
  lastSec = Math.floor(posMs / 1000);
}

function buildPlayer() {
  /* 页面直接挂在屏幕上（0 = 屏幕），坐标就是屏幕坐标；bg 只是铺在标题栏
   * 下沿的背景，不能当父对象，否则所有内容都会被整体下移 48 像素。 */
  lv.parent(0);
  playerPage = lv.panel(0, 0, W, W, -1);

  /* 之后创建的元件都属于这个页面，切页时一起隐藏。面板本来就不接收触摸
   * （lv.panel 默认不可点），顶部的标题栏、空白处都还能点 / 滑。 */
  lv.parent(playerPage);

  // 背景从标题栏下沿开始，颜色与标题栏衔接；它也是空白处的触摸基点
  bg = lv.panel(0, 48, W, W - 48, 0x0c1526);
  lv.set_gradient(bg, 0x04070f);
  lv.set_clickable(bg, true);

  /* 整页的纵向抓取层：播放页是一张能往上拉的长页，按住封面 / 空白把它往上
   * 拖，列表就跟着手指升起来；松手按位置和速度吸附（"侧吸"）。
   * 盖在封面、文字之下（它们都不接收点击），按钮之上（按钮后建，自己收
   * 自己的点击）。纵向拖动声明归自己，框架不会当成系统手势。 */
  sheetGrab = lv.panel(0, 0, W, W, -1);
  lv.set_clickable(sheetGrab, true);
  lv.on(sheetGrab, 'press', function () {
    sheetPress(lv.pointer_x(), lv.pointer_y());
    return true;                   /* 还没分方向：横向仍然可以翻页 */
  });
  lv.on(sheetGrab, 'move', function () {
    sheetMove(lv.pointer_x(), lv.pointer_y());
    return sheetLock !== 1;         /* 纵向锁定了就归我（false） */
  });
  lv.on(sheetGrab, 'release', sheetRelease);

  // 封面背后的光晕
  var glow = lv.panel(CX - 108, 47, 216, 216, 0x16224a, 108);
  lv.set_opa(glow, 140);

  // 进度环（外圈）：弧本身只画 0..1000 的进度，轨道是同一个弧的底色
  ring = lv.arc(CX - 105, 50, 210, 4, ACCENT, 0x232c46);

  // 旋转的小光点：沿封面外侧绕圈，播放时才转
  var orbit = lv.panel(CX - 4, 55, 8, 8, ACCENT, 4);
  lv.set_opa(orbit, 210);

  /* 圆形封面。宽高必须与 PNG 原始尺寸一致（176）：LVGL 只在“没有缩放”的
   * 绘制路径里做圆角裁剪，一旦拉伸就会画成方角。 */
  cover = lv.image(coverPath(idx), CX - 88, 67, 176, 176, 88);

  titleLbl = lv.label(SONGS[idx].t, 0, 0);
  lv.set_font(titleLbl, 'cjk22');
  lv.set_text_color(titleLbl, 0xf2f6ff);
  lv.align(titleLbl, 'top_mid', 0, 256);

  artistLbl = lv.label(SONGS[idx].a, 0, 0);
  lv.set_text_color(artistLbl, MUTED);
  lv.align(artistLbl, 'top_mid', 0, 285);

  // 频谱条
  for (var i = 0; i < 5; i++) {
    bars[i] = lv.panel(209 + i * 11, 317, 5, 4, 0x3d6fb8, 2);
  }

  // 进度条
  lv.panel(93, 324, 280, 4, 0x232c46, 2);
  fill = lv.panel(93, 324, 0, 4, ACCENT, 2);
  knob = lv.panel(89, 322, 8, 8, 0xf2f6ff, 4);

  /* 进度条的触摸区：比 4 px 的条高得多，手指才够得着。按下就返回 false
   * （"归我"），因此在这上面左右滑是拉进度，而不是系统翻页。 */
  seekHit = lv.panel(93, 306, 280, 36, 0x000000);
  lv.set_opa(seekHit, 0);
  lv.set_clickable(seekHit, true);
  lv.on(seekHit, 'press', function () {
    scrubbing = true;
    seekPreview(lv.pointer_x());
    return false;                   /* 这一下归进度条，到此为止 */
  });
  lv.on(seekHit, 'move', function () {
    if (scrubbing) {
      seekPreview(lv.pointer_x());
    }
    return false;
  });
  lv.on(seekHit, 'release', function () {
    if (!scrubbing) {
      return false;
    }
    scrubbing = false;
    lastSec = -1;
    /* 声音在同一时刻接上（下一轮循环仍从曲目开头开始）。 */
    if (os.audio && os.audio.seek) {
      os.audio.seek(Math.floor(posMs));
    }
    return false;                   /* 这一下归进度条 */
  });

  elapsedLbl = lv.label('0:00', 93, 334);
  lv.set_font(elapsedLbl, 14);
  lv.set_text_color(elapsedLbl, MUTED);

  totalLbl = lv.label(fmt(SONGS[idx].d), 347, 334);
  lv.set_font(totalLbl, 14);
  lv.set_text_color(totalLbl, MUTED);

  // 控制按钮
  var prev = lv.button('<', 131, 362);
  lv.set_size(prev, 52, 52);
  lv.set_radius(prev, 26);
  lv.set_color(prev, 0x1b2440);
  lv.set_text_color(prev, 0xeaf1ff);
  lv.set_font(prev, 28);
  pressFx(prev);
  lv.on(prev, 'click', function () {
    nextSong(-1);
  });

  playBtn = lv.button(playing ? '暂停' : '播放', CX - 32, 356);
  lv.set_size(playBtn, 64, 64);
  lv.set_radius(playBtn, 32);
  lv.set_color(playBtn, 0x2b6fd6);
  lv.set_gradient(playBtn, 0x5ad1ff);
  lv.set_text_color(playBtn, 0xf2f6ff);
  lv.set_font(playBtn, 'cjk22');
  pressFx(playBtn);
  lv.on(playBtn, 'click', function () {
    playing = !playing;
    lv.set_text(playBtn, playing ? '暂停' : '播放');
    if (playing) {
      /* 从当前位置接着放，不要每次都回到 0:00 —— 位置归零只属于换曲
       * （nextSong()）。 */
      audioStart();
    } else {
      audioStop();
    }
  });

  var next = lv.button('>', CX + 79, 362);
  lv.set_size(next, 52, 52);
  lv.set_radius(next, 26);
  lv.set_color(next, 0x1b2440);
  lv.set_text_color(next, 0xeaf1ff);
  lv.set_font(next, 28);
  pressFx(next);
  lv.on(next, 'click', function () {
    nextSong(1);
  });

  var listBtn = lv.button('列表', CX - 26, 424);
  lv.set_size(listBtn, 52, 24);
  lv.set_radius(listBtn, 12);
  lv.set_color(listBtn, 0x1a2540);
  lv.set_text_color(listBtn, 0xaebedd);
  lv.on(listBtn, 'click', showList);

  /* 每帧把光点重新摆到圆周上（见主循环） */
  orbitDot = orbit;
}

/*---------------------------------------------------------------- 列表页 */
function buildList() {
  lv.parent(0);
  /* 列表页是不透明的：它盖在播放页上（长页往上滑），底下的画面不该透出来。 */
  listPage = lv.panel(0, W, W, W, 0x0c1526);
  lv.set_gradient(listPage, 0x04070f);
  lv.parent(listPage);

  var hdr = lv.label('播放列表', 0, 0);
  lv.set_font(hdr, 'cjk22');
  lv.set_text_color(hdr, 0xf2f6ff);
  lv.align(hdr, 'top_mid', 0, 56);

  listSub = lv.label('共 ' + SONGS.length + ' 首 · 下拉返回', 0, 0);
  lv.set_text_color(listSub, MUTED);
  lv.align(listSub, 'top_mid', 0, 84);

  /* 标题这一条也能拖：往下拉把列表收回播放页（列表本身在它下面滚动，
   * 所以收起要有一个不与列表滚动冲突的抓取点）。 */
  var sheetBar = lv.panel(53, 40, 360, 64, -1);

  lv.set_clickable(sheetBar, true);
  lv.on(sheetBar, 'press', function () {
    sheetPress(lv.pointer_x(), lv.pointer_y());
    return true;                   /* 同 sheetGrab：方向未定 */
  });
  lv.on(sheetBar, 'move', function () {
    sheetMove(lv.pointer_x(), lv.pointer_y());
    return sheetLock !== 1;
  });
  lv.on(sheetBar, 'release', sheetRelease);

  // 可滚动容器：内容比它高，LVGL 自己跟手滚动并带惯性
  list = lv.scroll(93, 108, 280, 300, -1, 0);

  lv.parent(list);
  for (var i = 0; i < SONGS.length; i++) {
    var s = SONGS[i];
    var row = lv.panel(0, i * 68, 280, 60, i === idx ? CARD_SEL : CARD, 14);
    lv.set_clickable(row, true);

    lv.parent(row);
    lv.image(thumbPath(i), 10, 6, 48, 48, 12);

    var t = lv.label(s.t, 68, 9);
    lv.set_text_color(t, i === idx ? ACCENT : 0xeaf1ff);

    var a = lv.label(s.a, 68, 31);
    lv.set_text_color(a, MUTED);

    var d = lv.label(fmt(s.d), 236, 20);
    lv.set_font(d, 14);
    lv.set_text_color(d, MUTED);

    lv.parent(list);

    rows[i] = row;
    rowTitles[i] = t;

    bindRow(i, row);
  }
}

/* 每行的事件在自己的函数作用域里绑定，闭包里的 i / row 才是这一行的。 */
function bindRow(i, row) {
  lv.on(row, 'press', function () {
    lv.set_color(row, CARD_PRESS);
    return true;                   /* 只是配色，滚动 / 翻页照旧 */
  });
  lv.on(row, 'release', function () {
    lv.set_color(row, i === idx ? CARD_SEL : CARD);
    return true;
  });
  lv.on(row, 'click', function () {
    select(i);
  });
}

/*---------------------------------------------------------------- 主程序 */
function build() {
  /* 播放页 + 列表页上下相接，构成一张两屏高的长页（见 pageY）。背景在
   * 各页里，跟着页一起平移。 */
  buildPlayer();
  buildList();
}

build();

/* 首次打开不出声（playing 默认为 false）：界面停在第一首的 0:00，用户按
 * 「播放」才 audioStart()。已经在后台跑着的音乐不会走到这里 —— 回到前台
 * 用的是同一个脚本实例，状态接着走。 */
if (playing) {
  audioStart();
}

/* 返回键：列表页先退回播放页，再按一次才退出小程序 */
sys.onBack(function () {
  if (inList) {
    showPlayer();
    return true;
  }
  /* 已经回到播放页：请框架弹「结束应用 / 隐藏后台」，
   * 用户选完之前不动（返回 true = 这次返回到此为止）。 */
  sys.askBack();
  return true;
});

/* 回到前台：后台期间 lv.* 的写操作都被框架旁路了（界面还在，只是不画），
 * 所以回来先把整页重画一遍，再让下一帧接着推进度。 */
sys.onShow(function () {
  refresh();
  lv.set_text(elapsedLbl, fmt(Math.floor(posMs / 1000)));
});

/* 表冠：播放列表页上转一格滚一行（行距 68 = 行高 60 + 间距 8）。
 * 步进速度和方向是这一个列表自己的配置 —— 想更快就乘 2，想反向就把
 * lv.scroll_step() 的最后一个参数改成 true。
 * 列表页把转动消费掉（返回 false），框架就不会同时去翻一级界面。
 * 其它时候（播放页、或者手指正在拖长页）交还框架：转轮翻页。 */
var LIST_ROW = 68;

sys.onEncoder(function (type, delta, heldMs) {
  if (type === 'rotate' && inList && !sheetDragging) {
    lv.scroll_step(list, delta, LIST_ROW, false);
    return false;
  }
  return true;
});

/* 每帧：dt 是上一帧到现在经过的毫秒（框架算好的，隐藏到后台也不会断），
 * 进度、环、光点、频谱、声音全在这里推进。前台后台一视同仁。 */
sys.frame(function (dt) {
  var now = os.uptime();

  if (playing && !scrubbing) {
    posMs += dt;
    if (posMs >= durationMs()) {
      nextSong(1);
    }
  }

  var dur = durationMs();
  var p = posMs / dur;
  if (p > 1) {
    p = 1;
  }

  // 进度环、进度条、旋钮一起动
  lv.set_value(ring, Math.floor(p * 1000));
  var w = Math.floor(280 * p);
  lv.set_size(fill, w, 4);
  lv.set_pos(knob, 89 + w, 322);

  var sec = Math.floor(posMs / 1000);
  if (sec !== lastSec) {
    lastSec = sec;
    lv.set_text(elapsedLbl, fmt(sec));
  }

  // 长页吸附：松手后每帧向目标挪一段，越近越慢
  if (!sheetDragging && pageY !== pageTarget) {
    var d = pageTarget - pageY;
    var step = Math.max(14, Math.round(Math.abs(d) / 4));

    if (d > 0) {
      pageY += Math.min(step, d);
    } else {
      pageY -= Math.min(step, -d);
    }
    pageApply();
  }

  // 光点绕圈：播放时大约 6 秒一圈
  if (playing) {
    var ang = (now / 6000) * Math.PI * 2;
    lv.set_pos(orbitDot, Math.floor(CX - 4 + Math.cos(ang) * 96),
                       Math.floor(151 + Math.sin(ang) * 96));
  }

  // 频谱：每根柱子不同相位地跳动
  for (var i = 0; i < bars.length; i++) {
    var h = 4;
    if (playing) {
      h = 4 + Math.floor((Math.sin(now / 210 + i * 1.3) * 0.5 + 0.5) * 12);
    }
    lv.set_size(bars[i], 5, h);
    lv.set_pos(bars[i], 209 + i * 11, 321 - h);
  }

  // 声音：循环播放的数据由驱动在这次调用里补上，必须每帧问一次
  audioWatchdog(now);
}, 33);

/* 结束应用（结束应用 / sys.exit()）时声音由框架负责关掉：这个文件的顶层
 * 在注册完帧之后就返回了，不在这里做清理。 */
