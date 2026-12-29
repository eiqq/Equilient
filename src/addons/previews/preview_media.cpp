#include "link_previews.h"
#include "../../picture_file.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace mc {
namespace {
using Microsoft::WRL::ComPtr;
using Picture = LinkPreviews::Picture;
using Progress = LinkPreviews::Progress;
constexpr UINT kFrames = 300;
constexpr double kPixels = (32 << 20) / 4;
struct Com {
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Com() { if (SUCCEEDED(init)) CoUninitialize(); }
};
struct Media {
    HRESULT init = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    ~Media() { if (SUCCEEDED(init)) MFShutdown(); }
};
bool valid(UINT w, UINT h) { return w && h && w <= 16384 && h <= 16384 && std::uint64_t(w) * h <= 16777216; }

Image canvas(UINT w, UINT h, int size, UINT count, int maxWidth) {
    const double scale = std::min({1., double(size) / std::max(w, h), double(maxWidth) / w, std::sqrt(kPixels / count / w / h)});
    const int dw = std::max(1, int(w * scale)), dh = std::max(1, int(h * scale));
    return {dw, dh, Bytes(std::size_t(dw) * dh * 4)};
}

int property(IWICMetadataQueryReader* reader, const wchar_t* key) {
    PROPVARIANT value{};
    int n = 0;
    if (reader && SUCCEEDED(reader->GetMetadataByName(key, &value))) {
        if (value.vt == VT_UI2) n = value.uiVal;
        if (value.vt == VT_UI1) n = value.bVal;
        PropVariantClear(&value);
    }
    return n;
}

bool gif(Picture& p, int size, bool still, const Progress& progress) {
    auto& bytes = *p.file;
    if (bytes.size() < 13) return false;
    const UINT w = bytes[6] + bytes[7] * 256, h = bytes[8] + bytes[9] * 256;
    if (!valid(w, h)) return false;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    UINT count = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&stream)) || FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), DWORD(bytes.size()))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrameCount(&count)) || !count) return false;
    count = still ? 1 : std::min(count, kFrames);
    Image sheet = canvas(w, h, size, count, size);
    const int dw = sheet.width, dh = sheet.height;
    int duration = 0;
    for (UINT i = 0; i < count && !progress.cancelled; ++i) {
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICMetadataQueryReader> info;
        ComPtr<IWICBitmapSource> rgba;
        UINT fw = 0, fh = 0;
        if (FAILED(decoder->GetFrame(i, &frame)) || FAILED(frame->GetSize(&fw, &fh)) || !valid(fw, fh) ||
            FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA, frame.Get(), &rgba))) return false;
        frame->GetMetadataQueryReader(&info);
        const UINT left = property(info.Get(), L"/imgdesc/Left"), top = property(info.Get(), L"/imgdesc/Top");
        const int delay = property(info.Get(), L"/grctlext/Delay"), disposal = property(info.Get(), L"/grctlext/Disposal");
        if (left + fw > w || top + fh > h) return false;
        Bytes pixels(std::size_t(fw) * fh * 4);
        if (FAILED(rgba->CopyPixels(nullptr, fw * 4, UINT(pixels.size()), pixels.data()))) return false;
        Bytes previous;
        if (disposal == 3) previous = sheet.rgba;
        const UINT x0 = (left * dw + w - 1) / w, x1 = ((left + fw) * dw + w - 1) / w;
        const UINT y0 = (top * dh + h - 1) / h, y1 = ((top + fh) * dh + h - 1) / h;
        for (UINT y = y0; y < y1; ++y) for (UINT x = x0; x < x1; ++x) {
            const auto* src = pixels.data() + ((y * h / dh - top) * fw + x * w / dw - left) * 4;
            if (src[3]) std::memcpy(sheet.rgba.data() + (y * dw + x) * 4, src, 4);
        }
        p.frames.push_back(sheet);
        p.ends.push_back(duration += delay ? delay * 10 : 100);
        if (disposal == 2) for (UINT y = y0; y < y1; ++y) std::memset(sheet.rgba.data() + (y * dw + x0) * 4, 0, (x1 - x0) * 4);
        if (disposal == 3) sheet.rgba.swap(previous);
    }
    return !p.frames.empty();
}

bool rgb(IMFSample* sample, UINT w, UINT h, LONG stride, Image& out) {
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) return false;
    ComPtr<IMF2DBuffer> plane;
    BYTE *data = nullptr, *first = nullptr;
    DWORD length = 0;
    const bool direct = SUCCEEDED(buffer.As(&plane)) && SUCCEEDED(plane->Lock2D(&first, &stride));
    if (!direct) {
        if (FAILED(buffer->Lock(&data, nullptr, &length))) return false;
        if (std::abs(std::int64_t(stride)) * (h - 1) + w * 4 > length) { buffer->Unlock(); return false; }
        first = data + (stride < 0 ? (1LL - h) * stride : 0);
    }
    const bool ok = first && std::abs(std::int64_t(stride)) >= w * 4;
    if (ok) for (int y = 0; y < out.height; ++y) {
        const BYTE* row = first + (std::int64_t(y) * h / out.height) * stride;
        BYTE* dst = out.rgba.data() + y * out.width * 4;
        for (int x = 0; x < out.width; ++x, dst += 4) {
            const BYTE* src = row + x * w / out.width * 4;
            dst[0] = src[2], dst[1] = src[1], dst[2] = src[0], dst[3] = 255;
        }
    }
    if (direct) plane->Unlock2D();
    else buffer->Unlock();
    return ok;
}

