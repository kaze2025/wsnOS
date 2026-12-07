#!/usr/bin/env python3
"""生成每个 JS 小程序的图标：<应用目录>/res/logo.png。

    python -I tools/scripts/gen_app_logos.py

规则的来由见 sys_apps.h：每个 JS 小应用都必须在自己的 res/ 下放一个
logo.png，启动器网格、主界面上的应用入口都用它当图标（没有 logo 时才回退
到脚本头部的 @icon 字形 + @color 底色）。

这里的图是**照着各家应用的图标风格手画的近似图**（微信的双气泡、抖音的音符、
美团的黑 M、地图的定位针、音乐的八分音符、视频的播放三角），不是官方素材：
官方 logo 有商标和版权，仓库里不放。想换成官方图，直接把同名的 52×52 PNG
覆盖进对应目录即可，代码不用动。

所有图都是 52×52、四角透明的圆角方块（启动器里的 52×52 槽位正好放得下），
先按 4 倍尺寸绘制再降采样，这样无需抗锯齿光栅器也能得到干净边缘。结果是确定
的：重跑脚本得到相同的文件。
"""

import math
import os

from PIL import Image, ImageDraw

SS = 4                  # 超采样倍数
SIZE = 52               # 输出边长（启动器磁贴上的图片槽位大小）
RADIUS = 12             # 圆角半径（和真表上的应用图标一样是圆角方块）

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
APPS = os.path.join(ROOT, "fs_win32", "watch", "apps")


def px(v):
    """设计坐标 → 超采样画布坐标。"""
    return int(round(v * SS))


def canvas():
    """透明的超采样画布 + 画笔。"""
    img = Image.new("RGBA", (px(SIZE), px(SIZE)), (0, 0, 0, 0))
    return img, ImageDraw.Draw(img)


def clip_round(img, radius=RADIUS):
    """把画布裁成圆角方块（画布外的部分变透明）。"""
    mask = Image.new("L", img.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle(
        [0, 0, img.size[0] - 1, img.size[1] - 1], radius=px(radius), fill=255)
    img.putalpha(mask)
    return img


def solid(color, radius=RADIUS):
    """纯色圆角底。"""
    img, d = canvas()
    d.rounded_rectangle([0, 0, px(SIZE) - 1, px(SIZE) - 1], radius=px(radius),
                        fill=color)
    return img, d


def vertical_gradient(top, bottom, radius=RADIUS):
    """自上而下的线性渐变圆角底。"""
    img, _ = canvas()
    d = ImageDraw.Draw(img)
    for y in range(px(SIZE)):
        t = y / float(px(SIZE) - 1)
        c = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3))
        d.line([(0, y), (px(SIZE), y)], fill=c + (255,))
    return clip_round(img, radius), ImageDraw.Draw(img)


def finish(img, path):
    out = img.resize((SIZE, SIZE), Image.LANCZOS)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    out.save(path, "PNG", optimize=True)
    return path


# ----------------------------------------------------------------- 微信
def weixin():
    """绿底 + 两个白色对话气泡（大泡右上一个尾巴，小泡左下）。"""
    img, d = solid((7, 193, 96))

    # 大泡：椭圆 + 左下的小尾巴
    d.ellipse([px(8), px(11), px(35), px(32)], fill=(255, 255, 255))
    d.polygon([(px(12), px(27)), (px(20), px(27)), (px(11), px(36))],
              fill=(255, 255, 255))
    # 两只眼睛
    for cx in (16, 27):
        d.ellipse([px(cx), px(19), px(cx + 4), px(23)], fill=(7, 193, 96))

    # 小泡：右下
    d.ellipse([px(25), px(26), px(45), px(43)], fill=(255, 255, 255))
    d.polygon([(px(40), px(39)), (px(33), px(39)), (px(42), px(47))],
              fill=(255, 255, 255))
    for cx in (31, 39):
        d.ellipse([px(cx), px(32), px(cx + 3), px(35)], fill=(7, 193, 96))

    return finish(img, os.path.join(APPS, "weixin", "res", "logo.png"))


# ----------------------------------------------------------------- 抖音
def note_shape():
    """抖音的那个音符剪影（八分音符 + 右上角的旗子）。"""
    layer = Image.new("L", (px(SIZE), px(SIZE)), 0)
    d = ImageDraw.Draw(layer)

    # 符头
    d.ellipse([px(15), px(30), px(30), px(42)], fill=255)
    # 符干
    d.rounded_rectangle([px(27), px(9), px(32), px(37)], radius=px(2.5),
                        fill=255)
    # 旗子：从符干顶端向右下兜一个弧
    d.polygon([(px(32), px(9)), (px(45), px(13)), (px(44), px(25)),
               (px(32), px(20))], fill=255)
    return layer


