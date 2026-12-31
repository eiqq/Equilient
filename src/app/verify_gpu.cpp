// 검사: 바닐라 파이프라인 전부가 바닐라와 팩의 셰이더로 만들어지는가, 그리고 실제로 그려지는가.
// 사용: verify_gpu packs.txt shaderc.dll [그림.png]     (Vulkan 검증 레이어를 켜고 돌린다. 지적이 하나라도 있으면 실패)
#include "../gpu.h"
#include "../image.h"

#include <cstdio>
#include <execution>
#include <string>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

using namespace mc;

static bool drawTest(gpu::Device& device, const ShaderFiles& files, const ShaderCompiler& compiler, const wchar_t* png) {
    const auto target = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 256, 256, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    const auto pipeline = device.createPipeline(gpu::PipelineInfo::get("minecraft:pipeline/gui"), files, compiler);
    struct Vertex { float x, y, z; std::uint8_t r, g, b, a; };
    // 화면 왼쪽 위 사분면만 빨강 (바닐라 좌표: y 가 위로 갈수록 큼, 그림의 첫 줄은 화면 맨 아래)
    const Vertex quad[] = {{-1, 1, 0, 255, 0, 0, 255}, {-1, 0, 0, 255, 0, 0, 255}, {0, 0, 0, 255, 0, 0, 255}, {0, 1, 0, 255, 0, 0, 255}};
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    struct { float modelView[16], texture[16], color[4], offset[4]; } transforms{};
    std::copy(identity, identity + 16, transforms.modelView);
    std::copy(identity, identity + 16, transforms.texture);
    std::fill(transforms.color, transforms.color + 4, 1.0f);
    {
        const gpu::Slice vertices = device.transient(quad, sizeof quad, 16), projection = device.transient(identity, sizeof identity),
                         dynamic = device.transient(&transforms, sizeof transforms), indices = device.quadIndices(1);
        gpu::RenderPass pass(device, {{target.get(), {{0, 0, 1, 1}}}});
        pass.setPipeline(pipeline);
        pass.setUniform("Projection", projection);
        pass.setUniform("DynamicTransforms", dynamic);
        pass.setVertexBuffer(0, vertices);
        pass.setIndexBuffer(indices);
        pass.drawIndexed(6);
    }
    Image image{256, 256, device.read(*target)};
    image.flipVertically();  // 이제 첫 줄이 화면 맨 위
    if (png) image.save(png);
    auto is = [&](int x, int y, int r, int g, int b) {
        const std::uint8_t* p = &image.rgba[std::size_t(y * 256 + x) * 4];
        return p[0] == r && p[1] == g && p[2] == b;
    };
    return is(64, 64, 255, 0, 0) && is(192, 64, 0, 0, 255) && is(64, 192, 0, 0, 255) && is(192, 192, 0, 0, 255);
}

// 순위를 어떻게 주어도 그림은 같다. 순위가 듣는지는 카드가 넘칠 때만 보인다 (dev/tools/speed/big_atlas.py)
static bool keepTest(gpu::Device& device) {
    const auto m = device.memory();
    std::printf("그래픽 메모리: %lld / %lld MB\n", (long long)(m.used >> 20), (long long)(m.budget >> 20));
    std::vector<gpu::TexturePtr> made;
    std::vector<std::vector<std::uint8_t>> want;
    for (const gpu::Keep keep : {gpu::Keep::Auto, gpu::Keep::First, gpu::Keep::Normal, gpu::Keep::Last})
        for (const int side : {1, 16, 300, 1600})
            for (const VkImageUsageFlags usage : {VkImageUsageFlags(0), VkImageUsageFlags(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)}) {
                std::vector<std::uint8_t> pixels(std::size_t(side) * side * 4);
                for (std::size_t i = 0; i < pixels.size(); i++) pixels[i] = std::uint8_t(i * 7 + made.size() * 31);
                made.push_back(device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, side, side, usage, 1, 1, keep));
                device.upload(*made.back(), pixels.data(), side, side);
                want.push_back(std::move(pixels));
            }
    std::printf("  만든 뒤: %lld MB\n", (long long)(device.memory().used >> 20));  // 확장이 없는 카드에서는 0 이다
    bool ok = true;
    for (std::size_t i = 0; i < made.size(); i++) ok = ok && device.read(*made[i]) == want[i];
    made.clear(), device.trim();
    return ok;
}

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 3) return std::puts("사용: verify_gpu packs.txt shaderc.dll [그림.png]"), 2;
    gpu::Device device(true);
    std::printf("그래픽 카드: %s\n", device.name().c_str());
    const ShaderCompiler compiler(argv[2]);

    bool ok = keepTest(device);
    std::printf("순위를 준 그림: %s\n", ok ? "맞음" : "틀림");
    bool first = true;
    for (const NamedResources& pack : loadPackList(argv[1])) {
        const ShaderFiles files = ShaderFiles::load(pack.resources);
        std::vector<gpu::PipelineInfo> infos;
        for (const auto& i : gpu::PipelineInfo::all())
            if (i.kind != "post") infos.push_back(i);  // post 는 포스트 이펙트용 견본이라 셰이더가 없다
        std::vector<gpu::PipelinePtr> made(infos.size());
        std::transform(std::execution::par, infos.begin(), infos.end(), made.begin(),
                       [&](const gpu::PipelineInfo& i) { return device.createPipeline(i, files, compiler); });
        int bad = 0;
        for (std::size_t i = 0; i < infos.size(); i++)
            if (!made[i]->error.empty() && bad++ < 3) std::printf("  못 만듦 %s: %s\n", infos[i].name.c_str(), made[i]->error.c_str());
        std::printf("%-14s 파이프라인 %zu개 중 %zu개 만듦\n", pack.name.c_str(), infos.size(), infos.size() - std::size_t(bad));
        ok = ok && bad == 0;
        if (first) {
            const bool drawn = drawTest(device, files, compiler, argc > 3 ? argv[3] : nullptr);
            std::printf("그리기 시험: %s\n", drawn ? "맞음" : "틀림");
            ok = ok && drawn;
            first = false;
        }
    }
    device.waitIdle();
    ok = ok && device.validationMessages() == 0 && !first;
    std::printf("%s: Vulkan 검증 지적 %d개\n", ok ? "통과" : "실패", device.validationMessages());
    return ok ? 0 : 1;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
