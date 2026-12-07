#!/usr/bin/env python3
"""生成音乐小程序使用的专辑封面。

    python -I tools/scripts/gen_music_art.py

写入 fs_win32/watch/apps/music/res/：

    cover1.png .. cover4.png    176x176  （播放器的唱片）
    thumb1.png .. thumb4.png     48x48   （播放列表行）

封面先按 4 倍尺寸绘制再降采样，这样无需抗锯齿光栅器也能得到干净边缘。
一切结果都是确定的：星点场使用固定随机种子，所以重跑脚本会生成相同的文件。

刻意按显示尺寸（176 px）渲染——这样 LVGL 图像控件在运行时无需缩放，
解码后的尺寸也足够小，可以放进图像缓存。
"""

import math
import os
import random

from PIL import Image, ImageDraw

SS = 4          # 超采样倍数
SIZE = 176
THUMB = 48

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "fs_win32", "watch", "apps", "music", "res")


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def vgradient(size, top, bottom):
    img = Image.new("RGB", (size, size))
    px = img.load()
    for y in range(size):
        c = lerp(top, bottom, y / (size - 1))
        for x in range(size):
            px[x, y] = c
    return img


def radial_glow(img, cx, cy, radius, color, strength=1.0):
    """加性径向衰减，直接写进像素缓冲区。"""
    px = img.load()
    w, h = img.size
    for y in range(h):
        for x in range(w):
            d = math.hypot(x - cx, y - cy) / radius
            if d >= 1.0:
                continue
            a = (1.0 - d) ** 2.2 * strength
            r, g, b = px[x, y]
            px[x, y] = (
                min(255, int(r + (color[0] - r) * a)),
                min(255, int(g + (color[1] - g) * a)),
                min(255, int(b + (color[2] - b) * a)),
            )


def cover_galaxy(size):
    """星河：深空、紫色星云和散落的星星。"""
    img = vgradient(size, (3, 5, 18), (12, 10, 38))
    radial_glow(img, size * 0.56, size * 0.40, size * 0.52, (108, 48, 214), 0.55)
    radial_glow(img, size * 0.26, size * 0.70, size * 0.36, (24, 92, 180), 0.35)
    radial_glow(img, size * 0.56, size * 0.40, size * 0.16, (232, 214, 255), 1.0)

    rnd = random.Random(7)
    d = ImageDraw.Draw(img)
    for _ in range(260):
        x = rnd.uniform(0, size - 1)
        y = rnd.uniform(0, size - 1)
        # 星点越靠近唱片边缘越稀疏
        if math.hypot(x - size / 2, y - size / 2) > size * 0.52:
            continue
        if math.hypot(x - size * 0.56, y - size * 0.40) < size * 0.13:
            continue        # 保持核心区域干净
        s = rnd.choice([0.0, 0.0, 0.0, 0.0, 0.8, 1.3, 2.0])
        shade = rnd.randint(170, 255)
        tint = rnd.randint(0, 26)
        if s == 0:
            img.putpixel((int(x), int(y)), (shade, shade - tint, 255))
        else:
            d.ellipse([x - s, y - s, x + s, y + s],
                      fill=(shade, shade - tint, 255))
            # 给亮星加一层淡光晕，看起来像近处的星星
            if s > 1.5:
                d.ellipse([x - s * 2.2, y - s * 2.2, x + s * 2.2, y + s * 2.2],
                          outline=(120, 120, 200))
    return img


