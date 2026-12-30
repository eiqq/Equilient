#pragma once
// 그리는 쪽이 함께 쓰는 것: 파이프라인, 기본 유니폼, std140 버퍼 쓰기 (바닐라 RenderSystem + DynamicGpuData)
#include "gpu.h"
#include "matrix.h"

#include <functional>
#include <initializer_list>
#include <map>

namespace mc {

class SceneLook;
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
    bool untouched(std::initializer_list<const char*> files) const;  // 팩이 이 셰이더들("core/terrain.vsh")을 하나도 바꾸지 않았나. 결과가 바닐라 셰이더에서만 같은 지름길을 쓸 때 묻는다
    gpu::PipelinePtr build(const gpu::PipelineInfo& info) { return device.createPipeline(info, shaders, compiler); }
    void derive(const std::string& name, std::string_view from, const std::function<void(gpu::PipelineInfo&)>& change);  // 있는 것을 조금 바꾼 파이프라인을 name 으로 더한다
    const ShaderCompiler& shaderCompiler() const { return compiler; }

    // RenderSystem.bindDefaultUniforms 가 묶는 것들. 비어 있으면 넘어간다
    gpu::Slice projection, fog, globals, lighting;
    SceneLook* scene = nullptr;
    bool flat = false;  // 직교 투영으로 그리는 중이다 (화면 속 3D 그림)
    void bindDefaults(gpu::RenderPass& pass) const;

    gpu::Slice uniform(const Std140& block) const;
    gpu::Slice transforms(const Mat4& modelView, const Float4& color = {1, 1, 1, 1}, const Mat4& texture = {}, const Float3& offset = {}) const;  // DynamicTransforms

private:
    const ShaderCompiler& compiler;
    const Resources& resources;
    std::map<std::string, gpu::PipelinePtr, std::less<>> pipelines;  // 긴 이름과 짧은 이름 모두
};

}  // namespace mc
