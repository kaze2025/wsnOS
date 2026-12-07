#!/usr/bin/env python3
"""重新生成 sys_framework 使用的中日韩（CJK）子集字体。

这是 gen_sys_fonts.ps1 的 Python 版本（部分机器的策略禁止执行
PowerShell 脚本）。收集以下文件中用到的所有非 ASCII 字符：

    sys_framework/*.c, *.h
    app/watch/*.c, *.h               （内置 C 主界面在手表产品里）
    fs_win32/watch/apps/**/*.js      （每个小程序一个文件夹）
    fs_win32/watch/faces/**/*.js     （每个 JS 主界面一个文件夹）

然后用 lv_font_conv 重新构建 lv_font_sys_16 / lv_font_sys_22（由 npx
按需获取；生成的 .c 文件已在源码树中，所以普通构建不需要 node）。

    python -I tools\\scripts\\gen_sys_fonts.py
"""

import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
SYS = os.path.join(ROOT, "sys_framework")
WATCH = os.path.join(ROOT, "app", "watch")
APPS = os.path.join(ROOT, "fs_win32", "watch", "apps")
FACES = os.path.join(ROOT, "fs_win32", "watch", "faces")
OUT = os.path.join(SYS, "fonts")
FONT = sys.argv[1] if len(sys.argv) > 1 else \
    r"C:\Windows\Fonts\Noto Sans SC (TrueType).otf"

if not os.path.exists(FONT):
    raise SystemExit("source font not found: " + FONT)

text = []
for src in (SYS, WATCH):
    if not os.path.isdir(src):
        continue
    for base, _dirs, files in os.walk(src):
        for name in files:
            if name.lower().endswith((".c", ".h")):
                with open(os.path.join(base, name), encoding="utf-8") as f:
                    text.append(f.read())
for path in (APPS, FACES):
    if os.path.isdir(path):
        for base, _dirs, files in os.walk(path):
            for name in sorted(files):
                if name.lower().endswith(".js"):
                    with open(os.path.join(base, name),
                              encoding="utf-8") as f:
                        text.append(f.read())

chars = sorted({c for c in "".join(text) if ord(c) >= 0xA0})
symbols = "".join(chars)
if not symbols:
    raise SystemExit("no non-ASCII characters found")

os.makedirs(OUT, exist_ok=True)

for size in (16, 22):
    name = "lv_font_sys_%d" % size
    out = os.path.join(OUT, name + ".c")
    npx = shutil.which("npx") or shutil.which("npx.cmd")
    if npx is None:
        raise SystemExit("npx not found in PATH")
    cmd = [
        npx, "--yes", "lv_font_conv",
        "--font", FONT,
        "--size", str(size),
        "--bpp", "4",
        "--format", "lvgl",
        "--no-compress",
        "-r", "0x20-0x7F",
        "--symbols", symbols,
        "--lv-font-name", name,
        "-o", out,
    ]
    print("generating %s (%d glyphs) ..." % (name, len(symbols)))
    subprocess.run(cmd, check=True)

print("done:", OUT)
