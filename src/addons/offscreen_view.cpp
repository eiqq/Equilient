#include "offscreen_view.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <roapi.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>
#pragma warning(push, 0)
#include <DispatcherQueue.h>
#include <windows.foundation.h>
#include <windows.graphics.capture.h>
#include <windows.graphics.directx.direct3d11.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <windows.ui.composition.h>
#pragma warning(pop)

#include <array>
#include <cstdio>
#include <deque>
#include <stdexcept>
#include <string>

#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "coremessaging.lib")
#pragma comment(lib, "d3d11.lib")

namespace mc {
namespace {

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HStringReference;
namespace composition = ABI::Windows::UI::Composition;
namespace capture = ABI::Windows::Graphics::Capture;
namespace directx = ABI::Windows::Graphics::DirectX;

void need(HRESULT r, const char* what) {
    if (SUCCEEDED(r)) return;
    char text[64];
    std::snprintf(text, sizeof text, "%s 0x%08lx", what, static_cast<unsigned long>(r));
    throw std::runtime_error(text);
}
template <class T> void close(T& p) {
    ComPtr<ABI::Windows::Foundation::IClosable> c;
    if (p && SUCCEEDED(p.As(&c))) c->Close();
    p.Reset();
}

}  // namespace

struct OffscreenView::Impl {
    int width, height;
    ComPtr<ABI::Windows::System::IDispatcherQueueController> queue;
    ComPtr<composition::ICompositor> compositor;
    ComPtr<composition::IContainerVisual> root;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    // CPU 가 읽을 사본들. 그래픽카드가 바쁘면(게임이 다 쓴다) 다 베낄 때까지 수십 ms 가 걸리므로, 기다리지 않고 다음에 다시 본다
    std::array<ComPtr<ID3D11Texture2D>, 3> copies;
    std::deque<ID3D11Texture2D*> busy, idle;
    ComPtr<capture::IDirect3D11CaptureFramePool> pool;
    ComPtr<capture::IGraphicsCaptureSession> session;
    ~Impl() { close(session), close(pool), close(root), close(compositor); }
};

OffscreenView::OffscreenView(int width, int height) : d(std::make_unique<Impl>()) {
    d->width = width, d->height = height;
    CreateDispatcherQueueController({sizeof(DispatcherQueueOptions), DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE}, &d->queue);  // Compositor 는 이것이 있는 스레드에서만 만들어진다. 이미 있으면 실패하고, 그러면 있는 것을 쓴다
    ComPtr<IInspectable> made, wrapped;
    need(RoActivateInstance(HStringReference(RuntimeClass_Windows_UI_Composition_Compositor).Get(), &made), "compositor");
    need(made.As(&d->compositor), "compositor");
    ComPtr<composition::IVisual> visual;
    need(d->compositor->CreateContainerVisual(&d->root), "visual");
    need(d->root.As(&visual), "visual");
    visual->put_Size({float(width), float(height)});

    need(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d->device, nullptr, &d->context), "d3d11");
    const D3D11_TEXTURE2D_DESC how{UINT(width), UINT(height), 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0};
    for (auto& c : d->copies) need(d->device->CreateTexture2D(&how, nullptr, &c), "texture"), d->idle.push_back(c.Get());
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<directx::Direct3D11::IDirect3DDevice> shared;
    need(d->device.As(&dxgi), "dxgi");
    dxgi->SetGPUThreadPriority(7);  // 아주 작은 일이라 게임의 프레임 사이에 먼저 끼운다
    need(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), &wrapped), "dxgi");
    need(wrapped.As(&shared), "dxgi");

    ComPtr<capture::IGraphicsCaptureItemStatics> items;
    ComPtr<capture::IGraphicsCaptureItem> item;
    ComPtr<capture::IDirect3D11CaptureFramePoolStatics2> pools;
    need(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureItem).Get(), IID_PPV_ARGS(&items)), "capture");
    need(items->CreateFromVisual(visual.Get(), &item), "capture item");
    need(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Graphics_Capture_Direct3D11CaptureFramePool).Get(), IID_PPV_ARGS(&pools)), "capture pool");
    need(pools->CreateFreeThreaded(shared.Get(), directx::DirectXPixelFormat_B8G8R8A8UIntNormalized, 2, {width, height}, &d->pool), "capture pool");
    need(d->pool->CreateCaptureSession(item.Get(), &d->session), "capture session");
    need(d->session->StartCapture(), "capture start");
}
OffscreenView::~OffscreenView() = default;

IUnknown* OffscreenView::target() const { return d->root.Get(); }

bool OffscreenView::poll(Image& out) {
    ComPtr<capture::IDirect3D11CaptureFrame> frame;
    if (!d->idle.empty())
        for (ComPtr<capture::IDirect3D11CaptureFrame> next; SUCCEEDED(d->pool->TryGetNextFrame(&next)) && next;) close(frame), frame = std::move(next);  // 가장 새것만
    if (frame) {
        ComPtr<directx::Direct3D11::IDirect3DSurface> surface;
        ComPtr<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess> access;
        ComPtr<ID3D11Texture2D> texture;
        if (SUCCEEDED(frame->get_Surface(&surface)) && SUCCEEDED(surface.As(&access)) && SUCCEEDED(access->GetInterface(IID_PPV_ARGS(&texture)))) {
            d->context->CopyResource(d->idle.front(), texture.Get()), d->context->Flush();
            d->busy.push_back(d->idle.front()), d->idle.pop_front();
        }
        close(frame);
    }
    D3D11_MAPPED_SUBRESOURCE at{};
    if (d->busy.empty()) return false;
    const HRESULT mapped = d->context->Map(d->busy.front(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &at);
    if (mapped == DXGI_ERROR_WAS_STILL_DRAWING) return false;
    ID3D11Texture2D* const copy = d->busy.front();
    d->busy.pop_front(), d->idle.push_back(copy);
    if (FAILED(mapped)) return false;
    out.width = d->width, out.height = d->height, out.rgba.resize(std::size_t(d->width) * std::size_t(d->height) * 4);
    for (int y = 0; y < d->height; y++) {
        const auto* from = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(at.pData) + std::size_t(y) * at.RowPitch);
        auto* to = reinterpret_cast<std::uint32_t*>(out.rgba.data()) + std::size_t(y) * std::size_t(d->width);
        for (int x = 0; x < d->width; x++) to[x] = 0xff000000u | (from[x] & 0x0000ff00u) | (from[x] & 255) << 16 | (from[x] >> 16 & 255);  // BGRA 를 RGBA 로
    }
    d->context->Unmap(copy, 0);
    return true;
}

}  // namespace mc