def douyin():
    """黑底 + 青/红错位的音符（抖音标志性的故障感）。"""
    img, _ = solid((16, 16, 16))
    mask = note_shape()

    for color, dx, dy in (((37, 244, 238), -1.6, 1.6),
                          ((254, 44, 85), 1.6, -1.6),
                          ((255, 255, 255), 0.0, 0.0)):
        layer = Image.new("RGBA", img.size, color + (255,))
        layer.putalpha(mask)
        img.paste(layer, (int(round(px(dx))), int(round(px(dy)))), layer)

    return finish(img, os.path.join(APPS, "douyin", "res", "logo.png"))


# ----------------------------------------------------------------- 美团
def meituan():
    """黄底 + 黑色袋鼠 M（两只尖耳 + 圆润的 M 字身）。"""
    img, d = solid((255, 195, 0))
    ink = (26, 26, 26)

    # 耳朵：两个宽底的尖角（袋鼠的耳朵），底边压在头上
    d.polygon([(px(11), px(14)), (px(19), px(17)), (px(14), px(29))],
              fill=ink)
    d.polygon([(px(33), px(17)), (px(41), px(14)), (px(38), px(29))],
              fill=ink)
    # 头：一个圆角方块，盖住耳朵根部
    d.rounded_rectangle([px(12), px(20), px(40), px(34)], radius=px(7),
                        fill=ink)
    # 脸：中间两个白点当眼睛
    for cx in (18, 30):
        d.ellipse([px(cx), px(24), px(cx + 4), px(28)], fill=(255, 195, 0))
    # 身体：头下面一块圆肩的躯干
    d.rounded_rectangle([px(16), px(31), px(36), px(44)], radius=px(7),
                        fill=ink)

    return finish(img, os.path.join(APPS, "meituan", "res", "logo.png"))


# ----------------------------------------------------------------- 地图
def map_app():
    """蓝底 + 白色定位针，针下面一条白色路线。"""
    img, d = solid((47, 123, 246))

    # 定位针：圆 + 下面的尖
    d.ellipse([px(14), px(8), px(38), px(32)], fill=(255, 255, 255))
    d.polygon([(px(16), px(27)), (px(36), px(27)), (px(26), px(44))],
              fill=(255, 255, 255))
    # 针心的蓝点
    d.ellipse([px(21), px(15), px(31), px(25)], fill=(47, 123, 246))
    # 路线：左下角折一下的白线
    d.line([(px(6), px(44)), (px(14), px(38)), (px(12), px(30))],
           fill=(255, 255, 255), width=px(2.6), joint="curve")

    return finish(img, os.path.join(APPS, "map", "res", "logo.png"))


# ----------------------------------------------------------------- 音乐
def music():
    """紫粉渐变 + 白色八分音符。"""
    img, d = vertical_gradient((139, 92, 246), (236, 72, 153))

    d.ellipse([px(13), px(31), px(28), px(43)], fill=(255, 255, 255))
    d.rounded_rectangle([px(25), px(10), px(30), px(38)], radius=px(2.5),
                        fill=(255, 255, 255))
    d.polygon([(px(30), px(10)), (px(42), px(15)), (px(41), px(25)),
               (px(30), px(20))], fill=(255, 255, 255))

    return finish(img, os.path.join(APPS, "music", "res", "logo.png"))


# ----------------------------------------------------------------- 视频
def video():
    """红底 + 白色播放三角。"""
    img, d = solid((255, 45, 85))

    # 圆角的播放三角：先把三角画在蒙版上，再用圆角矩形求交太麻烦，
    # 直接画一个略带圆角的三角（PIL 没有专门的 API，用粗线连三点）。
    pts = [(px(19), px(12)), (px(40), px(26)), (px(19), px(40))]
    d.polygon(pts, fill=(255, 255, 255))
    d.line(pts + [pts[0]], fill=(255, 255, 255), width=px(6), joint="curve")

    return finish(img, os.path.join(APPS, "video", "res", "logo.png"))


# ----------------------------------------------------------------- GIF
def gif_app():
    """蓝紫渐变 + 白色胶片格（上下两排齿孔，中间挖一个播放三角）。"""
    img, _ = vertical_gradient((61, 139, 253), (30, 64, 175))

    # 白底胶片用蒙版做：挖空的地方透出底色，边缘自然。
    mask = Image.new("L", img.size, 0)
    d = ImageDraw.Draw(mask)
    d.rounded_rectangle([px(9), px(11), px(43), px(41)], radius=px(3),
                        fill=255)
    for x in (13, 21, 29, 37):
        d.rectangle([px(x), px(13.5), px(x + 4), px(17.5)], fill=0)
        d.rectangle([px(x), px(34.5), px(x + 4), px(38.5)], fill=0)
    d.polygon([(px(21), px(21)), (px(32), px(26)), (px(21), px(31))], fill=0)

    layer = Image.new("RGBA", img.size, (255, 255, 255, 255))
    layer.putalpha(mask)
    img.paste(layer, (0, 0), layer)

    return finish(img, os.path.join(APPS, "gifdemo", "res", "logo.png"))


def main():
    made = [weixin(), douyin(), meituan(), map_app(), music(), video(),
            gif_app()]
    for path in made:
        print(os.path.relpath(path, ROOT))


if __name__ == "__main__":
    main()
