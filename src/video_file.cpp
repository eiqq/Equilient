#include "video_file.h"

#include "log.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <codecapi.h>
#include <atomic>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")

namespace mc {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

static fs::path unused(const fs::path& file) {
    static std::atomic<unsigned> made{0};
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    for (std::uint64_t n = std::uint64_t(now.QuadPart) * 31 + GetCurrentProcessId() + ++made;; n++) {
        fs::path at = fs::path(file).replace_extension(".part" + std::to_string(n % 100000000) + ".mp4");
        std::error_code none;
        if (!fs::exists(fs::symlink_status(at, none))) return at;
    }
}

VideoFile::VideoFile(fs::path to, Shape s) : file(std::move(to)), part(unused(file)), shape(s), worker([this] { run(); }) {}

VideoFile::~VideoFile() {
    {
        std::lock_guard guard(lock);
        if (!closed) dropped = closed = true;
    }
    more.notify_all();
    worker.join();
}

bool VideoFile::room() {
    std::lock_guard guard(lock);
    return now == Writing && !closed && queue.size() < kWaiting;
}
bool VideoFile::add(Picture rgba, Sound pcm) {
    {
        std::lock_guard guard(lock);
        if (now != Writing || closed) return false;
        queue.emplace_back(std::move(rgba), std::move(pcm));
    }
    more.notify_all();
    return true;
}
void VideoFile::drop() {
    {
        std::lock_guard guard(lock);
        if (now == Writing) dropped = closed = true, queue.clear();
    }
    more.notify_all();
}
long VideoFile::error() {
    std::lock_guard guard(lock);
    return why;
}
void VideoFile::finish() {
    {
        std::lock_guard guard(lock);
        closed = true;
    }
    more.notify_all();
}
VideoFile::Stage VideoFile::stage() {
    std::lock_guard guard(lock);
    return now;
}
int VideoFile::written() {
    std::lock_guard guard(lock);
    return count;
}

void VideoFile::run() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED), started = MFStartup(MF_VERSION);
    HRESULT hr = started;
    try { if (SUCCEEDED(hr)) hr = write(); } catch (const std::exception&) { hr = E_OUTOFMEMORY; }
    if (SUCCEEDED(started)) MFShutdown();
    if (SUCCEEDED(com)) CoUninitialize();
    std::error_code error;
    std::lock_guard guard(lock);  // 그만두는 것과 이름을 바꾸는 것이 엇갈리지 않게
    const bool keep = SUCCEEDED(hr) && !dropped;
    if (keep && !MoveFileExW(part.c_str(), file.c_str(), 0)) hr = HRESULT_FROM_WIN32(GetLastError());  // 그사이 생긴 파일을 덮지 않는다
    if (!keep || FAILED(hr)) if (fs::remove(part, error); error) logWarn("An unfinished video could not be removed: %s", part.filename().u8string().c_str());
    if (FAILED(hr)) logWarn("The video could not be written (0x%08lx)", static_cast<unsigned long>(hr));
    now = keep && SUCCEEDED(hr) ? Saved : Failed, why = hr;
    queue.clear();
}

