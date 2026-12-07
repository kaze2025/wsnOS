/*
 * mf_cut.c - 用 Media Foundation 从 MP4 中剪出前 N 秒，
 * 压缩样本原样拷贝（不重新编码）。
 *
 *   gcc -O2 -Wall -o mf_cut.exe tools/video/mf_cut.c \
 *       -lmfplat -lmfreadwrite -lmfuuid -lole32 -luuid
 *   mf_cut.exe <in.mp4> <out.mp4> [seconds]
 *
 * 这是 fs_win32/watch/apps/video/clips 下演示素材的开发辅助工具：
 * 仓库不应携带 20 MB 的录屏文件，但视频设备需要真实的 H.264/AAC
 * 文件才能播放。本工具能在一两秒内剪出几秒钟的片段。
 */

#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

static int to_wide(const char *s, wchar_t *out, int cap)
{
    return MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap) > 0;
}

/* 流的原生（存储时）类型，设置为读取器的输出类型，
 * 这样 ReadSample 返回的就是压缩样本。 */
static IMFMediaType *pass_through(IMFSourceReader *reader, DWORD stream)
{
    IMFMediaType *mt = NULL;

    if (FAILED(IMFSourceReader_GetNativeMediaType(reader, stream, 0, &mt)) || mt == NULL) {
        return NULL;
    }
    if (FAILED(IMFSourceReader_SetCurrentMediaType(reader, stream, NULL, mt))) {
        printf("    SetCurrentMediaType(stream %lu) failed\n", (unsigned long)stream);
        IMFMediaType_Release(mt);
        return NULL;
    }
    return mt;
}

int main(int argc, char **argv)
{
    wchar_t in_w[MAX_PATH * 2], out_w[MAX_PATH * 2];
    IMFAttributes *attrs = NULL;
    IMFSourceReader *reader = NULL;
    IMFSinkWriter *sink = NULL;
    IMFMediaType *vt = NULL, *at = NULL;
    DWORD vidx = 0, aidx = 0;
    LONGLONG limit_100ns;
    double seconds;
    HRESULT hr;
    int i;

    if (argc < 3) {
        fprintf(stderr, "usage: mf_cut.exe <in.mp4> <out.mp4> [seconds]\n");
        return 2;
    }
    seconds = (argc >= 4) ? atof(argv[3]) : 3.0;
    limit_100ns = (LONGLONG)(seconds * 10000000.0);

    if (!to_wide(argv[1], in_w, MAX_PATH * 2) || !to_wide(argv[2], out_w, MAX_PATH * 2)) {
        return 2;
    }
    (void)CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_FULL))) {
        fprintf(stderr, "MFStartup failed\n");
        return 1;
    }

    hr = MFCreateSourceReaderFromURL(in_w, NULL, &reader);
    if (FAILED(hr)) {
        printf("cannot open input (hr=0x%08lx)\n", (unsigned long)hr);
        return 1;
    }

    vt = pass_through(reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    at = pass_through(reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    if (vt == NULL) {
        printf("input has no video stream\n");
        return 1;
    }

    MFCreateAttributes(&attrs, 2);
    IMFAttributes_SetGUID(attrs, &MF_TRANSCODE_CONTAINERTYPE, &MFTranscodeContainerType_MPEG4);
    IMFAttributes_SetUINT32(attrs, &MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    hr = MFCreateSinkWriterFromURL(out_w, NULL, attrs, &sink);
    if (FAILED(hr)) {
        printf("cannot create output (hr=0x%08lx)\n", (unsigned long)hr);
        return 1;
    }
    if (FAILED(IMFSinkWriter_AddStream(sink, vt, &vidx)) ||
        FAILED(IMFSinkWriter_SetInputMediaType(sink, vidx, vt, NULL))) {
        printf("cannot add the video stream\n");
        return 1;
    }
    if (at != NULL) {
        if (FAILED(IMFSinkWriter_AddStream(sink, at, &aidx)) ||
            FAILED(IMFSinkWriter_SetInputMediaType(sink, aidx, at, NULL))) {
            printf("cannot add the audio stream, continuing video only\n");
            at = NULL;
        }
    }

    IMFSinkWriter_BeginWriting(sink);

    for (i = 0; i < 2; i++) {
        DWORD stream = (i == 0) ? (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM
                                : (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM;
        DWORD sink_index = (i == 0) ? vidx : aidx;
        long long count = 0;

        if (i == 1 && at == NULL) {
            continue;
        }
        for (;;) {
            DWORD flags = 0, actual = 0;
            LONGLONG ts = 0;
            IMFSample *sample = NULL;

            hr = IMFSourceReader_ReadSample(reader, stream, 0, &actual, &flags, &ts, &sample);
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                if (sample) IMFSample_Release(sample);
                break;
            }
            if (sample == NULL) {
                continue;
            }
            if (ts > limit_100ns) {
                IMFSample_Release(sample);
                break;
            }
            hr = IMFSinkWriter_WriteSample(sink, sink_index, sample);
            if (FAILED(hr)) {
                printf("WriteSample hr=0x%08lx at ts=%lld\n", (unsigned long)hr, (long long)ts);
            }
            IMFSample_Release(sample);
            count++;
        }
        printf("%s samples: %lld\n", (i == 0) ? "video" : "audio", count);
    }

    hr = IMFSinkWriter_Finalize(sink);
    printf("Finalize hr=0x%08lx\n", (unsigned long)hr);

    IMFSourceReader_Release(reader);
    IMFSinkWriter_Release(sink);
    if (vt) IMFMediaType_Release(vt);
    if (at) IMFMediaType_Release(at);
    if (attrs) IMFAttributes_Release(attrs);
    MFShutdown();
    CoUninitialize();
    return FAILED(hr) ? 1 : 0;
}
