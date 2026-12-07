#!/usr/bin/env python3
"""旋转编码器（表冠）回归：滚轮 / 中键 → /vbus/encoder → sys.onEncoder()。

起一个 `output/wsnOS.exe watch`，在应用列表里打开「编码器」演示，然后用
投递窗口消息的方式转滚轮、按中键，读演示程序打出的 `[enc-demo] ...` 日志
判断语义 —— 和 gesture_test.py 一样，不截图、不依赖窗口焦点。

用例：

    shell    主界面上转一格 → 框架接住，翻到相邻的一级界面（再转回来）
    rotate   滚轮 +3 / -3 格（中间隔过防抖窗口）→ delta=3 / delta=-3
    debounce 反向防抖：顺转时蹦出来的一格反向被丢掉，安静过窗口后
             的真实反向照常放行
    click    短按 → down、up，300 ms 连击窗口过后一个 click
    double   两下短按 → 一个 double（不会先冒 click）
    long     按住 2.4 s → 每 1 s 一次 long，held 是已经按住的毫秒数

应用内的四个用例同时验证冒泡的"消费"一侧：演示程序没返回 true，所以框架
不翻页。框架那一侧由 shell 用例在**没有应用**的主界面上验证。

鼠标的映射（见 bdd/bdd_lcd/bdd_lcd_win32.c）：

    WM_MOUSEWHEEL          -> bdd_encoder_feed_wheel()   （1/120 格累加成整格）
    WM_MBUTTONDOWN / UP    -> bdd_encoder_feed_button()

WM_MOUSEWHEEL 带的是**屏幕**坐标，所以脚本先 ClientToScreen() 把面板中心
换算过去；驱动只看落在面板里的滚轮，鼠标不在面板上时事件不会进来。

    python -I tools\\tests\\encoder_test.py

退出码 0 = 全部通过。
"""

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
user32.ClientToScreen.argtypes = [wt.HWND, ctypes.POINTER(wt.POINT)]

WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP = 0x0200, 0x0201, 0x0202
WM_MBUTTONDOWN, WM_MBUTTONUP = 0x0207, 0x0208
WM_MOUSEWHEEL = 0x020A

CX, CY = 233, 233
EDGE_X = 6                      # 左边缘起手带（1/15 屏以内）


def find_window():
    found = []

    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            buf = ctypes.create_unicode_buffer(64)
            user32.GetClassNameW(hwnd, buf, 64)
            if buf.value == "wsnOS_LCD_Window":
                found.append(hwnd)
        return True

    user32.EnumWindows(EnumProc(cb), 0)
    return found[0] if found else None


def lparam(x, y):
    return ((int(y) & 0xFFFF) << 16) | (int(x) & 0xFFFF)