long VideoFile::write() {
#define TRY(call) do { if (const HRESULT hr = (call); FAILED(hr)) return hr; } while (0)
    const UINT32 w = UINT32(shape.width), h = UINT32(shape.height), fps = UINT32(shape.fps);
    ComPtr<IMFAttributes> how;
    ComPtr<IMFMediaType> out, input;
    TRY(MFCreateAttributes(&how, 2));
    TRY(how->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE));
    TRY(how->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE));  // 줄은 우리가 세운다
    TRY(MFCreateMediaType(&out)); TRY(MFCreateMediaType(&input));
    for (auto* type : {out.Get(), input.Get()}) {
        TRY(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        TRY(type->SetGUID(MF_MT_SUBTYPE, type == out.Get() ? MFVideoFormat_H264 : MFVideoFormat_RGB32));
        TRY(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
        TRY(MFSetAttributeSize(type, MF_MT_FRAME_SIZE, w, h));
        TRY(MFSetAttributeRatio(type, MF_MT_FRAME_RATE, fps, 1));
        TRY(MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    }
    TRY(out->SetUINT32(MF_MT_AVG_BITRATE, UINT32(shape.bitrate) * 1000000u));
    TRY(out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High));
    TRY(input->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(-LONG(w * 4))));  // 맨 아래 줄부터
    ComPtr<IMFMediaType> spoken, raw;
    if (shape.sound) for (const bool aac : {true, false}) {
        auto& type = aac ? spoken : raw;
        TRY(MFCreateMediaType(&type));
        TRY(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio));
        TRY(type->SetGUID(MF_MT_SUBTYPE, aac ? MFAudioFormat_AAC : MFAudioFormat_PCM));
        TRY(type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16));
        TRY(type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate));
        TRY(type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2));
        TRY(type->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, aac ? 24000 : kRate * 4));  // 192 kbps. 윈도우의 인코더가 받는 것 가운데 가장 크다
        if (!aac) TRY(type->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4));
    }
    ComPtr<IMFSinkWriter> writer;
    DWORD stream = 0, voice = 0;
    const auto begin = [&]() -> HRESULT {
        writer.Reset();
        TRY(MFCreateSinkWriterFromURL(part.c_str(), nullptr, how.Get(), &writer));
        TRY(writer->AddStream(out.Get(), &stream));
        TRY(writer->SetInputMediaType(stream, input.Get(), nullptr));
        if (shape.sound) {
            TRY(writer->AddStream(spoken.Get(), &voice));
            TRY(writer->SetInputMediaType(voice, raw.Get(), nullptr));
        }
        return writer->BeginWriting();
    };
    if (FAILED(begin())) {  // 그래픽카드의 인코더가 이 크기를 못 하거나 다른 것이 쓰고 있다. 윈도우의 것으로
        TRY(how->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE));
        TRY(begin());
    }
    LONGLONG heard = 0;
    for (int i = 0;; i++) {
        Picture one;
        Sound pcm;
        {
            std::unique_lock guard(lock);
            more.wait(guard, [&] { return closed || !queue.empty(); });
            if (dropped) return S_OK;
            if (queue.empty()) break;
            one = std::move(queue.front().first), pcm = std::move(queue.front().second), queue.pop_front();
        }
        const DWORD size = w * h * 4;
        if (one.size() != size) return E_INVALIDARG;
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFSample> sample;
        BYTE* to = nullptr;
        TRY(MFCreateMemoryBuffer(size, &buffer));
        TRY(buffer->Lock(&to, nullptr, nullptr));
        for (DWORD p = 0; p < size; p += 4) to[p] = one[p + 2], to[p + 1] = one[p + 1], to[p + 2] = one[p], to[p + 3] = 255;
        TRY(buffer->Unlock());
        TRY(buffer->SetCurrentLength(size));
        TRY(MFCreateSample(&sample));
        TRY(sample->AddBuffer(buffer.Get()));
        const LONGLONG at = i * 10000000LL / fps;
        TRY(sample->SetSampleTime(at));
        TRY(sample->SetSampleDuration((i + 1) * 10000000LL / fps - at));
        TRY(writer->WriteSample(stream, sample.Get()));
        if (const DWORD bytes = DWORD(pcm.size() * 2); shape.sound && bytes) {
            TRY(MFCreateMemoryBuffer(bytes, &buffer));
            TRY(buffer->Lock(&to, nullptr, nullptr));
            std::memcpy(to, pcm.data(), bytes);
            TRY(buffer->Unlock());
            TRY(buffer->SetCurrentLength(bytes));
            TRY(MFCreateSample(&sample));
            TRY(sample->AddBuffer(buffer.Get()));
            const LONGLONG since = heard * 10000000LL / kRate;
            heard += LONGLONG(pcm.size() / 2);
            TRY(sample->SetSampleTime(since));
            TRY(sample->SetSampleDuration(heard * 10000000LL / kRate - since));
            TRY(writer->WriteSample(voice, sample.Get()));
        }
        std::lock_guard guard(lock);
        count = i + 1;
    }
    return count ? writer->Finalize() : E_ABORT;
#undef TRY
}

}  // namespace mc
