#include "mesh_bank.h"

#include <algorithm>

namespace mc {
namespace {

// precise: 곱셈과 덧셈을 합치지(FMA) 못하게 한다. 그래야 반올림이 CPU 와 같다. Vulkan 은 더하기와 곱하기의 반올림을 정확하게 하도록 정해 두었다
constexpr const char* kExpand = R"(#version 450
layout(local_size_x = 64) in;
layout(std430, binding = 0) readonly buffer Faces { uint faces[]; };          // 면마다 24칸: x[4] y[4] z[4] uv[8] 방향|빛남|색칸
layout(std430, binding = 1) readonly buffer Instances { uint instances[]; };  // 32칸: 행렬 12, 법선 6, 색 12, 빛, 덧씌움
layout(std430, binding = 2) readonly buffer Chunks { uvec4 chunks[]; };       // 인스턴스, 첫 면, 면 수와 정점의 칸 수, 쓸 자리
layout(std430, binding = 3) writeonly buffer Vertices { uint vertices[]; };
void main() {
    uvec4 c = chunks[gl_WorkGroupID.x];
    uint n = gl_LocalInvocationID.x;
    if (n >= (c.z & 0xFFFFu)) return;
    uint size = c.z >> 16, i = c.x * 32u, f = (c.y + n) * 24u, o = c.w + n * size * 4u;
    uint info = faces[f + 20u];
    uint emission = info >> 8 & 255u;
    int tint = int(info) >> 16;
    uint color = tint >= 0 && tint < 12 ? instances[i + 18u + uint(tint)] : 0xFFFFFFFFu;
    uint light = instances[i + 30u];
    if (emission != 0u) light = max(light >> 4 & 15u, emission) << 4 | max(light >> 20 & 15u, emission) << 20;
    float m[12];
    for (uint k = 0u; k < 12u; k++) m[k] = uintBitsToFloat(instances[i + k]);
    for (uint v = 0u; v < 4u; v++) {
        float x = uintBitsToFloat(faces[f + v]), y = uintBitsToFloat(faces[f + 4u + v]), z = uintBitsToFloat(faces[f + 8u + v]);
        for (uint r = 0u; r < 3u; r++) {
            precise float a = m[6u + r] * z;
            precise float b = a + m[9u + r];
            precise float d = m[3u + r] * y;
            precise float e = d + b;
            precise float g = m[r] * x;
            precise float p = g + e;
            vertices[o + r] = floatBitsToUint(p);
        }
        if (size != 9u) {
            vertices[o + 3u] = faces[f + 12u + v * 2u];
            vertices[o + 4u] = faces[f + 13u + v * 2u];
            if (size == 6u) vertices[o + 5u] = instances[i + 18u];
            o += size;
            continue;
        }
        vertices[o + 3u] = color;
        vertices[o + 4u] = faces[f + 12u + v * 2u];
        vertices[o + 5u] = faces[f + 13u + v * 2u];
        vertices[o + 6u] = instances[i + 31u];
        vertices[o + 7u] = light;
        vertices[o + 8u] = instances[i + 12u + (info & 255u)];
        o += 9u;
    }
}
)";
static_assert(sizeof(QuadMesh::Face) == 96);

}  // namespace

MeshBank::MeshBank(gpu::Device& d, const ShaderCompiler& compiler) : device(d), program(d.createCompute("mesh_expand", kExpand, 4, compiler)), store(d, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, sizeof(QuadMesh::Face), 1 << 17) {}

MeshBank::~MeshBank() {
    for (auto& [mesh, piece] : kept) mesh->stored = -1, store.release(piece);
}

void MeshBank::begin() {
    instances.clear(), total = 0;
    for (auto& list : chunks) list.clear();
}

int MeshBank::add(const MeshInstance& m, int vertexSize) {
    if (m.mesh->stored < 0) {
        m.mesh->stored = int(kept.size());
        kept.emplace_back(m.mesh, store.upload(m.mesh->faces.data(), std::uint32_t(m.mesh->faces.size())));
    }
    const gpu::Arena::Piece& piece = kept[std::size_t(m.mesh->stored)].second;
    const std::uint32_t index = std::uint32_t(instances.size() / 32);
    const std::size_t at = instances.size();
    instances.resize(at + 32);
    std::uint32_t* to = &instances[at];
    for (int i = 0; i < 12; i++) std::memcpy(to + i, &m.pose.m[i / 3 * 4 + i % 3], 4);
    std::copy_n(m.normals, 6, to + 12);
    for (int i = 0; i < MeshInstance::kTints; i++) to[18 + i] = (m.tints[i] & 0xFF00FF00u) | (m.tints[i] >> 16 & 255) | (m.tints[i] & 255) << 16;
    to[30] = std::uint32_t(m.light), to[31] = std::uint32_t(m.overlay);
    if (chunks.size() <= std::size_t(piece.page)) chunks.resize(std::size_t(piece.page) + 1);
    auto& list = chunks[std::size_t(piece.page)];
    const int first = total, words = vertexSize / 4;
    for (std::uint32_t done = 0; done < piece.size; done += 64) {
        const std::uint32_t n = std::min(64u, piece.size - done);
        list.push_back({index, piece.offset + done, n | std::uint32_t(words) << 16, std::uint32_t(total)});
        total += int(n) * words * 4;
    }
    return first;
}

void MeshBank::run() {
    if (!total) return;
    const VkDeviceSize need = VkDeviceSize(total) * 4;
    if (!out || out->size < need) out = device.createBuffer(need + need / 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    const gpu::Slice all = device.transient(instances.data(), instances.size() * 4);
    device.barrier();  // 앞 프레임이 같은 버퍼를 다 읽은 다음에 쓴다
    for (std::size_t page = 0; page < chunks.size(); page++)
        for (std::size_t at = 0; at < chunks[page].size(); at += 65535) {
            const auto& list = chunks[page];
            const std::size_t n = std::min<std::size_t>(65535, list.size() - at);
            device.dispatch(*program, {store.page(int(page)), all, device.transient(&list[at], n * sizeof(Chunk)), {out->handle, 0, need}}, int(n));
        }
    device.barrier();
}

}  // namespace mc
