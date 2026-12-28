#include "picture_file.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>

#pragma comment(lib, "ole32.lib")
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

std::optional<std::filesystem::path> choosePicture(void* window) {
    const Com com;
    ComPtr<IFileOpenDialog> dialog;
    ComPtr<IShellItem> item;
    const COMDLG_FILTERSPEC kinds[] = {{L"Pictures", L"*.png;*.jpg;*.jpeg;*.gif;*.webp;*.bmp;*.ico"}, {L"All files", L"*.*"}};
    wchar_t* path = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) || FAILED(dialog->SetFileTypes(2, kinds)) || FAILED(dialog->Show(static_cast<HWND>(window))) ||
        FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return {};
    std::filesystem::path out(path);
    CoTaskMemFree(path);
    return out;
}

}  // namespace mc
