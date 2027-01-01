// 맥의 빌드에서만: 게임의 파일이 하나도 없어도 되는 것까지만 켜 본다. 라이브러리, 창, 그래픽 장치, 셰이더 번역, 화면에 내보내기 (GitHub 의 맥에서 돌린다)
#include "../../gpu.h"
#include "../../window.h"

#include <cstdio>
#include <filesystem>
#include <windows.h>

using namespace mc;
int wmain(int, wchar_t**) try {
    for (const wchar_t* name : {L"dev/natives/freetype.dll", L"dev/natives/OpenAL.dll", L"dev/natives/shaderc.dll"}) std::printf("%ls %s\n", name, LoadLibraryW(name) ? "ok" : "MISSING");
    Window window(std::filesystem::absolute("dev/natives"), "Probe", 640, 360);
    window.show();
    std::printf("window ok, %d x %d, scale %.1f\n", window.size().first, window.size().second, window.displayScale()), std::fflush(stdout);
    const ShaderCompiler compiler("dev/natives/shaderc.dll");
    gpu::Device device(false, Window::vulkanExtensions(), false);
    const auto gpu = device.info();
    std::printf("device ok: %s, %s, %s\n", gpu.name.c_str(), gpu.vendor.c_str(), gpu.driver.c_str()), std::fflush(stdout);
    gpu::Swapchain screen(device, window.createSurface(device.instance()));
    const auto color = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 320, 180, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    for (int i = 0; i < 240; i++) {
        window.poll();
        device.clear(*color, .2f, .6f, 1, 1);
        const auto [w, h] = window.size();
        screen.present(*color, w, h, true);
    }
    device.clear(*color, .2f, .6f, 1, 1);
    const auto seen = device.read(*color);
    const bool right = seen.size() == 320 * 180 * 4 && seen[0] == 51 && seen[1] == 153 && seen[2] == 255;
    std::printf("240 frames shown (%s), pixel %d %d %d: %s\n", screen.mode(), seen[0], seen[1], seen[2], right ? "PASS" : "FAIL");
    return right ? 0 : 1;
} catch (const std::exception& e) {
    return std::printf("FAIL: %s\n", e.what()), 1;
}
