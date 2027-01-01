#include "picture_file.h"
#include "words.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace mc {
namespace {
using Microsoft::WRL::ComPtr;
struct Com {
    HRESULT r = CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // 창을 가진 스레드는 이미 다른 방식으로 켜 두었다. 그대로 쓰면 된다
    ~Com() { if (SUCCEEDED(r)) CoUninitialize(); }
};
}  // namespace

std::optional<Image> decodePicture(const Bytes& data, int width, int height) {
    const Com com;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICBitmapSource> source;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) || FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data.data()), DWORD(data.size()))) || FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w || !h || w > 16384 || h > 16384) return {};
    const double k = std::min({1.0, double(width) / w, double(height) / h});
    w = std::max(1u, UINT(w * k)), h = std::max(1u, UINT(h * k));
    Image out;
    out.width = int(w), out.height = int(h), out.rgba.resize(std::size_t(w) * h * 4);
    if (FAILED(factory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(frame.Get(), w, h, WICBitmapInterpolationModeFant)) ||
        FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA, scaler.Get(), &source)) || FAILED(source->CopyPixels(nullptr, w * 4, UINT(out.rgba.size()), out.rgba.data()))) return {};
    return out;
}

std::optional<std::string> encodePicture(const Image& image, bool jpeg, int quality, int width) {
    const Com com;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICBitmapSource> source;
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> options;
    const UINT from = UINT(image.width), tall = UINT(image.height);
    if (!from || !tall) return {};
    const UINT w = std::min(from, UINT(std::max(1, width))), h = std::max(1u, UINT(std::uint64_t(tall) * w / from));
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateBitmapFromMemory(from, tall, GUID_WICPixelFormat32bppRGBA, from * 4, UINT(image.rgba.size()), const_cast<BYTE*>(image.rgba.data()), &bitmap)) ||
        FAILED(factory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(bitmap.Get(), w, h, WICBitmapInterpolationModeFant)) ||
        FAILED(WICConvertBitmapSource(format, scaler.Get(), &source)) || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
        FAILED(factory->CreateEncoder(jpeg ? GUID_ContainerFormatJpeg : GUID_ContainerFormatPng, nullptr, &encoder)) || FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, &options))) return {};
    if (jpeg) {
        PROPBAG2 name{};
        name.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT value{};
        value.vt = VT_R4, value.fltVal = float(quality) / 100;
        if (FAILED(options->Write(1, &name, &value))) return {};
    }
    if (FAILED(frame->Initialize(options.Get())) || FAILED(frame->SetSize(w, h)) || FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat24bppBGR ||
        FAILED(frame->WriteSource(source.Get(), nullptr)) || FAILED(frame->Commit()) || FAILED(encoder->Commit())) return {};
    STATSTG size{};
    if (FAILED(stream->Stat(&size, STATFLAG_NONAME)) || FAILED(stream->Seek({}, STREAM_SEEK_SET, nullptr))) return {};
    std::string out(std::size_t(size.cbSize.QuadPart), '\0');
    ULONG got = 0;
    if (FAILED(stream->Read(out.data(), ULONG(out.size()), &got)) || got != out.size()) return {};
    return out;
}

bool copyPicture(const Image& image) {  // CF_DIB: 아래 줄부터, BGRA. 비치는 곳은 흰 바탕으로 (받는 쪽이 대개 투명을 모른다)
    const std::size_t row = std::size_t(image.width) * 4, size = sizeof(BITMAPINFOHEADER) + row * std::size_t(image.height);
    const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!memory) return false;
    auto* to = static_cast<std::uint8_t*>(GlobalLock(memory));
    BITMAPINFOHEADER head{sizeof head, image.width, image.height, 1, 32, BI_RGB};
    std::memcpy(to, &head, sizeof head), to += sizeof head;
    for (int y = image.height; y-- > 0;)
        for (const std::uint8_t* p = image.rgba.data() + std::size_t(y) * row, * end = p + row; p != end; p += 4, to += 4)
            for (int c = 0; c < 4; c++) to[c] = c == 3 ? 255 : std::uint8_t(255 + (p[2 - c] - 255) * p[3] / 255);
    GlobalUnlock(memory);
    if (OpenClipboard(nullptr)) {
        EmptyClipboard();
        const bool done = SetClipboardData(CF_DIB, memory) != nullptr;
        CloseClipboard();
        if (done) return true;
    }
    GlobalFree(memory);
    return false;
}

std::optional<std::filesystem::path> chooseFile(void* window, Ask what, const std::string& name) {
    const Com com;
    ComPtr<IFileDialog> dialog;
    ComPtr<IShellItem> item;
    const COMDLG_FILTERSPEC kPicture{phrase(L"Pictures", L"그림"), L"*.png;*.jpg;*.jpeg;*.gif;*.webp;*.bmp;*.ico"}, kAddon{phrase(L"Add-ons", L"애드온"), L"*.eqa"}, kSkin{phrase(L"Skins", L"스킨"), L"*.png"}, kZip{L"Zip", L"*.zip"};
    const COMDLG_FILTERSPEC kinds[] = {what == Ask::Picture ? kPicture : what == Ask::Addon ? kAddon : what == Ask::Skin ? kSkin : kZip, {phrase(L"All files", L"모든 파일"), L"*.*"}};
    const bool save = what == Ask::SaveZip;
    wchar_t* path = nullptr;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) || FAILED(dialog->SetFileTypes(2, kinds))) return {};
    if (save) dialog->SetDefaultExtension(L"zip"), dialog->SetFileName(std::filesystem::u8path(name).c_str());
    if (FAILED(dialog->Show(static_cast<HWND>(window))) ||
        FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return {};
    std::filesystem::path out(path);
    CoTaskMemFree(path);
    return out;
}

}  // namespace mc
