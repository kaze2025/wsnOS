#!/usr/bin/env python3
"""录制 watch 演示视频（Windows 模拟器）。

启动 output/wsnOS.exe watch，把 LCD 客户区（466x466）用 ffmpeg/gdigrab 录成
MP4，同时在时间轴上投递鼠标消息做翻页 / 边缘页 / 小程序的手势。

    python tools/scripts/record_watch_demo.py
    python tools/scripts/record_watch_demo.py --out docs/media/watch-demo.mp4

依赖：ffmpeg（PATH 上，或设置 IMAGEIO_FFMPEG_EXE 指向 ffmpeg 可执行文件）。
只用到标准库 + Win32 消息，不依赖 mss / PIL。

录制期间窗口会被置顶并移到 (120,120)，结束后恢复原位置。
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import os
import shutil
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
user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int,
                                ctypes.c_int, ctypes.c_int, ctypes.c_uint]
user32.GetClientRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.ClientToScreen.argtypes = [wt.HWND, ctypes.POINTER(wt.POINT)]
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]

WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP = 0x0200, 0x0201, 0x0202

HWND_TOPMOST = wt.HWND(-1)
SWP_NOSIZE, SWP_SHOWWINDOW = 0x0001, 0x0040

CX, CY = 233, 233
EDGE_X, EDGE_TOP_Y, EDGE_BOTTOM_Y = 6, 6, 460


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
        user32.ShowWindow(self.h, 9)  # SW_RESTORE

    def post(self, msg, x, y, wparam=0):
        user32.PostMessageW(self.h, msg, wparam, lparam(int(x), int(y)))

    def click(self, x, y, hold_ms=60):
        self.post(WM_MOUSEMOVE, x, y)
        self.post(WM_LBUTTONDOWN, x, y, 1)
        time.sleep(hold_ms / 1000.0)
        self.post(WM_LBUTTONUP, x, y)

    def drag(self, x0, y0, x1, y1, ms=200):
        steps = max(3, int(ms / 16))
        self.post(WM_MOUSEMOVE, x0, y0)
        self.post(WM_LBUTTONDOWN, x0, y0, 1)
        time.sleep(0.03)
        for i in range(1, steps + 1):
            self.post(WM_MOUSEMOVE,
                      x0 + (x1 - x0) * i // steps,
                      y0 + (y1 - y0) * i // steps, 1)
            time.sleep(ms / 1000.0 / steps)
        time.sleep(0.05)
        self.post(WM_LBUTTONUP, x1, y1)


def ffmpeg_bin():
    exe = shutil.which("ffmpeg")
    if exe:
        return exe
    exe = os.environ.get("IMAGEIO_FFMPEG_EXE")
    if exe and os.path.exists(exe):
        return exe
    try:
        import imageio_ffmpeg  # 可选：pip install imageio-ffmpeg
        return imageio_ffmpeg.get_ffmpeg_exe()
    except Exception:
        return None


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(root, "output", "wsnOS.exe"))
    ap.add_argument("--out", default=os.path.join(root, "docs", "media",
                                                 "watch-demo.mp4"))
    ap.add_argument("--seconds", type=float, default=33.0)
    args = ap.parse_args()

    ffmpeg = ffmpeg_bin()
    if ffmpeg is None:
        print("找不到 ffmpeg：装一个或设置 IMAGEIO_FFMPEG_EXE")
        return 2
    if not os.path.exists(args.exe):
        print("找不到模拟器：", args.exe)
        return 2

    try:
        user32.SetProcessDPIAware()
    except OSError:
        pass

    os.makedirs(os.path.dirname(args.out), exist_ok=True)

    subprocess.run(["taskkill", "/IM", os.path.basename(args.exe), "/F"],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.4)

    env = dict(os.environ, WSN_LOGWIN="0")
    proc = subprocess.Popen([args.exe, "watch"], env=env, cwd=root,
                            stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)

    hwnd = None
    for _ in range(120):
        hwnd = find_window()
        if hwnd is not None:
            break
        time.sleep(0.25)
    if hwnd is None:
        proc.kill()
        print("找不到 wsnOS_LCD_Window")
        return 2

    old = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(old))
    user32.SetWindowPos(hwnd, HWND_TOPMOST, 120, 120, 0, 0,
                        SWP_NOSIZE | SWP_SHOWWINDOW)
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.5)

    rc = wt.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rc))
    pt = wt.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(pt))
    w, h = rc.right - rc.left, rc.bottom - rc.top
    print("录制区域 %dx%d @ (%d,%d)" % (w, h, pt.x, pt.y))

    cmd = [ffmpeg, "-y", "-loglevel", "error",
           "-f", "gdigrab", "-framerate", "30", "-draw_mouse", "0",
           "-offset_x", str(pt.x), "-offset_y", str(pt.y),
           "-video_size", "%dx%d" % (w, h), "-i", "desktop",
           "-t", "%.2f" % args.seconds,
           "-c:v", "libx264", "-preset", "medium", "-crf", "20",
           "-pix_fmt", "yuv420p", "-movflags", "+faststart", args.out]
    rec = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    ui = Ui(hwnd)
    t0 = time.monotonic()

    def at(t):
        d = t0 + t - time.monotonic()
        if d > 0:
            time.sleep(d)

    try:
        # 0.0 - 2.0 主界面（日历）
        at(2.0)
        # 翻到第 1 页（抖音），再翻到第 2 页（视频）
        ui.drag(375, CY, 90, CY, 200); at(3.0)
        ui.drag(375, CY, 90, CY, 200); at(5.4)
        # 回到第 0 页
        ui.drag(90, CY, 375, CY, 200); at(6.3)
        ui.drag(90, CY, 375, CY, 200); at(7.2)
        # 下拉控制中心
        ui.drag(CX, EDGE_TOP_Y, CX, 260, 220); at(9.0)
        ui.drag(CX, 260, CX, EDGE_TOP_Y, 200); at(9.9)
        # 上拉通知中心
        ui.drag(CX, EDGE_BOTTOM_Y, CX, 80, 220); at(11.7)
        ui.drag(CX, 80, CX, EDGE_BOTTOM_Y, 200); at(12.6)
        # 左边缘应用列表（停 2 秒看清楚磁贴）-> 点第一个磁贴 -> 应用内 -> 返回
        ui.drag(EDGE_X, CY, 300, CY, 220); at(14.6)
        ui.click(93, 180, 80); at(17.7)
        ui.click(183, 42, 60); at(18.9)
        # 翻到音乐页，拖进度条
        for i in range(4):
            at(19.0 + i * 1.0)
            ui.drag(375, CY, 90, CY, 200)
        at(24.5)
        ui.drag(95, 324, 345, 324, 220); at(26.0)
        # 翻回主界面收尾
        for i in range(4):
            at(26.5 + i * 0.95)
            ui.drag(90, CY, 375, CY, 200)
        at(args.seconds)
    finally:
        try:
            rec.wait(timeout=args.seconds + 10)
        except subprocess.TimeoutExpired:
            rec.kill()
        proc.kill()
        user32.SetWindowPos(hwnd, wt.HWND(0), old.left, old.top, 0, 0,
                            SWP_NOSIZE | SWP_SHOWWINDOW)

    err = rec.stderr.read().decode("utf-8", "replace").strip()
    if rec.returncode != 0:
        print("ffmpeg 失败：", err[-800:])
        return 1
    print("已生成", args.out, "%.1f MB" % (os.path.getsize(args.out) / 1e6))
    return 0


if __name__ == "__main__":
    sys.exit(main())
