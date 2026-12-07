#!/usr/bin/env python3
"""生成 GIF 演示应用（fs_win32/watch/apps/gifdemo/）的四个动画素材。

    python -I tools/scripts/gen_gif_demo.py

四个动画都是 88x88、16 帧、每帧 60 ms、循环播放：

    spin.gif    转圈（8 个点带拖影）
    beat.gif    心跳（双拍的放大 / 回弹）
    bounce.gif  弹跳（带挤压和影子）
    wave.gif    波形（5 根柱子）

几点约定，改素材时照做：

- **不透明**：每帧都画在卡片底色上（`BG`），不写透明索引 —— GIF 的透明
  只有 1 bit，抗锯齿边缘会变成硬边。卡片色由 app 代码画在同一位置
  （`main.js` 里的 `CARD`），两边必须一致，改颜色要一起改。
- 画在 4 倍画布上再降采样，圆和弧才没有锯齿。
- 帧数 / 时长写在文件头，`main.js` 不关心，GIF 自带每帧延时可驱动。
"""

import math
import os

from PIL import Image, ImageDraw

SS = 4                      # 超采样倍数
SIZE = 88                   # 成品边长（main.js 按这个尺寸摆放，不缩放）
FRAMES = 16
DURATION = 60               # 每帧毫秒

BG = (0x12, 0x1b, 0x2c)     # 卡片底色 —— main.js 的 CARD
ACCENT = (0x3d, 0x8b, 0xfd)  # 蓝
HEART = (0xff, 0x54, 0x70)  # 红
BALL = (0x34, 0xd3, 0x99)   # 绿
BAR = (0xa7, 0x8b, 0xfa)    # 紫

OUT = os.path.join('fs_win32', 'watch', 'apps', 'gifdemo', 'res')


def canvas():
    im = Image.new('RGB', (SIZE * SS, SIZE * SS), BG)
    return im, ImageDraw.Draw(im)


def mix(a, b, t):
    """线性的颜色混合（t = 0 -> a，1 -> b）。"""
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def save(frames, name):
    small = [f.resize((SIZE, SIZE), Image.LANCZOS) for f in frames]
    # 一张全局调色板：逐帧自适应会在每帧塞一张局部色表，体积翻倍而且颜色
    # 会跳。把整段动画摊成一张长图再量化，四张图共用同一套颜色。
    strip = Image.new('RGB', (SIZE, SIZE * len(small)))
    for i, f in enumerate(small):
        strip.paste(f, (0, i * SIZE))
    pal = strip.quantize(colors=128, method=Image.MEDIANCUT)

    out = []
    for f in small:
        q = f.quantize(palette=pal, dither=Image.NONE)
        out.append(q)
    path = os.path.join(OUT, name)
    out[0].save(path, save_all=True, append_images=out[1:],
                duration=DURATION, loop=0, optimize=False)
    print('wrote %s (%d bytes, %d frames)' % (path, os.path.getsize(path), len(out)))


def spin_frames():
    """八个点绕圈：最前面那个亮，后面的按顺序退到卡片底色。"""
    frames = []
    n = 8
    cx = cy = SIZE * SS / 2
    ring = 30.0 * SS
    dot = 7.0 * SS

    for i in range(FRAMES):
        im, d = canvas()
        phase = i * n / FRAMES
        for k in range(n):
            a = (k / n) * 2 * math.pi - math.pi / 2
            # 距离"队首"越近越亮
            trail = (k - phase) % n
            t = trail / n
            col = mix(ACCENT, BG, t * 0.92)
            x = cx + ring * math.cos(a)
            y = cy + ring * math.sin(a)
            d.ellipse((x - dot, y - dot, x + dot, y + dot), fill=col)
        frames.append(im)
    return frames


def heart_points(cx, cy, scale):
    pts = []
    for i in range(72):
        t = i / 72 * 2 * math.pi
        x = 16 * math.sin(t) ** 3
        y = 13 * math.cos(t) - 5 * math.cos(2 * t) - 2 * math.cos(3 * t) - math.cos(4 * t)
        pts.append((cx + x * scale, cy - y * scale))
    return pts


def beat_frames():
    """心跳：16 帧里打两拍，第一下重、第二下轻。"""
    frames = []
    # 每帧的放大倍数（1.0 = 静止大小）
    beat = [1.00, 1.06, 1.14, 1.06, 1.00, 0.98, 1.02, 1.00,
            0.99, 1.03, 1.09, 1.03, 1.00, 0.98, 0.99, 1.00]
    cx = cy = SIZE * SS / 2
    for i in range(FRAMES):
        im, d = canvas()
        s = 1.75 * SS * beat[i]
        d.polygon(heart_points(cx, cy + 2 * SS, s), fill=HEART)
        frames.append(im)
    return frames


def bounce_frames():
    """弹跳：抛物线起落 + 落地挤压 + 随高度变化的影子。"""
    frames = []
    cx = SIZE * SS / 2
    ground = SIZE * SS - 14 * SS
    radius = 15.0 * SS

    for i in range(FRAMES):
        im, d = canvas()
        t = i / FRAMES
        h = abs(math.sin(t * 2 * math.pi))          # 0 = 贴地，1 = 最高
        y = ground - radius - h * (SIZE * SS - 44 * SS)
        # 贴地那两个帧压扁
        squash = 1.0 - 0.22 * max(0.0, 1.0 - h * 5)
        w = radius * (2 - squash)
        hh = radius * squash

        sh = 2.0 + 4.0 * h
        d.ellipse((cx - (radius - sh), ground - 3 * SS,
                   cx + (radius - sh), ground + 3 * SS),
                  fill=mix(BG, (0, 0, 0), 0.45))
        d.ellipse((cx - w, y - hh, cx + w, y + hh), fill=BALL)
        frames.append(im)
    return frames


def wave_frames():
    """波形：五根柱子此起彼伏。"""
    frames = []
    bars = 5
    bw = 9 * SS
    gap = 5 * SS
    total = bars * bw + (bars - 1) * gap
    x0 = (SIZE * SS - total) / 2
    base = SIZE * SS - 18 * SS

    for i in range(FRAMES):
        im, d = canvas()
        phase = i / FRAMES * 2 * math.pi
        for k in range(bars):
            a = 0.5 + 0.5 * math.sin(phase + k * 0.9)
            hgt = (12 + 40 * a) * SS
            x = x0 + k * (bw + gap)
            col = mix(mix(BAR, BG, 0.55), BAR, a)
            d.rounded_rectangle((x, base - hgt, x + bw, base),
                                radius=bw / 2, fill=col)
        frames.append(im)
    return frames


def main():
    os.makedirs(OUT, exist_ok=True)
    save(spin_frames(), 'spin.gif')
    save(beat_frames(), 'beat.gif')
    save(bounce_frames(), 'bounce.gif')
    save(wave_frames(), 'wave.gif')


if __name__ == '__main__':
    main()