def cover_sunset(size):
    """晚风：温暖的黄昏、地平线上的太阳和层叠的山丘。"""
    img = vgradient(size, (36, 22, 64), (255, 132, 92))
    radial_glow(img, size * 0.5, size * 0.60, size * 0.55, (255, 214, 150), 0.55)

    d = ImageDraw.Draw(img)
    sun_r = size * 0.16
    d.ellipse([size * 0.5 - sun_r, size * 0.60 - sun_r,
               size * 0.5 + sun_r, size * 0.60 + sun_r],
              fill=(255, 226, 176))

    d.polygon([(0, size * 0.72), (size * 0.34, size * 0.56),
               (size * 0.62, size * 0.74), (size, size * 0.62),
               (size, size), (0, size)], fill=(52, 28, 64))
    d.polygon([(0, size * 0.82), (size * 0.28, size * 0.72),
               (size * 0.58, size * 0.86), (size, size * 0.78),
               (size, size), (0, size)], fill=(28, 16, 38))

    # 一对飞鸟
    for bx, by, s in ((0.24, 0.30, 1.0), (0.31, 0.26, 0.8)):
        x, y = size * bx, size * by
        d.line([x - 6 * s, y - 3 * s, x, y], fill=(30, 20, 44), width=int(2 * s))
        d.line([x, y, x + 6 * s, y - 3 * s], fill=(30, 20, 44), width=int(2 * s))
    return img


def cover_neon(size):
    """霓虹：透视网格上方的合成波太阳。"""
    img = vgradient(size, (16, 2, 48), (255, 45, 120))
    radial_glow(img, size * 0.5, size * 0.52, size * 0.5, (255, 120, 200), 0.5)

    d = ImageDraw.Draw(img)
    horizon = size * 0.58
    sun_r = size * 0.22
    # 条纹太阳：先画圆盘，再从中切出暗色条带
    sun = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    sd = ImageDraw.Draw(sun)
    sd.ellipse([size * 0.5 - sun_r, horizon - sun_r,
                size * 0.5 + sun_r, horizon + sun_r],
               fill=(255, 205, 120, 255))
    y = horizon - sun_r * 0.55
    band = 2.0
    while y < horizon + sun_r:
        sd.rectangle([0, y, size, y + band], fill=(0, 0, 0, 0))
        y += band * 2.2
        band += 0.9
    img.paste(sun, (0, 0), sun)

    # 网格
    grid = (60, 232, 255)
    for i in range(-6, 7):
        x0 = size * 0.5 + i * size * 0.09
        d.line([size * 0.5 + i * size * 0.02, horizon, x0, size],
               fill=grid, width=1)
    yy = horizon
    step = size * 0.02
    while yy < size:
        d.line([0, yy, size, yy], fill=grid, width=1)
        step *= 1.45
        yy += step
    d.line([0, horizon, size, horizon], fill=(255, 120, 210), width=2)
    return img


def cover_hills(size):
    """山丘：清冷的清晨、层叠的绿色山脊和低悬的月亮。"""
    img = vgradient(size, (198, 226, 244), (246, 240, 216))
    radial_glow(img, size * 0.72, size * 0.24, size * 0.34, (255, 252, 238), 0.85)

    d = ImageDraw.Draw(img)
    d.ellipse([size * 0.72 - size * 0.06, size * 0.24 - size * 0.06,
               size * 0.72 + size * 0.06, size * 0.24 + size * 0.06],
              fill=(255, 253, 240))

    ridges = [
        (size * 0.60, (122, 168, 120), 0.00),
        (size * 0.72, (78, 132, 96), 0.14),
        (size * 0.84, (40, 92, 72), 0.28),
    ]
    for base, color, phase in ridges:
        pts = [(0, size)]
        for i in range(9):
            x = size * i / 8
            y = base - math.sin(i * 1.7 + phase * 10) * size * 0.07
            pts.append((x, y))
        pts.append((size, size))
        d.polygon(pts, fill=color)
    return img


def make(size):
    return [
        cover_galaxy(size),
        cover_sunset(size),
        cover_neon(size),
        cover_hills(size),
    ]


def main():
    os.makedirs(OUT, exist_ok=True)

    big = make(SIZE * SS)
    for i, img in enumerate(big, start=1):
        cover = img.resize((SIZE, SIZE), Image.LANCZOS)
        cover.save(os.path.join(OUT, "cover%d.png" % i), optimize=True)

        thumb = cover.resize((THUMB, THUMB), Image.LANCZOS)
        thumb.save(os.path.join(OUT, "thumb%d.png" % i), optimize=True)
        print("cover%d.png %d bytes, thumb%d.png" % (
            i, os.path.getsize(os.path.join(OUT, "cover%d.png" % i)), i))


if __name__ == "__main__":
    main()
