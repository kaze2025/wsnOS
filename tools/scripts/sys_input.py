#!/usr/bin/env python3
"""驱动 wsnOS 系统框架模拟器并抓取截图。

这是 sys_input.ps1 的 Python 版本（部分机器的策略禁止执行 PowerShell
脚本）。它直接把鼠标消息投递给窗口，所以窗口不必处于焦点状态，
并且可以用 PrintWindow 截图。

坐标是 466x466 圆形面板的应用程序像素（0..465），原点在客户区左上角。
而截图拍的是整个窗口（包括标题栏），所以从截图上读到的位置是
`client + (frame_dx, frame_dy)`；每次运行会打印一次这些偏移
（"frame dx dy ..."），用于在两种坐标之间换算。

    python -I tools\\scripts\\sys_input.py click -X 233 -Y 233
    python -I tools\\scripts\\sys_input.py hold -X 233 -Y 233 -HoldMs 900
    python -I tools\\scripts\\sys_input.py swipe -X0 130 -Y0 233 -X1 350 -Y1 233
    python -I tools\\scripts\\sys_input.py drag -X0 380 -Y0 233 -X1 120 -Y1 233 \
        -Screenshot mid.png            # 按下、移动、截图，不松开
    python -I tools\\scripts\\sys_input.py drag ... -Release -Screenshot after.png
    python -I tools\\scripts\\sys_input.py shot -Screenshot face.png
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import time

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)


class RECT(ctypes.Structure):
    _fields_ = [("left", ctypes.c_long), ("top", ctypes.c_long),
                ("right", ctypes.c_long), ("bottom", ctypes.c_long)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", ctypes.c_uint32), ("biWidth", ctypes.c_long),
                ("biHeight", ctypes.c_long), ("biPlanes", ctypes.c_uint16),
                ("biBitCount", ctypes.c_uint16), ("biCompression", ctypes.c_uint32),
                ("biSizeImage", ctypes.c_uint32), ("biXPelsPerMeter", ctypes.c_long),
                ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", ctypes.c_uint32),
                ("biClrImportant", ctypes.c_uint32)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", ctypes.c_uint32 * 3)]


user32.GetWindowTextLengthW.argtypes = [wt.HWND]
user32.GetWindowTextW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(RECT)]
user32.GetClientRect.argtypes = [wt.HWND, ctypes.POINTER(RECT)]
user32.ClientToScreen.argtypes = [wt.HWND, ctypes.POINTER(wt.POINT)]
user32.PostMessageW.argtypes = [wt.HWND, ctypes.c_uint, wt.WPARAM, wt.LPARAM]
user32.PrintWindow.argtypes = [wt.HWND, wt.HDC, ctypes.c_uint]
user32.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]
user32.SetForegroundWindow.argtypes = [wt.HWND]
user32.SetProcessDPIAware.restype = wt.BOOL
user32.GetDpiForWindow.argtypes = [wt.HWND]
gdi32.CreateCompatibleDC.argtypes = [wt.HDC]
gdi32.CreateCompatibleBitmap.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int]
gdi32.SelectObject.argtypes = [wt.HDC, wt.HGDIOBJ]
gdi32.GetDIBits.argtypes = [wt.HDC, wt.HBITMAP, ctypes.c_uint, ctypes.c_uint,
                            ctypes.c_void_p, ctypes.POINTER(BITMAPINFO),
                            ctypes.c_uint]

WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202


def find_window(title_part="系统框架"):
    # 框架窗口标题是 "wsnOS 系统框架"（由产品通过
    # sys_framework_config_t 传入）。只匹配其中一个词会有歧义——
    # "wsnOS-src - Visual Studio Code" 也含仓库名——所以两个词都要匹配；
    # 后面的回退项让旧版本（"wsnOS 智能手表"）仍能工作。
    for parts in ((title_part, "wsnOS"), ("wsnOS",), ("Watch", "wsnOS")):
        hwnd = _find_window(parts)
        if hwnd is not None:
            return hwnd
    return None


def _find_window(parts):
    if isinstance(parts, str):
        parts = (parts,)
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        n = user32.GetWindowTextLengthW(hwnd)
        if n <= 0:
            return True
        buf = ctypes.create_unicode_buffer(n + 1)
        user32.GetWindowTextW(hwnd, buf, n + 1)
        if all(p in buf.value for p in parts):
            found.append(hwnd)
            return False
        return True

    user32.EnumWindows(cb, 0)
    return found[0] if found else None


def make_lparam(x, y):
    return ctypes.c_long(((int(y) & 0xFFFF) << 16) | (int(x) & 0xFFFF)).value


class Driver:
    def __init__(self, title_part="系统框架"):
        # 首先声明 DPI 感知：这样投递的坐标与窗口自身使用的像素空间一致。
        try:
            user32.SetProcessDPIAware()
        except OSError:
            pass
        self.hwnd = find_window(title_part)
        if self.hwnd is None:
            raise SystemExit("WINDOW_NOT_FOUND")
        self.dpi = user32.GetDpiForWindow(self.hwnd) or 96
        user32.ShowWindow(self.hwnd, 9)      # SW_RESTORE
        user32.SetForegroundWindow(self.hwnd)
        time.sleep(0.3)

    def frame_offset(self):
        """客户区在窗口内的偏移：(dx, dy)。

        PrintWindow 截图从窗口原点开始（包含标题栏和边框），而投递的鼠标
        坐标是客户区像素，所以 `截图位置 = client + (dx, dy)`。
        """
        wr, cr = RECT(), RECT()
        pt = wt.POINT(0, 0)
        user32.GetWindowRect(self.hwnd, ctypes.byref(wr))
        user32.GetClientRect(self.hwnd, ctypes.byref(cr))
        user32.ClientToScreen(self.hwnd, ctypes.byref(pt))
        return pt.x - wr.left, pt.y - wr.top

    def post(self, msg, wparam, x, y):
        user32.PostMessageW(self.hwnd, msg, wparam, make_lparam(x, y))

    def click(self, x, y):
        self.post(WM_MOUSEMOVE, 0, x, y)
        time.sleep(0.08)
        self.post(WM_LBUTTONDOWN, 1, x, y)
        time.sleep(0.08)
        self.post(WM_LBUTTONUP, 0, x, y)

    def hold(self, x, y, hold_ms=900):
        self.post(WM_MOUSEMOVE, 0, x, y)
        time.sleep(0.08)
        self.post(WM_LBUTTONDOWN, 1, x, y)
        time.sleep(hold_ms / 1000.0)
        self.post(WM_LBUTTONUP, 0, x, y)

    def drag(self, x0, y0, x1, y1, steps=10, step_ms=30, settle_ms=250,
             release=True):
        self.post(WM_MOUSEMOVE, 0, x0, y0)
        time.sleep(0.08)
        self.post(WM_LBUTTONDOWN, 1, x0, y0)
        time.sleep(0.08)
        for i in range(1, steps + 1):
            self.post(WM_MOUSEMOVE, 1, x0 + (x1 - x0) * i // steps,
                      y0 + (y1 - y0) * i // steps)
            time.sleep(step_ms / 1000.0)
        time.sleep(settle_ms / 1000.0)
        return release

    def release(self, x, y):
        self.post(WM_LBUTTONUP, 0, x, y)

    def shot(self, path):
        from PIL import Image

        r = RECT()
        user32.GetWindowRect(self.hwnd, ctypes.byref(r))
        w, h = r.right - r.left, r.bottom - r.top
        hdc = user32.GetWindowDC(self.hwnd)
        mdc = gdi32.CreateCompatibleDC(hdc)
        bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
        old = gdi32.SelectObject(mdc, bmp)
        user32.PrintWindow(self.hwnd, mdc, 2)      # PW_RENDERFULLCONTENT
        bi = BITMAPINFO()
        bi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
        bi.bmiHeader.biWidth = w
        bi.bmiHeader.biHeight = -h                 # 自上而下
        bi.bmiHeader.biPlanes = 1
        bi.bmiHeader.biBitCount = 32
        bi.bmiHeader.biCompression = 0             # BI_RGB
        buf = ctypes.create_string_buffer(w * h * 4)
        gdi32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(bi), 0)
        gdi32.SelectObject(mdc, old)
        gdi32.DeleteObject(bmp)
        gdi32.DeleteDC(mdc)
        user32.ReleaseDC(self.hwnd, hdc)
        img = Image.frombuffer("RGB", (w, h), buf, "raw", "BGRX", 0, 1)
        img.save(path)
        print("SAVED", path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("action", choices=["click", "hold", "swipe", "drag", "shot"])
    ap.add_argument("-X", type=int, default=233)
    ap.add_argument("-Y", type=int, default=233)
    ap.add_argument("-X0", type=int, default=340)
    ap.add_argument("-Y0", type=int, default=233)
    ap.add_argument("-X1", type=int, default=130)
    ap.add_argument("-Y1", type=int, default=233)
    ap.add_argument("-Steps", type=int, default=10)
    ap.add_argument("-StepMs", type=int, default=30)
    ap.add_argument("-SettleMs", type=int, default=250)
    ap.add_argument("-HoldMs", type=int, default=900)
    ap.add_argument("-Screenshot", default="")
    ap.add_argument("-Release", action="store_true")
    a = ap.parse_args()

    d = Driver()
    print("dpi", d.dpi)
    dx, dy = d.frame_offset()
    print("frame dx", dx, "dy", dy,
          "(screenshot coords = client coords + this)")
    if a.action == "click":
        d.click(a.X, a.Y)
    elif a.action == "hold":
        d.hold(a.X, a.Y, a.HoldMs)
    elif a.action == "swipe":
        d.drag(a.X0, a.Y0, a.X1, a.Y1, a.Steps, a.StepMs, 60, False)
        time.sleep(0.05)
        d.release(a.X1, a.Y1)
    elif a.action == "drag":
        d.drag(a.X0, a.Y0, a.X1, a.Y1, a.Steps, a.StepMs, a.SettleMs, False)
        if a.Screenshot:
            d.shot(a.Screenshot)
        if a.Release:
            d.release(a.X1, a.Y1)
            time.sleep(0.7)
    if a.Screenshot and a.action in ("click", "hold", "swipe", "shot"):
        time.sleep(0.8)
        d.shot(a.Screenshot)


if __name__ == "__main__":
    main()
