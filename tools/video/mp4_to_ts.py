#!/usr/bin/env python3
"""mp4_to_ts.py - 把 MP4（H.264 + AAC）重新封装成 MPEG-TS 文件。

    python -I tools/video/mp4_to_ts.py in.mp4 out.ts [seconds]

这是 bdd/bdd_video 的开发辅助工具：视频设备既要播放 MP4，也要播放实时
MPEG-TS 流，而 Media Foundation 没有 MPEG-TS 的 sink，
所以这个小复用器用 MP4 的样本构造出真正的传输流（PAT、PMT、带 PCR 的
数据包、ADTS 音频、Annex-B H.264）。不做任何解码或重新编码：压缩后的
访问单元原样拷贝，时间戳换算到 90 kHz 时钟。

解析器支持普通的（非分片）MP4 文件及其常见的 stbl 表——这正是
mf_cut.exe 产出的格式。输出刻意保持简单（固定 PSI、无码率控制），
但每个数据包都符合标准。
"""

import struct
import sys


# --------------------------------------------------------------------------
# 读取 MP4
# --------------------------------------------------------------------------
class Box:
    __slots__ = ("type", "data", "end")

    def __init__(self, typ, data, end):
        self.type = typ
        self.data = data
        self.end = end


def boxes(buf, start, end):
    """buf[start:end] 的子 box。"""
    out = []
    pos = start
    while pos + 8 <= end:
        size, typ = struct.unpack(">I4s", buf[pos:pos + 8])
        hdr = 8
        if size == 1:
            size = struct.unpack(">Q", buf[pos + 8:pos + 16])[0]
            hdr = 16
        elif size == 0:
            size = end - pos
        if size < hdr or pos + size > end:
            break
        out.append(Box(typ.decode("latin-1"), pos + hdr, pos + size))
        pos += size
    return out


def child(buf, parent, typ):
    for b in boxes(buf, parent.data, parent.end):
        if b.type == typ:
            return b
    return None


def children(buf, parent, typ):
    return [b for b in boxes(buf, parent.data, parent.end) if b.type == typ]


def path(buf, parent, *names):
    cur = parent
    for n in names:
        if cur is None:
            return None
        cur = child(buf, cur, n)
    return cur


def sample_entry_children(buf, entry, fixed):
    """sample entry 的子 box。`fixed` 是子 box 之前 entry 专属头部的
    大小，从 entry box 的起点算起：VisualSampleEntry 为 8 + 78，
    AudioSampleEntry 为 8 + 28。"""
    return boxes(buf, entry.data - 8 + fixed, entry.end)


