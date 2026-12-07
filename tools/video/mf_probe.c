/*
 * mf_probe.c - 报告 Windows Media Foundation 能从一个文件中解码出什么。
 *
 *   gcc -O2 -o mf_probe.exe tools/video/mf_probe.c -lmfplat -lmfreadwrite -lmfuuid -lole32 -luuid
 *   mf_probe.exe "C:\path\to\clip.mp4"
 *
 * 这是 bdd/bdd_video 的开发辅助工具：先打印容器以及每条流的编解码器，
 * 再让 Source Reader 把第一条视频流转成 RGB32、把第一条音频流转成
 * 16 位单声道 PCM 并读取几个样本，这样在编写驱动之前就能知道
 * 确切的输出布局（stride、方向）。
 */

#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <stdio.h>
#include <stdlib.h>

static const char *guid_name(const GUID *g)
{
    static const struct { const GUID *g; const char *n; } tab[] = {
        { &MFMediaType_Video, "video" },
        { &MFMediaType_Audio, "audio" },
        { &MFVideoFormat_H264, "H264" },
        { &MFVideoFormat_HEVC, "HEVC" },
        { &MFVideoFormat_MPEG2, "MPEG2" },
        { &MFVideoFormat_RGB32, "RGB32" },
        { &MFVideoFormat_NV12, "NV12" },
        { &MFAudioFormat_AAC, "AAC" },
        { &MFAudioFormat_MPEG, "MP3/MP2" },
        { &MFAudioFormat_PCM, "PCM" },
        { &MFVideoFormat_MJPG, "MJPEG" },
    };
    size_t i;
    for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
        if (IsEqualGUID(g, tab[i].g)) return tab[i].n;
    return "?";
}

/* MF_MT_FRAME_SIZE / MF_MT_FRAME_RATE 是打包的 64 位值：[hi][lo]。 */
static void get_packed2(IMFAttributes *a, const GUID *key, UINT32 *hi, UINT32 *lo)
{
    UINT64 v = 0;
    IMFAttributes_GetUINT64(a, key, &v);
    *hi = (UINT32)(v >> 32);
    *lo = (UINT32)(v & 0xFFFFFFFFu);
}

static void set_packed2(IMFAttributes *a, const GUID *key, UINT32 hi, UINT32 lo)
{
    IMFAttributes_SetUINT64(a, key, ((UINT64)hi << 32) | lo);
}

