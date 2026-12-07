#!/usr/bin/env python3
"""生成音乐小程序播放的循环曲目。

    python -I tools/scripts/gen_music_audio.py

为每首歌在 fs_win32/watch/apps/music/audio/ 下写一个单声道 16 位
RIFF/WAVE 文件，例如 star.wav。小程序通过 os.audio（BDD 扬声器设备）
播放它们，参见 docs/BDD_SPEAKER.md。

每首曲子是两小节循环，由一个小型软件合成器生成：和弦用持续的长音 pad，
每拍一条贝斯线，八分音符琶音，部分曲目还有底鼓和踩镲。音符都在自己所在的
小节内衰减到接近无声，所以驱动重复缓冲区时循环点不会出现爆音（click）。

只使用 Python 标准库；输出是确定的。
"""

import array
import math
import os
import random
import wave

SR = 16000          # 采样率；每样本 2 字节 -> 每秒 32 KB
BARS = 2            # 每首曲子在 4/4 拍的两小节上循环
PEAK = 0.90

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "fs_win32", "watch", "apps", "music", "audio")

SCALES = {
    "minor": [0, 2, 3, 5, 7, 8, 10],
    "major": [0, 2, 4, 5, 7, 9, 11],
}

TWO_PI = 2.0 * math.pi


def midi_hz(midi):
    return 440.0 * (2.0 ** ((midi - 69) / 12.0))


def degree_midi(root, scale, degree):
    """音阶级数（可超过一个八度）-> MIDI 音高。"""
    octave, step = divmod(degree, 7)
    return root + 12 * octave + SCALES[scale][step]


# --------------------------------------------------------------------------
# 声部。每个声部从 `start`（以样本计）开始写入 `buf`，并在自身时值内淡出，
# 从而保持循环边界干净。
# --------------------------------------------------------------------------
def env(i, n, attack, release):
    a = int(attack * SR)
    r = int(release * SR)
    if a > 0 and i < a:
        return i / a
    if r > 0 and i >= n - r:
        return max(0.0, (n - i) / r)
    return 1.0


def add_note(buf, start, dur, freq, amp, shape="sine", attack=0.01, release=0.15):
    n = int(dur * SR)
    if n <= 0 or start >= len(buf):
        return
    step = TWO_PI * freq / SR
    phase = 0.0
    for i in range(n):
        j = start + i
        if j >= len(buf):
            break
        if shape == "square":
            v = 1.0 if math.sin(phase) >= 0.0 else -1.0
        elif shape == "tri":
            v = math.asin(math.sin(phase)) * (2.0 / math.pi)
        else:
            v = math.sin(phase)
        buf[j] += v * amp * env(i, n, attack, release)
        phase += step


def add_kick(buf, start, amp=0.45):
    n = int(0.16 * SR)
    for i in range(n):
        j = start + i
        if j >= len(buf):
            break
        t = i / SR
        f = 110.0 * math.exp(-14.0 * t) + 42.0
        buf[j] += math.sin(TWO_PI * f * t) * amp * math.exp(-16.0 * t)


def add_hat(buf, start, amp=0.10, rng=None):
    n = int(0.045 * SR)
    for i in range(n):
        j = start + i
        if j >= len(buf):
            break
        # 确定性伪噪声：快速衰减的随机脉冲。
        v = rng.uniform(-1.0, 1.0) if rng else 0.0
        buf[j] += v * amp * math.exp(-70.0 * (i / SR))


# --------------------------------------------------------------------------
# 编排：pad + 贝斯 + 琶音（+ 鼓），对应一个和弦进行。
# --------------------------------------------------------------------------
def render(track):
    bpm = track["bpm"]
    scale = track["scale"]
    root = track["root"]
    prog = track["prog"]
    bars = BARS
    beat = 60.0 / bpm
    beat_n = beat * SR
    bar_n = 4 * beat_n
    total = int(bars * bar_n) + int(0.05 * SR)   # 为最后一次释放留一点尾巴
    buf = [0.0] * total
    rng = random.Random(track["seed"])

    lead_shape = track.get("lead", "sine")
    arp = track.get("arp", (0, 2, 4, 7, 4, 2, 7, 4))
    drums = track.get("drums", False)
    hats = track.get("hats", drums)

    for bar in range(bars):
        chord = prog[bar % len(prog)]
        bar_start = int(bar * bar_n)

        # Pad：三个和弦音，以柔和起音持续整个小节。
        for k in (0, 2, 4):
            note = degree_midi(root, scale, chord + k + 7)   # 高一个八度
            add_note(buf, bar_start, beat * 3.9, midi_hz(note), 0.055,
                     "sine", attack=0.12, release=0.35)

        for b in range(4):
            t = int(bar_start + b * beat_n)

            # 每拍一条贝斯，和弦根音低一个八度。
            bass = degree_midi(root, scale, chord)
            add_note(buf, t, beat * 0.85, midi_hz(bass), 0.22,
                     "tri", attack=0.005, release=0.06)

            # 琶音：每拍两个八分音符，比 pad 高一个八度。
            for k in range(2):
                idx = (b * 2 + k) % len(arp)
                lead = degree_midi(root, scale, chord + arp[idx] + 14)
                add_note(buf, t + int(k * beat_n / 2), beat * 0.45,
                         midi_hz(lead), 0.10, lead_shape,
                         attack=0.004, release=0.08)

        if drums:
            add_kick(buf, bar_start)
            add_kick(buf, int(bar_start + 2 * beat_n))
        if hats:
            for b in range(4):
                add_hat(buf, int(bar_start + (b + 0.5) * beat_n), 0.08, rng)

    peak = max(abs(v) for v in buf) or 1.0
    gain = PEAK / peak
    return [v * gain for v in buf]


def write_wav(path, buf):
    data = array.array("h", (int(max(-1.0, min(1.0, v)) * 32767) for v in buf))
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(data.tobytes())


TRACKS = [
    # 文件            bpm  root 音阶    和弦进行             附加项
    ("star",         88,  57, "minor", (0, 5, 3, 4), dict(seed=1)),
    ("sunset",      100,  60, "major", (0, 3, 4, 5), dict(seed=2, drums=True)),
    ("neon",        118,  52, "minor", (0, 5, 2, 6),
     dict(seed=3, lead="square", drums=True,
          arp=(0, 2, 4, 2, 4, 7, 4, 2))),
    ("hill",         92,  55, "major", (0, 4, 5, 3), dict(seed=4, drums=True)),
    ("star_live",   104,  57, "minor", (0, 5, 3, 4), dict(seed=5, hats=True)),
    ("breeze_piano", 72,  62, "major", (0, 4, 5, 3),
     dict(seed=6, arp=(0, 2, 4, 7, 4, 2, 0, 4))),
    ("neon_remix",  132,  52, "minor", (0, 6, 5, 4),
     dict(seed=7, lead="square", drums=True,
          arp=(0, 4, 7, 4, 2, 4, 7, 2))),
    ("farhill",      80,  53, "major", (0, 5, 3, 4), dict(seed=8)),
]


def main():
    if not os.path.isdir(OUT):
        os.makedirs(OUT)
    for name, bpm, root, scale, prog, extra in TRACKS:
        track = dict(bpm=bpm, root=root, scale=scale, prog=prog, **extra)
        buf = render(track)
        path = os.path.join(OUT, name + ".wav")
        write_wav(path, buf)
        print("%-14s %5.2f s  %7d bytes" %
              (name + ".wav", len(buf) / SR, os.path.getsize(path)))


if __name__ == "__main__":
    main()
