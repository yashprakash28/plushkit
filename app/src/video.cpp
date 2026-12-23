// Video in and out through Windows Media Foundation (part of Windows, nothing to install).
//   extractVideoFrames: a few evenly spaced frames of a reference video, for the vision model.
//   VideoWriter: saves rendered frames as an H.264 MP4.
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <algorithm>
#include <vector>
#include "stb_image_write.h"
#include "http.h"
#include "studio.h"

namespace px {

namespace {

template <class T>
struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() { return p; }
    operator T*() { return p; }
};

struct MediaFoundation {
    bool ok = false;
    MediaFoundation() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        (void)hr;
        ok = SUCCEEDED(MFStartup(MF_VERSION));
    }
};
bool startMf() {
    static thread_local bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) || true;
    static MediaFoundation mf;
    (void)com;
    return mf.ok;
}

void appendBytes(void* ctx, void* data, int size) { ((std::string*)ctx)->append((const char*)data, size); }

}  // namespace

bool extractVideoFrames(const std::string& path, int count, std::vector<Picture>& frames, float* seconds, std::string* err) {
    auto fail = [&](const char* what) { if (err) *err = what; return false; };
    if (!startMf()) return fail("Windows Media Foundation is not available on this PC");
    Com<IMFAttributes> attr;
    MFCreateAttributes(&attr, 1);
    attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    Com<IMFSourceReader> reader;
    if (FAILED(MFCreateSourceReaderFromURL(widen(path).c_str(), attr, &reader))) return fail("this file could not be opened as a video");
    Com<IMFMediaType> want;
    MFCreateMediaType(&want);
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (FAILED(reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, want))) return fail("this video format cannot be decoded on this PC");
    Com<IMFMediaType> got;
    reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &got);
    UINT32 w = 0, h = 0;
    MFGetAttributeSize(got, MF_MT_FRAME_SIZE, &w, &h);
    LONG stride = (LONG)MFGetAttributeUINT32(got, MF_MT_DEFAULT_STRIDE, w * 4);
    if (!w || !h) return fail("the video has no picture size");
    PROPVARIANT dur;
    PropVariantInit(&dur);
    LONGLONG duration = 0;
    if (SUCCEEDED(reader->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &dur))) duration = (LONGLONG)dur.uhVal.QuadPart;
    PropVariantClear(&dur);
    if (duration <= 0) duration = 50000000;  // 5 s when the file does not say
    if (seconds) *seconds = (float)duration / 1e7f;

    const int outW = std::min<int>((int)w, 512), outH = std::max(1, (int)((double)h * outW / w));
    for (int i = 0; i < count; ++i) {
        PROPVARIANT pos;
        PropVariantInit(&pos);
        pos.vt = VT_I8;
        pos.hVal.QuadPart = (LONGLONG)((double)duration * (i + .5) / count);
        reader->SetCurrentPosition(GUID_NULL, pos);
        Com<IMFSample> sample;
        DWORD flags = 0;
        for (int tries = 0; tries < 30 && !sample.p; ++tries) {
            if (FAILED(reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, nullptr, &sample))) break;
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        }
        if (!sample.p) continue;
        Com<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) continue;
        BYTE* data = nullptr;
        DWORD length = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &length))) continue;
        std::vector<uint8_t> rgb((size_t)outW * outH * 3);
        bool bottomUp = stride < 0;
        size_t rowBytes = (size_t)w * 4;
        for (int y = 0; y < outH; ++y) {
            int sy = (int)((double)y * h / outH);
            if (bottomUp) sy = (int)h - 1 - sy;
            const BYTE* row = data + (size_t)sy * rowBytes;
            if ((size_t)(sy + 1) * rowBytes > length) break;
            for (int x = 0; x < outW; ++x) {
                const BYTE* p = row + (size_t)((double)x * w / outW) * 4;
                uint8_t* o = &rgb[((size_t)y * outW + x) * 3];
                o[0] = p[2]; o[1] = p[1]; o[2] = p[0];
            }
        }
        buffer->Unlock();
        Picture pic;
        pic.mime = "image/jpeg";
        stbi_write_jpg_to_func(appendBytes, &pic.bytes, outW, outH, 3, rgb.data(), 82);
        frames.push_back(std::move(pic));
    }
    if (frames.empty()) return fail("no frames could be read from the video");
    return true;
}

// ---- writer -------------------------------------------------------------------------------
struct WriterImpl {
    Com<IMFSinkWriter> writer;
    DWORD stream = 0;
    int w = 0, h = 0, fps = 30;
    LONGLONG frame = 0;
};

VideoWriter::~VideoWriter() { close(); }

bool VideoWriter::open(const std::string& path, int w, int h, int fps, std::string* err) {
    auto fail = [&](const char* what) { if (err) *err = what; return false; };
    if (!startMf()) return fail("Windows Media Foundation is not available on this PC");
    w &= ~1; h &= ~1;
    auto impl = new WriterImpl();
    impl_ = impl;
    impl->w = w; impl->h = h; impl->fps = fps;
    if (FAILED(MFCreateSinkWriterFromURL(widen(path).c_str(), nullptr, nullptr, &impl->writer))) return fail("cannot create the video file");
    Com<IMFMediaType> out;
    MFCreateMediaType(&out);
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32(MF_MT_AVG_BITRATE, 8000000);
    out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(out, MF_MT_FRAME_SIZE, w, h);
    MFSetAttributeRatio(out, MF_MT_FRAME_RATE, fps, 1);
    MFSetAttributeRatio(out, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (FAILED(impl->writer->AddStream(out, &impl->stream))) return fail("this PC has no H.264 video encoder");
    Com<IMFMediaType> in;
    MFCreateMediaType(&in);
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    in->SetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32)(w * 4));  // top row first
    MFSetAttributeSize(in, MF_MT_FRAME_SIZE, w, h);
    MFSetAttributeRatio(in, MF_MT_FRAME_RATE, fps, 1);
    MFSetAttributeRatio(in, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (FAILED(impl->writer->SetInputMediaType(impl->stream, in, nullptr))) return fail("the video encoder refused the picture format");
    if (FAILED(impl->writer->BeginWriting())) return fail("the video encoder could not start");
    return true;
}

bool VideoWriter::add(const uint8_t* rgba) {
    auto impl = (WriterImpl*)impl_;
    if (!impl || !impl->writer.p) return false;
    const DWORD bytes = (DWORD)(impl->w * impl->h * 4);
    Com<IMFMediaBuffer> buffer;
    if (FAILED(MFCreateMemoryBuffer(bytes, &buffer))) return false;
    BYTE* data = nullptr;
    if (FAILED(buffer->Lock(&data, nullptr, nullptr))) return false;
    for (DWORD i = 0; i < bytes; i += 4) { data[i] = rgba[i + 2]; data[i + 1] = rgba[i + 1]; data[i + 2] = rgba[i]; data[i + 3] = 255; }
    buffer->Unlock();
    buffer->SetCurrentLength(bytes);
    Com<IMFSample> sample;
    MFCreateSample(&sample);
    sample->AddBuffer(buffer);
    const LONGLONG step = 10000000LL / impl->fps;
    sample->SetSampleTime(impl->frame * step);
    sample->SetSampleDuration(step);
    impl->frame++;
    return SUCCEEDED(impl->writer->WriteSample(impl->stream, sample));
}

bool VideoWriter::close() {
    auto impl = (WriterImpl*)impl_;
    if (!impl) return false;
    bool ok = impl->writer.p && SUCCEEDED(impl->writer->Finalize());
    delete impl;
    impl_ = nullptr;
    return ok;
}

}  // namespace px
