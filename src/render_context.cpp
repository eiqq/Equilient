#include "render_context.h"

#include <algorithm>
#include <execution>

namespace mc {

RenderContext::RenderContext(gpu::Device& dev, const ShaderCompiler& c, const Resources& resources)
    : device(dev), shaders(ShaderFiles::load(resources)), compiler(c) {
    device.quadIndices(262144);  // 렌더패스 안에서는 버퍼를 못 만드니 미리 넉넉히
    device.lineIndices(16384);
    std::vector<const gpu::PipelineInfo*> infos;
    for (const auto& i : gpu::PipelineInfo::all())
        if (i.kind != "post") infos.push_back(&i);
    std::vector<gpu::PipelinePtr> made(infos.size());
    std::transform(std::execution::par, infos.begin(), infos.end(), made.begin(), [&](const gpu::PipelineInfo* i) { return build(*i); });
    for (std::size_t i = 0; i < infos.size(); i++) {
        if (!made[i]->error.empty()) problems.push_back(infos[i]->name + ": " + made[i]->error);
        pipelines[infos[i]->name] = made[i];
    }
}

gpu::PipelinePtr RenderContext::pipeline(std::string_view name) const {
    const auto it = pipelines.find(gpu::PipelineInfo::get(name.find(':') == std::string_view::npos ? "minecraft:pipeline/" + std::string(name) : std::string(name)).name);
    if (it == pipelines.end()) throw std::runtime_error("없는 파이프라인: " + std::string(name));
    return it->second;
}

void RenderContext::bindDefaults(gpu::RenderPass& pass) const {
    if (projection.buffer) pass.setUniform("Projection", projection);
    if (fog.buffer) pass.setUniform("Fog", fog);
    if (globals.buffer) pass.setUniform("Globals", globals);
    if (lighting.buffer) pass.setUniform("Lighting", lighting);
}

gpu::Slice RenderContext::uniform(const Std140& block) const {
    std::vector<std::uint8_t> padded = block.data;
    padded.resize((padded.size() + 15) / 16 * 16);  // 블록 크기는 16의 배수
    return device.transient(padded.data(), padded.size());
}

gpu::Slice RenderContext::transforms(const Mat4& modelView, const Float4& color, const Mat4& texture, const Float3& offset) const {
    return uniform(Std140().mat4(modelView).mat4(texture).vec4(color).vec3(offset));
}

}  // namespace mc