class Ui:
    def __init__(self, hwnd):
        self.h = hwnd
        user32.ShowWindow(self.h, 9)          # SW_RESTORE
        self.origin = wt.POINT(0, 0)
        user32.ClientToScreen(self.h, ctypes.byref(self.origin))

    def post(self, msg, x, y, wparam=0):
        user32.PostMessageW(self.h, msg, wparam, lparam(x, y))

    def click(self, x, y, hold_ms=60):
        self.post(WM_MOUSEMOVE, x, y)
        self.post(WM_LBUTTONDOWN, x, y, 1)
        time.sleep(hold_ms / 1000.0)
        self.post(WM_LBUTTONUP, x, y)

    def drag(self, x0, y0, x1, y1, ms=240):
        steps = max(3, int(ms / 16))
        self.post(WM_MOUSEMOVE, x0, y0)
        self.post(WM_LBUTTONDOWN, x0, y0, 1)
        time.sleep(0.03)
        for i in range(1, steps + 1):
            self.post(WM_MOUSEMOVE, x0 + (x1 - x0) * i // steps,
                      y0 + (y1 - y0) * i // steps, 1)
            time.sleep(ms / 1000.0 / steps)
        time.sleep(0.05)
        self.post(WM_LBUTTONUP, x1, y1)

    def wheel(self, notches, x=CX, y=CY):
        """滚轮 @p notches 格；WM_MOUSEWHEEL 的坐标是屏幕坐标。"""
        sx = self.origin.x + x
        sy = self.origin.y + y
        delta = notches * 120
        self.post(WM_MOUSEWHEEL, sx, sy, (delta & 0xFFFF) << 16)

    def mdown(self, x=CX, y=CY):
        self.post(WM_MBUTTONDOWN, x, y, 1)

    def mup(self, x=CX, y=CY):
        self.post(WM_MBUTTONUP, x, y)


class Log:
    def __init__(self, path):
        self.path = path

    def text(self):
        try:
            with open(self.path, encoding="utf-8", errors="replace") as f:
                return f.read()
        except FileNotFoundError:
            return ""

    def wait(self, pattern, timeout=2.0, start=0):
        """等到 @p start 之后出现匹配 @p pattern 的行（返回 bool）。"""
        rx = re.compile(pattern)
        end = time.time() + timeout
        while time.time() < end:
            if rx.search(self.text()[start:]):
                return True
            time.sleep(0.04)
        return False

    def since(self, mark):
        return self.text()[mark:]


def probe_page(ui, log):
    """轻点一下面板中心，读 `[ui] press ... page=N` 里带出的页号。

    和 gesture_test.py 的 probe 一样：框架在调试日志里记着当前落在第几页，
    不用截图。"""
    n = log.text().count("[ui] press ")
    ui.click(CX, CY, 40)
    end = time.time() + 2.0
    page = None
    while time.time() < end:
        text = log.text()
        if text.count("[ui] press ") > n:
            m = re.findall(r"\[ui\] press .* page=(-?\d+)", text)
            page = int(m[-1]) if m else None
            break
        time.sleep(0.03)
    # 等这一下松开：框架在手指还按着的时候会忽略表冠的转动。
    time.sleep(0.12)
    return page


def open_encoder_app(ui, log):
    """拉开左侧应用列表，点「编码器」磁贴。

    磁贴顺序跟着 fs 的目录顺序走，所以不赌第一个是谁：按 4 列的网格坐标
    挨个点，日志里出现 `launching .../apps/encoder/main.js` 就停。"""
    time.sleep(0.9)                         # 让上一块面板的先动完（settle）
    ui.drag(EDGE_X, CY, 300, CY)
    time.sleep(0.9)                         # 面板打开动画 260 ms + 余量

    for pt in [(188, 160), (283, 160), (378, 160),
               (94, 300), (188, 300), (283, 300), (378, 300)]:
        ui.click(*pt, hold_ms=80)
        if log.wait(r"launching watch/apps/encoder/main\.js", 2.0):
            time.sleep(0.8)                 # 等脚本建完界面、注册 onEncoder
            return True
        time.sleep(0.4)
    return False


def main():
    exe = os.path.join("output", "wsnOS.exe")
    log_path = os.path.join("output", "encoder_test.log")

    try:
        user32.SetProcessDPIAware()         # 客户区 == 466x466 应用像素
    except OSError:
        pass

    # 主界面和一级页面的组成固定成仓库默认：shell 用例要数页号。用户的
    # home.cfg 在退出时恢复（与 gesture_test.py 相同）。
    cfg_path = os.path.join("fs_win32", "watch", "home.cfg")
    cfg_saved = None
    if os.path.exists(cfg_path):
        with open(cfg_path, "rb") as f:
            cfg_saved = f.read()
        with open(cfg_path, "wb") as f:
            f.write(b"c:calendar\n"
                    b"js:watch/apps/douyin/main.js\n"
                    b"js:watch/apps/video/main.js\n"
                    b"js:watch/apps/map/main.js\n"
                    b"js:watch/apps/music/main.js\n")

    subprocess.run(["taskkill", "/IM", os.path.basename(exe), "/F"],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.5)

    logf = open(log_path, "w", encoding="utf-8")
    # WSN_UI_DBG=1：框架要打 [ui] press（页号）和 [ui] encoder turn。
    env = dict(os.environ, WSN_UI_DBG="1", WSN_LOGWIN="0")
    proc = subprocess.Popen([exe, "watch"], env=env,
                            stdout=logf, stderr=subprocess.STDOUT)

    failed = 0
    checks = 0

    def check(name, ok, detail=""):
        nonlocal failed, checks
        checks += 1
        print("%-4s %-12s %s" % ("PASS" if ok else "FAIL", name, detail))
        if not ok:
            failed += 1

    try:
        hwnd = None
        for _ in range(120):
            hwnd = find_window()
            if hwnd is not None:
                break
            time.sleep(0.25)
        if hwnd is None:
            print("FAIL: 找不到 wsnOS_LCD_Window")
            return 2

        ui = Ui(hwnd)
        log = Log(log_path)
        time.sleep(1.2)

        m = re.search(r"reverse debounce (\d+) ms", log.text())
        win = int(m.group(1)) / 1000.0 if m else 0.12
        turn_wait = win + 0.3          # 真实反向要先安静超过防抖窗口
        check("device", "[encoder]" in log.text() and
                        "rotary encoder ready" in log.text(),
              "debounce %.0f ms" % (win * 1000))

        # 0. 主界面（没有应用）：事件冒到框架，转动 = 左右切换一级界面。
        p0 = probe_page(ui, log)
        m = len(log.text())
        ui.wheel(1)
        next_ok = log.wait(r"\[ui\] encoder turn \+1", 1.5, m)
        time.sleep(0.5)                     # PAGER_SNAP_MS 240 + 余量
        p1 = probe_page(ui, log)
        time.sleep(turn_wait)
        m = len(log.text())
        ui.wheel(-1)
        prev_ok = log.wait(r"\[ui\] encoder turn -1", 1.5, m)
        time.sleep(0.5)
        p2 = probe_page(ui, log)

        # 末端：从主界面往左转过第 0 页 → 最后一页（环形），再往右转回来。
        m = len(log.text())
        ui.wheel(-1)
        wrap_ok = log.wait(r"\[ui\] encoder turn -1", 1.5, m)
        time.sleep(0.5)
        p_last = probe_page(ui, log)
        time.sleep(turn_wait)
        m = len(log.text())
        ui.wheel(1)
        back_ok = log.wait(r"\[ui\] encoder turn \+1", 1.5, m)
        time.sleep(0.5)
        p_home = probe_page(ui, log)

        check("shell", p0 == 0 and next_ok and prev_ok and p1 == 1 and p2 == 0,
              "page %s -> %s -> %s" % (p0, p1, p2))
        check("wrap", wrap_ok and back_ok and p_last == 4 and p_home == 0,
              "page 0 -> %s -> %s" % (p_last, p_home))

        opened = open_encoder_app(ui, log)
        check("open", opened)
        if not opened:
            return 1

        # 1. 转动：+3 格、-3 格。中间读一次日志，断言各自的方向和大小。
        m = len(log.text())
        ui.wheel(3)
        ok_pos = log.wait(r"rotate delta=[2-9]", 1.5, m)
        time.sleep(turn_wait)               # 反向要隔过防抖窗口
        m = len(log.text())
        ui.wheel(-3)
        ok_neg = log.wait(r"rotate delta=-[2-9]", 1.5, m)
        check("rotate", ok_pos and ok_neg)

        # 1b. 反向防抖：顺着转的时候蹦出来的一格反方向（往下滚突然来一次
        #     "往上回滚"）要被丢掉；安静超过窗口之后的真实反向要放行。
        time.sleep(turn_wait)               # 上一段以 -3 结束，先让方向"清零"
        m = len(log.text())
        for _ in range(3):
            ui.wheel(1)
            time.sleep(0.05)
        ui.wheel(-1)                        # 噪声：距上一格 ~50 ms < 窗口
        time.sleep(0.05)
        for _ in range(2):
            ui.wheel(1)
            time.sleep(0.05)
        time.sleep(0.5)
        rot = [int(x) for x in re.findall(r"rotate delta=([-+]?\d+)",
                                          log.since(m))]
        jitter_ok = bool(rot) and all(d > 0 for d in rot) and sum(rot) == 5

        time.sleep(turn_wait)               # 真实反向：先安静过窗口
        m = len(log.text())
        ui.wheel(-1)
        rev_ok = log.wait(r"rotate delta=-[1-9]", 1.5, m)
        check("debounce", jitter_ok and rev_ok,
              "noise dropped: %s, reverse accepted: %s" % (rot, rev_ok))

        # 2. 单击：down / up 立刻到，click 等连击窗口（300 ms）过后到。
        m = len(log.text())
        ui.mdown()
        time.sleep(0.08)
        ui.mup()
        got = log.wait(r"click delta=0", 1.5, m)
        body = log.since(m)
        check("click", got and "down delta=0" in body and
                       "up delta=0" in body)

        # 3. 连击：两下短按，间隔 120 ms。
        m = len(log.text())
        ui.mdown()
        time.sleep(0.06)
        ui.mup()
        time.sleep(0.12)
        ui.mdown()
        time.sleep(0.06)
        ui.mup()
        got = log.wait(r"\bdouble delta=0", 1.5, m)
        check("double", got and "click delta=0" not in log.since(m))

        # 4. 长按：按住 2.4 s，报告 held = 1000、2000……
        m = len(log.text())
        ui.mdown()
        time.sleep(2.4)
        ui.mup()
        time.sleep(0.4)
        longs = [int(x) for x in re.findall(r"long delta=0 held=(\d+)",
                                            log.since(m))]
        check("long", len(longs) >= 2 and longs[0] >= 900 and
                      longs[-1] - longs[0] >= 900, str(longs))

        check("clean", "exception" not in log.text())
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        logf.close()
        if cfg_saved is not None:
            with open(cfg_path, "wb") as f:
                f.write(cfg_saved)

    print("%d/%d passed" % (checks - failed, checks))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
