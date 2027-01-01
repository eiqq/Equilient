#include "skin_image.h"

#include <algorithm>
#include <stdexcept>

namespace mc {

Image modernSkin(Image in) {  // SkinTextureDownloader.processLegacySkin
    if (in.width != 64 || (in.height != 32 && in.height != 64)) throw std::runtime_error("스킨의 크기가 이상함");
    const bool legacy = in.height == 32;
    in.rgba.resize(64 * 64 * 4);
    in.height = 64;
    auto pixel = [&](int x, int y) { return &in.rgba[std::size_t(y * 64 + x) * 4]; };
    if (legacy) {  // 왼팔과 왼다리를 오른쪽을 뒤집어 만든다
        const int parts[][6] = {{4, 16, 16, 32, 4, 4}, {8, 16, 16, 32, 4, 4}, {0, 20, 24, 32, 4, 12}, {4, 20, 16, 32, 4, 12}, {8, 20, 8, 32, 4, 12}, {12, 20, 16, 32, 4, 12},
                                {44, 16, -8, 32, 4, 4}, {48, 16, -8, 32, 4, 4}, {40, 20, 0, 32, 4, 12}, {44, 20, -8, 32, 4, 12}, {48, 20, -16, 32, 4, 12}, {52, 20, -8, 32, 4, 12}};
        for (const auto& [x, y, dx, dy, w, h] : parts)
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++) std::copy_n(pixel(x + i, y + j), 4, pixel(x + dx + w - 1 - i, y + dy + j));
    }
    auto opaque = [&](int x0, int y0, int x1, int y1) {
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) pixel(x, y)[3] = 255;
    };
    opaque(0, 0, 32, 16);
    if (legacy) {  // 모자 자리가 통째로 불투명하면 안 쓴 것으로 본다
        bool solid = true;
        for (int y = 0; y < 32; y++)
            for (int x = 32; x < 64; x++) solid = solid && pixel(x, y)[3] >= 128;
        for (int y = 0; solid && y < 32; y++)
            for (int x = 32; x < 64; x++) pixel(x, y)[3] = 0;
    }
    opaque(0, 16, 64, 32);
    opaque(16, 48, 48, 64);
    return in;
}

}  // namespace mc