bool mp4(Picture& p, int size, bool still, const Progress& progress) {
    const Media media;
    if (FAILED(media.init)) return false;
    ComPtr<IStream> data;
    data.Attach(SHCreateMemStream(p.file->data(), UINT(p.file->size())));
    ComPtr<IMFByteStream> bytes;
    ComPtr<IMFAttributes> attr;
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFMediaType> native, request, type;
    constexpr DWORD video = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    UINT32 w = 0, h = 0;
    if (!data || FAILED(MFCreateMFByteStreamOnStream(data.Get(), &bytes)) || FAILED(MFCreateAttributes(&attr, 1)) ||
        FAILED(attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE)) ||
        FAILED(MFCreateSourceReaderFromByteStream(bytes.Get(), attr.Get(), &reader)) ||
        FAILED(reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE)) || FAILED(reader->SetStreamSelection(video, TRUE)) ||
        FAILED(reader->GetNativeMediaType(video, 0, &native)) || FAILED(MFGetAttributeSize(native.Get(), MF_MT_FRAME_SIZE, &w, &h)) || !valid(w, h) ||
        FAILED(MFCreateMediaType(&request)) || FAILED(request->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) ||
        FAILED(request->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32)) || FAILED(reader->SetCurrentMediaType(video, nullptr, request.Get())) ||
        FAILED(reader->GetCurrentMediaType(video, &type)) || FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h)) || !valid(w, h)) return false;
    PROPVARIANT duration{};
    UINT count = kFrames;
    if (SUCCEEDED(reader->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &duration))) {
        if (duration.vt == VT_UI8) count = UINT(std::min<UINT64>(kFrames, duration.uhVal.QuadPart / 400000 + 1));
        PropVariantClear(&duration);
    }
    const LONG stride = LONG(MFGetAttributeUINT32(type.Get(), MF_MT_DEFAULT_STRIDE, w * 4));
    Image current = canvas(w, h, size, still ? 1 : count, 480);
    const UINT cap = still ? 1 : std::min(kFrames, UINT((32u << 20) / current.rgba.size()));
    LONGLONG start = 0;
    bool have = false;
    auto emit = [&](LONGLONG end) {
        while (p.frames.size() < cap && LONGLONG(p.frames.size()) * 400000 < end) {
            p.frames.push_back(current);
            p.ends.push_back(int(p.frames.size()) * 40);
        }
    };
    LONGLONG last = 0;
    for (int i = 0; i < 3600 && !progress.cancelled; ++i) {
        DWORD flags = 0;
        LONGLONG time = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(video, 0, nullptr, &flags, &time, &sample)) ||
            (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))) return false;
        if (sample) {
            if (!have) start = time;
            if (time < start || UINT64(time) - UINT64(start) > 36000000000ULL) break;
            if (have) emit(time - start);
            if (p.frames.size() >= cap) break;
            if (!rgb(sample.Get(), w, h, stride, current)) return false;
            have = true;
            LONGLONG delay = 0;
            sample->GetSampleDuration(&delay);
            last = time - start + (delay > 0 && delay <= 100000000 ? delay : 400000);
            if (still) break;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    }
    if (have) emit(last);
    return !p.frames.empty();
}
}  // namespace

std::shared_ptr<Picture> LinkPreviews::decode(File file, int size, bool still, const Progress& progress) {
    if (!file || file->size() < 8 || file->size() > (16u << 20) || size < 1 || size > 1920 || progress.cancelled) return {};
    const auto* b = file->data();
    auto p = std::make_shared<Picture>();
    p->file = std::move(file);
    const Com com;
    if (!std::memcmp(b, "GIF", 3)) {
        if (!gif(*p, size, still, progress)) return {};
    } else if (!std::memcmp(b + 4, "ftyp", 4)) {
        if (!mp4(*p, size, still, progress)) return {};
    } else {
        if (std::memcmp(b, "\x89PNG", 4) && std::memcmp(b, "\xff\xd8\xff", 3) &&
            (p->file->size() < 12 || std::memcmp(b, "RIFF", 4) || std::memcmp(b + 8, "WEBP", 4))) return {};
        auto image = decodePicture(*p->file, size, size);
        if (!image || image->width < 1 || image->height < 1) return {};
        p->frames.push_back(std::move(*image));
    }
    return progress.cancelled ? nullptr : p;
}
}  // namespace mc
