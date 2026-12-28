// 아틀라스가 좁은 한계에도 들어가는가. 팩마다 한계를 낮춰 가며 만들어, 실패하지 않는지, 겹치거나 밖으로 나간 그림이 없는지 본다
//   verify_atlas_fit packs.txt
#include "../atlas.h"
#include "../pack.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

using namespace mc;

int main(int argc, char** argv) try {
    int bad = 0;
    for (const auto& [name, resources] : loadPackList(argc > 1 ? argv[1] : "dev/packs.txt")) {
        for (const int bit : {0, 3})
            for (const int side : {32759, 16384, 8192, 4096, 2048})  // 32759: NVIDIA 의 Vulkan. 2의 거듭제곱으로는 16384. Vulkan 은 적어도 4096 을 보장한다
                for (const char* id : {"minecraft:blocks", "minecraft:items", "minecraft:gui"}) {
                    AtlasLimits limits;
                    limits.side = std::min(side, 16384), limits.widest = side, limits.bytes = 4292870144;
                    const auto begun = std::chrono::steady_clock::now();
                    try {
                        const Atlas a(resources, id, 4, bit, limits);
                        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begun).count();
                        std::vector<std::uint8_t> used(std::size_t(a.width) * std::size_t(a.height) / 4, 0);  // 2x2 칸마다
                        int wrong = 0;
                        std::int64_t area = 0;
                        for (const Sprite& s : a.sprites()) {
                            const int w = s.width + a.padding * 2, h = s.height + a.padding * 2;
                            if (s.x < 0 || s.y < 0 || s.x + w > a.width || s.y + h > a.height || s.x % (1 << a.mipLevel) || s.y % (1 << a.mipLevel)) wrong++;
                            area += std::int64_t(w) * h;
                            for (int y = s.y / 2; y < (s.y + h) / 2; y++)
                                for (int x = s.x / 2; x < (s.x + w) / 2; x++) {
                                    auto& u = used[std::size_t(y) * std::size_t(a.width / 2) + std::size_t(x)];
                                    wrong += u, u = 1;
                                }
                        }
                        if (a.width > side || a.height > side) wrong++;
                        bad += wrong != 0;
                        if (!a.squeezed.empty() || wrong) std::printf("%s %s 비등방성 %d 한계 %d: %dx%d 그림 %zu개 찬 비율 %.0f%% · %s · %.0f ms%s\n", name.c_str(), id, bit, side, a.width, a.height, a.sprites().size(), 100.0 * double(area) / a.width / a.height, a.squeezed.empty() ? "바닐라 그대로" : a.squeezed.c_str(), ms, wrong ? " · 겹치거나 벗어남!" : "");
                    } catch (const std::exception& e) {
                        std::printf("%s %s 비등방성 %d 한계 %d: 실패 %s\n", name.c_str(), id, bit, side, e.what()), bad++;
                    }
                    std::fflush(stdout);
                }
    }
    std::printf("%s, 잘못 %d개\n", bad ? "실패" : "통과", bad);
    return bad != 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 1;
}
