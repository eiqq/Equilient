#pragma once
// 그리는 쪽이 함께 쓰는 것: 파이프라인, 기본 유니폼, std140 버퍼 쓰기 (바닐라 RenderSystem + DynamicGpuData)
#include "gpu.h"
#include "matrix.h"

#include <unordered_map>

namespace mc {

class Std140 {
public:
    std::vector<std::uint8_t> data;

    Std140& i(int v) { return put(&v, 4, 4); }
    Std140& f(float v) { return put(&v, 4, 4); }
    Std140& vec2(float x, float y) { const float v[] = {x, y}; return put(v, 8, 8); }
    Std140& vec3(const Float3& v) { return put(v.data(), 12, 16); }
    Std140& vec4(const Float4& v) { return put(v.data(), 16, 16); }
    Std140& ivec2(int x, int y) { const int v[] = {x, y}; return put(v, 8, 8); }
    Std140& ivec3(int x, int y, int z) { const int v[] = {x, y, z}; return put(v, 12, 16); }
    Std140& mat4(const Mat4& m) { return put(m.m, 64, 16); }

private:
    Std140& put(const void* v, std::size_t size, std::size_t align) {
        data.resize((data.size() + align - 1) / align * align);
        const auto* b = static_cast<const std::uint8_t*>(v);
        data.insert(data.end(), b, b + size);
        return *this;
    }
};

class RenderContext {
public:
    RenderContext(gpu::Device& device, const ShaderCompiler& compiler, const Resources& resources);  // 파이프라인을 모두 만든다

    gpu::Device& device;
    const ShaderFiles shaders;
    std::vector<std::string> problems;  // 만들지 못한 파이프라인

    gpu::PipelinePtr pipeline(std::string_view name) const;  // "gui" 또는 "minecraft:pipeline/gui"
    gpu::PipelinePtr build(const gpu::PipelineInfo& info) { return device.createPipeline(info, shaders, compiler); }
    const ShaderCompiler& shaderCompiler() const { return compiler; }

    // RenderSystem.bindDefaultUniforms 가 묶는 것들. 비어 있으면 넘어간다
    gpu::Slice projection, fog, globals, lighting;
    bool flat = false;  // 직교 투영으로 그리는 중이다 (화면 속 3D 그림)
    void bindDefaults(gpu::RenderPass& pass) const;

    gpu::Slice uniform(const Std140& block) const;
    gpu::Slice transforms(const Mat4& modelView, const Float4& color = {1, 1, 1, 1}, const Mat4& texture = {}, const Float3& offset = {}) const;  // DynamicTransforms

private:
    const ShaderCompiler& compiler;
    std::unordered_map<std::string, gpu::PipelinePtr> pipelines;
};

}  // namespace mc