def parse_stbl(buf, stbl):
    stsd = child(buf, stbl, "stsd")
    stts = child(buf, stbl, "stts")
    ctts = child(buf, stbl, "ctts")
    stsc = child(buf, stbl, "stsc")
    stsz = child(buf, stbl, "stsz")
    stco = child(buf, stbl, "stco")
    co64 = child(buf, stbl, "co64")
    stss = child(buf, stbl, "stss")

    durs = []
    n = struct.unpack(">I", buf[stts.data + 4:stts.data + 8])[0]
    p = stts.data + 8
    for _ in range(n):
        count, delta = struct.unpack(">II", buf[p:p + 8])
        p += 8
        durs.extend([delta] * count)

    offs = [0] * len(durs)
    if ctts is not None:
        ver = buf[ctts.data]
        n = struct.unpack(">I", buf[ctts.data + 4:ctts.data + 8])[0]
        p = ctts.data + 8
        i = 0
        for _ in range(n):
            count, off = struct.unpack(">Ii" if ver else ">II", buf[p:p + 8])
            p += 8
            for _ in range(count):
                if i < len(offs):
                    offs[i] = off
                i += 1

    sample_size = struct.unpack(">I", buf[stsz.data + 4:stsz.data + 8])[0]
    count = struct.unpack(">I", buf[stsz.data + 8:stsz.data + 12])[0]
    if sample_size:
        sizes = [sample_size] * count
    else:
        p = stsz.data + 12
        sizes = list(struct.unpack(">%dI" % count, buf[p:p + 4 * count]))

    if stco is not None:
        n = struct.unpack(">I", buf[stco.data + 4:stco.data + 8])[0]
        p = stco.data + 8
        chunks = list(struct.unpack(">%dI" % n, buf[p:p + 4 * n]))
    else:
        n = struct.unpack(">I", buf[co64.data + 4:co64.data + 8])[0]
        p = co64.data + 8
        chunks = list(struct.unpack(">%dQ" % n, buf[p:p + 8 * n]))

    entries = []
    n = struct.unpack(">I", buf[stsc.data + 4:stsc.data + 8])[0]
    p = stsc.data + 8
    for _ in range(n):
        entries.append(struct.unpack(">III", buf[p:p + 12]))
        p += 12

    sync = None
    if stss is not None:
        n = struct.unpack(">I", buf[stss.data + 4:stss.data + 8])[0]
        p = stss.data + 8
        sync = set(struct.unpack(">%dI" % n, buf[p:p + 4 * n]))

    # chunk -> 每个 chunk 的样本数
    per_chunk = {}
    for idx, (first, spc, _desc) in enumerate(entries):
        last = entries[idx + 1][0] - 1 if idx + 1 < len(entries) else len(chunks)
        for c in range(first, last + 1):
            per_chunk[c] = spc

    # 样本 -> 文件偏移
    samples = []
    si = 0
    for ci, base in enumerate(chunks, start=1):
        off = base
        for _ in range(per_chunk.get(ci, 0)):
            if si >= len(sizes):
                break
            samples.append((off, sizes[si]))
            off += sizes[si]
            si += 1

    # 每个样本的 dts / cts
    dts = 0
    timed = []
    for i, (off, size) in enumerate(samples):
        delta = durs[i] if i < len(durs) else (durs[-1] if durs else 0)
        timed.append((off, size, dts, dts + (offs[i] if i < len(offs) else 0)))
        dts += delta

    entry = None
    if struct.unpack(">I", buf[stsd.data + 4:stsd.data + 8])[0]:
        sz = struct.unpack(">I", buf[stsd.data + 8:stsd.data + 12])[0]
        entry = Box(buf[stsd.data + 12:stsd.data + 16].decode("latin-1"),
                    stsd.data + 16, stsd.data + 8 + sz)

    return {"samples": timed, "sync": sync, "entry": entry}


def parse_track(buf, trak):
    mdia = child(buf, trak, "mdia")
    mdhd = child(buf, mdia, "mdhd")
    if buf[mdhd.data] == 1:
        timescale = struct.unpack(">I", buf[mdhd.data + 20:mdhd.data + 24])[0]
    else:
        timescale = struct.unpack(">I", buf[mdhd.data + 12:mdhd.data + 16])[0]

    hdlr = child(buf, mdia, "hdlr")
    info = parse_stbl(buf, path(buf, mdia, "minf", "stbl"))
    info["handler"] = buf[hdlr.data + 8:hdlr.data + 12].decode("latin-1")
    info["timescale"] = timescale
    return info


def avcc_of(buf, entry):
    for b in sample_entry_children(buf, entry, 86):
        if b.type == "avcC":
            return buf[b.data:b.end]
    return None


