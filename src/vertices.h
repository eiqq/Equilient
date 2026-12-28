#pragma once
// 정점을 바이트로 이어 붙이기
#include "render_context.h"

#include <cstring>

namespace mc {

struct Vertices {
    std::vector<std::uint8_t> data;
    Vertices& at(float x, float y, float z) { const float v[] = {x, y, z}; return raw(v, 12); }
    Vertices& at(const Float3& p) { return at(p[0], p[1], p[2]); }
    Vertices& uv(float u, float v) { const float t[] = {u, v}; return raw(t, 8); }
    Vertices& color(std::uint32_t argb) { const std::uint8_t c[] = {std::uint8_t(argb >> 16), std::uint8_t(argb >> 8), std::uint8_t(argb), std::uint8_t(argb >> 24)}; return raw(c, 4); }
    Vertices& light(int packed) { return raw(&packed, 4); }  // 아래 16비트 블록빛, 위 16비트 하늘빛
    Vertices& raw(const void* p, std::size_t n) {
        const auto* b = static_cast<const std::uint8_t*>(p);
        data.insert(data.end(), b, b + n);
        return *this;
    }
    gpu::Slice transient(gpu::Device& device) const { return device.transient(data.data(), data.size(), 16); }
    gpu::BufferPtr store(gpu::Device& device) const {
        auto b = device.createBuffer(data.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        device.upload(*b, 0, data.data(), data.size());
        return b;
    }
};

}  // namespace mc