static void dump_mt(const char *tag, IMFMediaType *mt)
{
    GUID major = {0}, sub = {0};
    UINT32 w = 0, h = 0, stride = 0, ch = 0, rate = 0, bits = 0;
    UINT32 num = 0, den = 0;

    IMFMediaType_GetGUID(mt, &MF_MT_MAJOR_TYPE, &major);
    IMFMediaType_GetGUID(mt, &MF_MT_SUBTYPE, &sub);
    if (IsEqualGUID(&major, &MFMediaType_Video)) {
        get_packed2((IMFAttributes *)mt, &MF_MT_FRAME_SIZE, &w, &h);
        get_packed2((IMFAttributes *)mt, &MF_MT_FRAME_RATE, &num, &den);
        IMFMediaType_GetUINT32(mt, &MF_MT_DEFAULT_STRIDE, &stride);
        printf("  %s: %s/%s %ux%u fps=%u/%u stride=%d\n", tag,
               guid_name(&major), guid_name(&sub), w, h, num, den, (int)stride);
    } else {
        IMFMediaType_GetUINT32(mt, &MF_MT_AUDIO_NUM_CHANNELS, &ch);
        IMFMediaType_GetUINT32(mt, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
        IMFMediaType_GetUINT32(mt, &MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
        printf("  %s: %s/%s %uch %u Hz %u bit\n", tag,
               guid_name(&major), guid_name(&sub), ch, rate, bits);
    }
    fflush(stdout);
}

static IMFMediaType *make_type(const GUID *major, const GUID *sub)
{
    IMFMediaType *mt = NULL;
    if (FAILED(MFCreateMediaType(&mt))) return NULL;
    IMFMediaType_SetGUID(mt, &MF_MT_MAJOR_TYPE, major);
    IMFMediaType_SetGUID(mt, &MF_MT_SUBTYPE, sub);
    return mt;
}

static int read_a_few(IMFSourceReader *reader, DWORD stream, IMFMediaType *out, int n)
{
    int i, got = 0;
    HRESULT hr = IMFSourceReader_SetCurrentMediaType(reader, stream, NULL, out);
    printf("  SetCurrentMediaType(stream %u) hr=0x%08lx\n", (unsigned)stream, (unsigned long)hr);
    if (FAILED(hr)) return 0;

    for (i = 0; i < n; i++) {
        DWORD flags = 0, actual = 0;
        LONGLONG ts = 0;
        IMFSample *sample = NULL;
        hr = IMFSourceReader_ReadSample(reader, stream, 0, &actual, &flags, &ts, &sample);
        if (FAILED(hr)) { printf("  ReadSample hr=0x%08lx\n", (unsigned long)hr); break; }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { printf("  EOS after %d sample(s)\n", got); break; }
        if (sample != NULL) {
            IMFMediaBuffer *buf = NULL;
            DWORD len = 0;
            IMFMediaType *cur = NULL;
            UINT32 stride = 0;
            IMFSourceReader_GetCurrentMediaType(reader, stream, &cur);
            IMFMediaType_GetUINT32(cur, &MF_MT_DEFAULT_STRIDE, &stride);
            IMFMediaType_Release(cur);
            IMFSample_GetBufferByIndex(sample, 0, &buf);
            IMFMediaBuffer_GetCurrentLength(buf, &len);
            if (got < 3)
                printf("  sample %d: ts=%lld bytes=%lu stride=%d\n", got, (long long)ts, (unsigned long)len, (int)stride);
            IMFMediaBuffer_Release(buf);
            IMFSample_Release(sample);
            got++;
        }
    }
    return got;
}

int main(int argc, char **argv)
{
    wchar_t url[MAX_PATH * 2];
    IMFAttributes *attrs = NULL;
    IMFSourceReader *reader = NULL;
    HRESULT hr;
    GUID major = {0};
    DWORD i;

    UINT32 out_w = 0, out_h = 0;

    if (argc < 2) {
        fprintf(stderr, "usage: mf_probe.exe <file or url> [out_w out_h]\n");
        return 2;
    }
    if (argc >= 4) {
        out_w = (UINT32)atoi(argv[2]);
        out_h = (UINT32)atoi(argv[3]);
    }
    if (MultiByteToWideChar(CP_ACP, 0, argv[1], -1, url, MAX_PATH * 2) == 0) return 2;

    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    printf("CoInitializeEx hr=0x%08lx\n", (unsigned long)hr);
    hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    printf("MFStartup hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr)) return 1;

    MFCreateAttributes(&attrs, 2);
    IMFAttributes_SetUINT32(attrs, &MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    /* 高级视频处理（Windows 8+）支持缩放，但本系统上的 Source Reader
     * 会拒绝它（E_INVALIDARG），所以由驱动自己缩放 RGB32 帧。
     * 这里保持关闭；改成 TRUE 可以试一试。 */
    if (getenv("MF_PROBE_ADV") != NULL)
    {
        IMFAttributes_SetUINT32(attrs, &MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    }

    hr = MFCreateSourceReaderFromURL(url, attrs, &reader);
    printf("MFCreateSourceReaderFromURL hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr)) { printf("  (0x%08lx = not supported / file missing)\n", (unsigned long)hr); return 1; }

    {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        hr = IMFSourceReader_GetPresentationAttribute(reader, MF_SOURCE_READER_MEDIASOURCE,
                                                      &MF_PD_DURATION, &pv);
        printf("duration hr=0x%08lx value=%lld (100ns)\n", (unsigned long)hr, (long long)pv.uhVal.QuadPart);
    }

    for (i = 0; i < 4; i++) {
        IMFMediaType *mt = NULL;
        hr = IMFSourceReader_GetNativeMediaType(reader, i, 0, &mt);
        if (SUCCEEDED(hr)) {
            IMFMediaType_GetGUID(mt, &MF_MT_MAJOR_TYPE, &major);
            if (!IsEqualGUID(&major, &GUID_NULL)) {
                printf("stream %u native:\n", (unsigned)i);
                dump_mt("native", mt);
            }
            IMFMediaType_Release(mt);
        }
    }

    {
        IMFMediaType *mt = NULL;
        if (SUCCEEDED(IMFSourceReader_GetCurrentMediaType(reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &mt))) {
            UINT32 w = 0, h = 0;
            get_packed2((IMFAttributes *)mt, &MF_MT_FRAME_SIZE, &w, &h);
            IMFMediaType_Release(mt);
            printf("video current %ux%u\n", w, h);
            if (out_w != 0 && out_h != 0) {
                w = out_w;
                h = out_h;
                printf("requesting scaled output %ux%u\n", w, h);
            }
            {
                IMFMediaType *out = make_type(&MFMediaType_Video, &MFVideoFormat_RGB32);
                set_packed2((IMFAttributes *)out, &MF_MT_FRAME_SIZE, w, h);
                set_packed2((IMFAttributes *)out, &MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
                set_packed2((IMFAttributes *)out, &MF_MT_FRAME_RATE, 30, 1);
                IMFMediaType_SetUINT32(out, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
                printf("video -> RGB32:\n");
                dump_mt("output", out);
                read_a_few(reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, out, 3);
                IMFMediaType_Release(out);
            }
        }
    }

    {
        IMFMediaType *mt = NULL;
        if (SUCCEEDED(IMFSourceReader_GetCurrentMediaType(reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, &mt))) {
            IMFMediaType_Release(mt);
            {
                IMFMediaType *out = make_type(&MFMediaType_Audio, &MFAudioFormat_PCM);
                IMFMediaType_SetUINT32(out, &MF_MT_AUDIO_NUM_CHANNELS, 1);
                IMFMediaType_SetUINT32(out, &MF_MT_AUDIO_SAMPLES_PER_SECOND, 22050);
                IMFMediaType_SetUINT32(out, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                IMFMediaType_SetUINT32(out, &MF_MT_AUDIO_BLOCK_ALIGNMENT, 2);
                IMFMediaType_SetUINT32(out, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 22050 * 2);
                printf("audio -> PCM:\n");
                dump_mt("output", out);
                read_a_few(reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, out, 3);
                IMFMediaType_Release(out);
            }
        } else {
            printf("no audio stream\n");
        }
    }

    IMFSourceReader_Release(reader);
    IMFAttributes_Release(attrs);
    MFShutdown();
    CoUninitialize();
    return 0;
}