def esds_asc(buf, entry):
    """从 mp4a sample entry 的 esds box 中取出 AudioSpecificConfig。"""
    for b in sample_entry_children(buf, entry, 36):
        if b.type != "esds":
            continue
        p = b.data + 4
        while p < b.end:
            tag = buf[p]
            p += 1
            size = 0
            for _ in range(4):
                c = buf[p]
                p += 1
                size = (size << 7) | (c & 0x7F)
                if not (c & 0x80):
                    break
            if tag == 0x03:      # ES_Descriptor：进入其子描述符
                p += 2           # ES_ID
                flags = buf[p]
                p += 1
                if flags & 0x80:                     # dependsOn_ES_ID 字段
                    p += 2
                if flags & 0x40:                     # URL 字段
                    p += 1 + buf[p]
                if flags & 0x20:                     # OCR_ES_Id 字段
                    p += 2
            elif tag == 0x04:    # DecoderConfigDescriptor：跳过固定 13 字节
                p += 13
            elif tag == 0x05:    # DecoderSpecificInfo 即 AudioSpecificConfig
                return buf[p:p + size]
            else:
                p += size
    return None


def asc_info(asc):
    if asc is None or len(asc) < 2:
        return 2, 4, 2           # AAC-LC，44.1 kHz，立体声
    b0, b1 = asc[0], asc[1]
    return (b0 >> 3) & 0x1F, ((b0 & 0x07) << 1) | (b1 >> 7), (b1 >> 3) & 0x0F


