#!/usr/bin/env python3
"""框架手势回归：把「该落在哪一页」变成可重放的断言。

启动 `output/wsnOS.exe watch`（带 WSN_UI_DBG=1），用投递鼠标消息的方式做
手势，然后读 `[ui] ...` 日志做判断 —— 不需要截图比对，也不依赖窗口焦点。

用例（都在本文件末尾的 CASES 里）：

    paging        左右翻一级页面，最后回到第 0 页
    edge_normal   拉开左侧应用列表、再推回去：必须落在主界面
    edge_fast     拉开后立刻推回（0~200 ms，撞上的正是打开动画和 nav_busy
                  窗口）：反复十次，每一次都必须落在主界面
    edge_other    上 / 下两块面板的开与关：同样必须回到主界面
    notif_scroll  通知列表里的纵向拖动归列表：滚动时框架不许拉页面
    app_return    应用列表里点一个应用 → 返回 → 隐藏后台：回到主界面
    grid_tap      打开应用列表后点磁贴：必须能启动（不启动说明触摸归属
                  把面板当成了"只许推回去"）

坐标是 466x466 的应用程序像素（`SetProcessDPIAware()` 之后客户区就是它）。

    python -I tools\\tests\\gesture_test.py                 # 自己起进程
    python -I tools\\tests\\gesture_test.py --no-launch     # 对着已开的窗口跑

退出码 0 = 全部通过。
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import os
import re
import subprocess
import sys
import time

user32 = ctypes.WinDLL("user32", use_last_error=True)

EnumProc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
user32.EnumWindows.argtypes = [EnumProc, wt.LPARAM]
user32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.PostMessageW.argtypes = [wt.HWND, ctypes.c_uint, wt.WPARAM, wt.LPARAM]
user32.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]

WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP = 0x0200, 0x0201, 0x0202

# 466x466 面板上的常用位置
CX, CY = 233, 233
EDGE_X = 6            # 左边缘（1/15 以内的起手带）
EDGE_TOP_Y = 6
EDGE_BOTTOM_Y = 460


def find_window():
    found = []

    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            buf = ctypes.create_unicode_buffer(64)
            user32.GetClassNameW(hwnd, buf, 64)
            if buf.value == "wsnOS_LCD_Window":
                found.append(hwnd)
                return False
        return True

    user32.EnumWindows(EnumProc(cb), 0)
    return found[0] if found else None


def lparam(x, y):
    return (y & 0xFFFF) << 16 | (x & 0xFFFF)


class Ui:
    def __init__(self, hwnd):
        self.h = hwnd
        user32.ShowWindow(self.h, 9)          # SW_RESTORE

    def post(self, msg, x, y, wparam=0):
        user32.PostMessageW(self.h, msg, wparam, lparam(int(x), int(y)))

    def click(self, x, y, hold_ms=60):
        self.post(WM_MOUSEMOVE, x, y)
        self.post(WM_LBUTTONDOWN, x, y, 1)
        time.sleep(hold_ms / 1000.0)
        self.post(WM_LBUTTONUP, x, y)

    def drag(self, x0, y0, x1, y1, ms=200, steps=None):
        steps = steps or max(3, int(ms / 16))
        self.post(WM_MOUSEMOVE, x0, y0)
        self.post(WM_LBUTTONDOWN, x0, y0, 1)
        time.sleep(0.03)
        for i in range(1, steps + 1):
            self.post(WM_MOUSEMOVE, x0 + (x1 - x0) * i // steps,
                      y0 + (y1 - y0) * i // steps, 1)
            time.sleep(ms / 1000.0 / steps)
        time.sleep(0.05)
        self.post(WM_LBUTTONUP, x1, y1)


class Log:
    """读被测进程的 stdout（[ui] 行就是断言依据）。"""

    def __init__(self, path):
        self.path = path

    def lines(self):
        try:
            with open(self.path, encoding="utf-8", errors="replace") as f:
                return f.read().splitlines()
        except FileNotFoundError:
            return []

    def last(self, pattern):
        rx = re.compile(pattern)
        for line in reversed(self.lines()):
            if rx.search(line):
                return line
        return ""

    def count(self, pattern):
        rx = re.compile(pattern)
        return sum(1 for line in self.lines() if rx.search(line))

    def wait(self, pattern, timeout=2.0):
        """等到日志里出现匹配 @p pattern 的行（返回它），超时返回 ""。

        测试不再靠固定 sleep：框架的轮询是 8 ms，落点动画 240 ms，点击还有
        400 ms 屏蔽窗 —— 固定等待既慢又会在边界上偶发失败。"""
        rx = re.compile(pattern)
        edge = time.time() + timeout
        while time.time() < edge:
            for line in reversed(self.lines()):
                if rx.search(line):
                    return line
            time.sleep(0.03)
        return ""


# ---------------------------------------------------------------------------
# 断言
# ---------------------------------------------------------------------------
def page_after_last_press(log):
    m = re.search(r"\[ui\] press .* page=(-?\d+)", log.last(r"\[ui\] press "))
    return int(m.group(1)) if m else None


def last_close_page(log):
    m = re.search(r"\[ui\] close edge \d+ \(page (-?\d+)", log.last(r"close edge"))
    return int(m.group(1)) if m else None


def probe(ui, log):
    """轻点一下主界面中心：等这次按下出现在日志里，读它带出的页号。"""
    n = log.count(r"\[ui\] press ")
    ui.click(CX, CY, 40)
    edge = time.time() + 2.0
    while time.time() < edge:
        if log.count(r"\[ui\] press ") > n:
            return page_after_last_press(log)
        time.sleep(0.03)
    return page_after_last_press(log)


# ---------------------------------------------------------------------------
# 用例
# ---------------------------------------------------------------------------

def close_count(log):
    return log.count(r"\[ui\] close edge")


def wait_close(log, n_before, timeout=2.0):
    """等第 n_before+1 次 close edge 出现，返回它带的页号。"""
    edge = time.time() + timeout
    while time.time() < edge:
        if close_count(log) > n_before:
            return last_close_page(log)
        time.sleep(0.03)
    return None


def edge_open(ui, log, x0, y0, x1, y1, ms=220):
    """拉开一块边缘页面，并等日志确认它真的开了。"""
    n = log.count(r"\[ui\] open edge ")
    ui.drag(x0, y0, x1, y1, ms)
    edge = time.time() + 2.0
    while time.time() < edge and log.count(r"\[ui\] open edge ") <= n:
        time.sleep(0.03)
    time.sleep(0.32)                    # EDGE_SLIDE_MS 260 + 余量：等它停稳
    return log.count(r"\[ui\] open edge ") > n


def edge_close(ui, log, x0, y0, x1, y1, ms=200):
    """把页面推回去，等 close edge 出现，返回它的页号（没出现返回 None）。"""
    n = close_count(log)
    ui.drag(x0, y0, x1, y1, ms)
    p = wait_close(log, n)
    time.sleep(0.28)                    # NAV_MS 220 + 余量：等收回动画结束
    return p


def case_home(ui, log):
    ui.click(CX, CY, 40)                       # 把焦点从任何残留状态挪开
    time.sleep(0.3)
    p = probe(ui, log)
    return (p == 0, "起点在第 %s 页" % p)


def case_paging(ui, log):
    ui.drag(375, CY, 90, CY, 200); time.sleep(0.9)
    p1 = probe(ui, log)
    ui.drag(90, CY, 375, CY, 200); time.sleep(0.9)
    p0 = probe(ui, log)
    return (p1 != 0 and p0 == 0, "翻页后 %s，回来 %s" % (p1, p0))


def case_edge_normal(ui, log):
    edge_open(ui, log, EDGE_X, CY, 300, CY)
    p = edge_close(ui, log, 300, CY, EDGE_X, CY)
    return (p == 0, "收页面落在第 %s 页" % p)


def case_edge_fast(ui, log):
    bad = []
    for gap in [0.0, 0.03, 0.06, 0.1, 0.15, 0.2, 0.25, 0.0, 0.12, 0.08]:
        edge_open(ui, log, EDGE_X, CY, 300, CY, 180)
        if gap:
            time.sleep(gap)
        p = edge_close(ui, log, 300, CY, EDGE_X, CY, 170)
        if p != 0:
            bad.append("gap=%.2f -> page %s" % (gap, p))
    return (not bad, "全部落在主界面" if not bad else "; ".join(bad))


def case_edge_other(ui, log):
    time.sleep(0.95)            # 上一个用例动过另一条边：等过 SHEET_SETTLE_MS
    edge_open(ui, log, CX, EDGE_TOP_Y, CX, 260)
    top = edge_close(ui, log, CX, 260, CX, EDGE_TOP_Y)
    # 页面刚动过之后 SHEET_SETTLE_MS（900 ms）内不允许拉起**另一条**边的
    # 页面（同一个页面拉回来是允许的），这是设计行为，用例得等过这个窗口。
    time.sleep(0.95)
    edge_open(ui, log, CX, EDGE_BOTTOM_Y, CX, 80)
    bottom = edge_close(ui, log, CX, 80, CX, EDGE_BOTTOM_Y)
    return (top == 0 and bottom == 0, "上 %s，下 %s" % (top, bottom))


def case_notif_scroll(ui, log):
    """通知列表里的纵向拖动归列表。

    防的是两个叠在一起的坑：① 列表里的一行也被当成"可滚容器"（它一像素也
    滚不动），框架于是抢走整页；② 列表滚到头的那一帧把手势中途交给框架，
    用户下拉列表、刚到顶，页面就被拽下去收掉了。两次拖动都不许出现
    `edge drag`、也不许 `close edge`。"""
    time.sleep(0.95)            # 上一个用例动过另一条边
    if not edge_open(ui, log, CX, EDGE_BOTTOM_Y, CX, 80):
        return (False, "通知中心没打开")

    n_drag = log.count(r"\[ui\] edge drag ")
    n_close = close_count(log)
    ui.drag(233, 330, 233, 200, 200)        # 上滚：列表跟着走，页面不准动
    time.sleep(0.7)
    ui.drag(233, 200, 233, 340, 200)        # 下滚回顶部：到顶那一下也不准收
    time.sleep(0.7)

    bad = []
    if log.count(r"\[ui\] edge drag ") > n_drag:
        bad.append("框架中途接管了列表的拖动")
    if close_count(log) > n_close:
        bad.append("列表滚动把页面收掉了")

    # 列表已经在顶部，这时候下拉才是"收页面"（页脚也是这么写的）。
    p = None
    for _ in range(3):
        p = edge_close(ui, log, 233, 250, 233, 430)
        if p is not None:
            break
    return (not bad and p == 0,
            "列表全程归列表" if not bad else "; ".join(bad))


def launched_count(log):
    return log.count(r"-> foreground") + log.count(r"\[sys\] launching")


def case_grid_tap(ui, log):
    time.sleep(0.95)            # 同上：换成另一条边之前等过 settle 窗口
    edge_open(ui, log, EDGE_X, CY, 300, CY)
    n0 = log.count(r"\[ui\] press ")
    base = launched_count(log)
    for _ in range(2):                          # 面板刚开时点一次可能落在动画上
        ui.click(93, 180, 80)                   # 第一个磁贴（抖音）
        edge = time.time() + 2.5
        while time.time() < edge and launched_count(log) <= base:
            time.sleep(0.05)
        if launched_count(log) > base:
            break
    launched = launched_count(log) - base
    # 返回：抖音没有 sys.onBack、也没有 sys.askBack() —— 按标准直接结束应用。
    ui.click(183, 42, 60)
    time.sleep(1.0)
    p = probe(ui, log)
    return (launched > 0 and p == 0,
            "启动=%s，返回后第 %s 页（press 行 %d）" % (launched, p, n0))


def go_page(ui, log, want, tries=6):
    """往后翻到第 want 页（环形分页器，只往一个方向翻）。"""
    for _ in range(tries):
        if probe(ui, log) == want:
            return True
        ui.drag(375, CY, 90, CY, 200)
        time.sleep(0.8)
    return probe(ui, log) == want


def case_music_seek(ui, log):
    """音乐页进度条上横向拖：控件声明了横向拖动（lv.claim_drag），所以这
    一根手指归它 —— 框架不翻页，分页器也不许动。"""
    if not go_page(ui, log, 4):
        return (False, "没能翻到音乐页")
    before = log.count(r"\[ui\] page \d+ ->")
    ui.drag(95, 324, 345, 324, 220)             # seekHit：app (93..373, 306..342)
    time.sleep(0.8)
    after = log.count(r"\[ui\] page \d+ ->")
    p = probe(ui, log)
    return (after == before and p == 4,
            "页号变化 %d->%d，最后第 %s 页" % (before, after, p))


CASES = [
    ("home", case_home),
    ("paging", case_paging),
    ("edge_normal", case_edge_normal),
    ("edge_fast", case_edge_fast),
    ("edge_other", case_edge_other),
    ("notif_scroll", case_notif_scroll),
    ("grid_tap", case_grid_tap),
    ("music_seek", case_music_seek),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join("output", "wsnOS.exe"))
    ap.add_argument("--log", default=os.path.join("output", "gesture_test.log"))
    ap.add_argument("--no-launch", action="store_true",
                    help="窗口已经开着（日志由调用者指定）")
    ap.add_argument("--only", default="", help="只跑这些用例，逗号分隔")
    args = ap.parse_args()

    try:
        user32.SetProcessDPIAware()            # 客户区 == 466x466 应用像素
    except OSError:
        pass

    proc = None
    cfg_saved = None
    cfg_path = os.path.join("fs_win32", "watch", "home.cfg")
    if not args.no_launch:
        # 主界面固定成 C 日历：JS 主界面一启动就独占 UI 任务，手指上去时
        # 框架可能正在跑脚本，手势时序不可控（这是之前 paging 偶发失败的原因）。
        # 用户原选择在结束时恢复。
        if os.path.exists(cfg_path):
            with open(cfg_path, "rb") as f:
                cfg_saved = f.read()
            # 整个文件钉成仓库默认：一级页面的**顺序和数量**决定"音乐在第几页"，
            # 用户改过设置（增删 / 调序）后测试仍然要可复现。退出时恢复。
            with open(cfg_path, "wb") as f:
                f.write(b"c:calendar\n"
                        b"js:watch/apps/douyin/main.js\n"
                        b"js:watch/apps/video/main.js\n"
                        b"js:watch/apps/map/main.js\n"
                        b"js:watch/apps/music/main.js\n")
        # 上一轮可能还没退干净：残留的窗口会让新进程找不到自己的窗口。
        subprocess.run(["taskkill", "/IM", os.path.basename(args.exe), "/F"],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(0.5)
        os.makedirs(os.path.dirname(args.log) or ".", exist_ok=True)
        env = dict(os.environ, WSN_UI_DBG="1", WSN_LOGWIN="0")
        logf = open(args.log, "w", encoding="utf-8")
        proc = subprocess.Popen([args.exe, "watch"], env=env,
                                stdout=logf, stderr=subprocess.STDOUT)

    hwnd = None
    for _ in range(120):
        hwnd = find_window()
        if hwnd is not None:
            break
        time.sleep(0.25)
    if hwnd is None:
        print("FAIL: 找不到 wsnOS_LCD_Window")
        if proc:
            proc.kill()
        return 2

    ui = Ui(hwnd)
    log = Log(args.log)
    time.sleep(1.2)                            # 等框架把第一页画出来

    only = set(x for x in args.only.split(",") if x)
    failed = 0
    try:
        for name, fn in CASES:
            if only and name not in only:
                continue
            ok, detail = fn(ui, log)
            print("%-4s %-12s %s" % ("PASS" if ok else "FAIL", name, detail))
            if not ok:
                failed += 1
    finally:
        if proc:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
        if cfg_saved is not None:
            with open(cfg_path, "wb") as f:
                f.write(cfg_saved)

    print("%d/%d passed" % (len(CASES) - failed if not only else
                            len(only) - failed, len(only) or len(CASES)))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