# --------------------------------------------------------------------------
# 写出 MPEG-TS
# --------------------------------------------------------------------------
def crc32_mpeg(data):
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte << 24
        for _ in range(8):
            crc = ((crc << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if crc & 0x80000000 \
                  else (crc << 1) & 0xFFFFFFFF
    return crc


def ts_bits(value, is_pts=True):
    """5 字节的 PTS（'0010'）或 DTS（'0001'）字段。"""
    v = value & ((1 << 33) - 1)
    return bytes([
        (0x20 if is_pts else 0x10) | (((v >> 30) & 0x07) << 1) | 1,
        (v >> 22) & 0xFF,
        (((v >> 15) & 0x7F) << 1) | 1,
        (v >> 7) & 0xFF,
        ((v & 0x7F) << 1) | 1,
    ])


def pcr_bytes(pcr90):
    base = pcr90 & ((1 << 33) - 1)
    return bytes([
        (base >> 25) & 0xFF,
        (base >> 17) & 0xFF,
        (base >> 9) & 0xFF,
        (base >> 1) & 0xFF,
        ((base & 0x01) << 7) | 0x7E,      # 6 个保留位 + 扩展高位
        0x00,
    ])


class TsWriter:
    """一个 PAT（PID 0），一个 PMT（PID 0x1000），其中包含一条 H.264 流
    和一条 ADTS-AAC 流；视频 PID 上发送专用的 PCR 数据包；每个访问单元
    一个 PES。"""

    def __init__(self, out):
        self.out = out
        self.cc = {}
        self.pmt_pid = 0x1000
        self.vpid = 0x0100
        self.apid = 0x0101
        self.last_psi = -10 ** 9

    def _packet(self, pid, afc, payload=b"", pusi=False):
        """输出一个数据包；afc 为 0x10（仅负载）、0x20（仅适配域）或
        0x30（两者都有——此时 payload 已自带适配域）。pusi 在 PSI 段或
        PES 包的第一个数据包上置位。"""
        cc = self.cc.get(pid, 0)
        self.cc[pid] = (cc + 1) & 0x0F
        head = bytes([0x47,
                      (0x40 if pusi else 0x00) | ((pid >> 8) & 0x1F),
                      pid & 0xFF,
                      afc | cc])
        if afc == 0x20:
            inner = payload if payload else b"\x00"        # 标志字节
            body = bytes([183]) + inner + b"\xff" * (183 - len(inner))
        else:
            body = payload
        self.out.write(head + body)

    def psi(self, now90):
        if now90 - self.last_psi < 9000:                    # 每 100 ms 重复一次
            return
        self.last_psi = now90

        pat = bytearray([0x00, 0xB0, 0x0D, 0x00, 0x01, 0xC1, 0x00, 0x00])
        pat += bytes([0x00, 0x01,                                  # program_number（节目号）
                      0xE0 | ((self.pmt_pid >> 8) & 0x1F), self.pmt_pid & 0xFF])
        pat += struct.pack(">I", crc32_mpeg(bytes(pat)))
        self._write_psi_section(0, bytes(pat))

        pmt = bytearray([0x02, 0xB0, 0x00, 0x00, 0x01, 0xC1, 0x00, 0x00])
        pmt += bytes([0xE0 | ((self.vpid >> 8) & 0x1F), self.vpid & 0xFF, 0xF0, 0x00])
        pmt += bytes([0x1B, 0xE0 | ((self.vpid >> 8) & 0x1F), self.vpid & 0xFF,
                      0xF0, 0x00])                          # H.264
        pmt += bytes([0x0F, 0xE0 | ((self.apid >> 8) & 0x1F), self.apid & 0xFF,
                      0xF0, 0x00])                          # ADTS AAC
        sec_len = len(pmt) - 3 + 4
        pmt[1] = 0xB0 | ((sec_len >> 8) & 0x0F)
        pmt[2] = sec_len & 0xFF
        pmt += struct.pack(">I", crc32_mpeg(bytes(pmt)))
        self._write_psi_section(self.pmt_pid, bytes(pmt))

    def _write_psi_section(self, pid, section):
        self._packet(pid, 0x10, b"\x00" + section + b"\xff" * (183 - len(section)), pusi=True)

    def pes(self, pid, stream_id, pts90, dts90, data, unbound_length=False,
            pcr90=None):
        if dts90 is not None and dts90 != pts90:
            flags, stamps = 0xC0, ts_bits(pts90) + ts_bits(dts90, False)
        else:
            flags, stamps = 0x80, ts_bits(pts90)
        pes_len = 0 if unbound_length else 3 + len(stamps) + len(data)
        if pes_len > 0xFFFF:
            pes_len = 0
        payload = (bytes([0x00, 0x00, 0x01, stream_id]) +
                   struct.pack(">H", pes_len) +
                   bytes([0x80, flags, len(stamps)]) + stamps + data)
        pos = 0
        first = True
        while pos < len(payload):
            # 第一个数据包可以在适配域里携带 PCR：一个长度字节加一个标志
            # 字节，再加 6 个 PCR 字节，所以剩余 176 字节负载。较短的末尾
            # 数据包也用同样方式填充：adaptation_field_length + payload
            # 始终等于 183。
            inner = b""
            if first and pcr90 is not None:
                inner = b"\x10" + pcr_bytes(pcr90)        # 标志：存在 PCR
            room = 184 - (1 + len(inner) if inner else 0)
            chunk = payload[pos:pos + room]
            pos += len(chunk)
            af_len = 183 - len(chunk)
            if inner:
                body = bytes([af_len]) + inner + b"\xff" * (af_len - len(inner))
                self._packet(pid, 0x30, body + chunk, pusi=first)
            elif af_len == 0:                    # 只剩一个填充字节，无标志
                self._packet(pid, 0x30, b"\x00" + chunk, pusi=first)
            elif af_len > 0:
                body = bytes([af_len]) + b"\x00" + b"\xff" * (af_len - 1)
                self._packet(pid, 0x30, body + chunk, pusi=first)
            else:
                self._packet(pid, 0x10, chunk, pusi=first)
            first = False

    def pcr_packet(self, pid, pcr90):
        self._packet(pid, 0x20, b"\x00" + pcr_bytes(pcr90))


def annexb(data, nal_len, sps_pps):
    """长度前缀的 H.264 样本 -> 带访问单元分隔符的 Annex-B 访问单元。

    分隔符很关键：解复用器靠它在字节流中寻找访问单元的边界。
    没有它，Media Foundation 返回的是任意的 8 KB 数据块而不是帧，
    解码器无法使用。
    """
    out = bytearray(b"\x00\x00\x00\x01\x09\xf0")
    p = 0
    while p + nal_len <= len(data):
        n = int.from_bytes(data[p:p + nal_len], "big")
        p += nal_len
        if n <= 0 or p + n > len(data):
            break
        nal_type = data[p] & 0x1F
        if nal_type != 9:                    # 已有自己的分隔符，足够
            if nal_type == 5:                # IDR：重复参数集
                for ps in sps_pps:
                    out += b"\x00\x00\x00\x01" + ps
            out += b"\x00\x00\x00\x01" + data[p:p + n]
        p += n
    return bytes(out)


def adts_header(payload_len, aot, sfi, chan):
    length = payload_len + 7
    return bytes([
        0xFF,
        0xF1,                                              # MPEG-4，layer 0，无 CRC
        (((aot - 1) & 0x03) << 6) | ((sfi & 0x0F) << 2) | ((chan >> 2) & 0x01),
        ((chan & 0x03) << 6) | ((length >> 11) & 0x03),
        (length >> 3) & 0xFF,
        ((length & 0x07) << 5) | 0x1F,                     # fullness 1023 = VBR
        0xFC,                                              # fullness 低位，1 个块
    ])


def main():
    if len(sys.argv) < 3:
        print("usage: mp4_to_ts.py in.mp4 out.ts [seconds]", file=sys.stderr)
        return 2
    limit = float(sys.argv[3]) if len(sys.argv) >= 4 else None

    with open(sys.argv[1], "rb") as f:
        buf = f.read()

    moov = None
    for b in boxes(buf, 0, len(buf)):
        if b.type == "moov":
            moov = b
    if moov is None:
        print("no moov box", file=sys.stderr)
        return 1

    video = audio = None
    for t in children(buf, moov, "trak"):
        info = parse_track(buf, t)
        if info["handler"] == "vide" and video is None:
            video = info
        elif info["handler"] == "soun" and audio is None:
            audio = info

    if video is None or video["entry"] is None:
        print("no video track", file=sys.stderr)
        return 1

    avcc = avcc_of(buf, video["entry"])
    if avcc is None:
        print("no avcC (not H.264?)", file=sys.stderr)
        return 1
    nal_len = (avcc[4] & 0x03) + 1
    p = 6
    sps_pps = []
    for _ in range(avcc[5] & 0x1F):
        n = struct.unpack(">H", avcc[p:p + 2])[0]
        p += 2
        sps_pps.append(avcc[p:p + n])
        p += n
    for _ in range(avcc[p]):
        p += 1
        n = struct.unpack(">H", avcc[p:p + 2])[0]
        p += 2
        sps_pps.append(avcc[p:p + n])
        p += n

    cut = int(limit * 90000) if limit is not None else None

    times = []
    vt = video["timescale"]
    for i, (off, size, dts, cts) in enumerate(video["samples"]):
        dts90 = dts * 90000 // vt
        if cut is not None and dts90 > cut:
            break
        times.append((dts90, 0, i, cts * 90000 // vt, off, size))

    if audio is not None:
        at = audio["timescale"]
        aot, sfi, chan = asc_info(esds_asc(buf, audio["entry"]))
        for i, (off, size, dts, cts) in enumerate(audio["samples"]):
            dts90 = dts * 90000 // at
            if cut is not None and dts90 > cut:
                break
            times.append((dts90, 1, i, cts * 90000 // at, off, size))

    times.sort()

    with open(sys.argv[2], "wb") as fp:
        w = TsWriter(fp)
        for dts90, kind, _idx, pts90, off, size in times:
            w.psi(dts90)
            if kind == 0:
                w.pes(w.vpid, 0xE0, pts90, dts90,
                      annexb(buf[off:off + size], nal_len, sps_pps),
                      unbound_length=True,
                      pcr90=max(0, dts90 - 3000))            # 提前一帧
            else:
                w.pes(w.apid, 0xC0, pts90, None,
                      adts_header(size, aot, sfi, chan) + buf[off:off + size])

    print("wrote %s: %d video, %d audio samples"
          % (sys.argv[2],
             sum(1 for t in times if t[1] == 0),
             sum(1 for t in times if t[1] == 1)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
