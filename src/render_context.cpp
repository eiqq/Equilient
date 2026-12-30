#include "render_context.h"

#include <algorithm>
#include <execution>

namespace mc {

RenderContext::RenderContext(gpu::Device& dev, const ShaderCompiler& c, const Resources& r)
    : device(dev), shaders(ShaderFiles::load(r)), compiler(c), resources(r) {
    device.quadIndices(262144);  // 렌더패스 안에서는 버퍼를 못 만드니 미리 넉넉히
    device.lineIndices(16384);
    std::vector<const gpu::PipelineInfo*> infos;
    for (const auto& i : gpu::PipelineInfo::all())
        if (i.kind != "post") infos.push_back(&i);
    std::vector<gpu::PipelinePtr> made(infos.size());
    // 드라이버가 컴파일러를 처음 준비할 때 여러 스레드가 한꺼번에 들어가면 그 안에서 죽기도 한다 (NVIDIA 610.74, 캐시가 비었을 때 백 번에 한 번). 하나는 먼저 혼자 만든다
    made[0] = build(*infos[0]);
    std::transform(std::execution::par, infos.begin() + 1, infos.end(), made.begin() + 1, [&](const gpu::PipelineInfo* i) { return build(*i); });
    for (std::size_t i = 0; i < infos.size(); i++) {
        if (!made[i]->error.empty()) problems.push_back(infos[i]->name + ": " + made[i]->error);
        const std::string& name = infos[i]->name;
        pipelines[name] = made[i];
        if (const std::string prefix = "minecraft:pipeline/"; name.compare(0, prefix.size(), prefix) == 0) pipelines[name.substr(prefix.size())] = made[i];
    }
}

void RenderContext::derive(const std::string& name, std::string_view from, const std::function<void(gpu::PipelineInfo&)>& change) {
    gpu::PipelineInfo info = gpu::PipelineInfo::get(from);
    change(info);
    pipelines[name] = build(info);
}

bool RenderContext::untouched(std::initializer_list<const char*> files) const {
    return std::all_of(files.begin(), files.end(), [&](const char* f) { return resources.readStack("minecraft:shaders/" + std::string(f)).size() == 1; });
}

gpu::PipelinePtr RenderContext::pipeline(std::string_view name) const {
    if (const auto it = pipelines.find(name); it != pipelines.end()) return it->second;
    const auto it = pipelines.find(gpu::PipelineInfo::get(name.find(':') == std::string_view::npos ? "minecraft:pipeline/" + std::string(name) : std::string(name)).name);  // 필드와 등록할 때의 이름이 다른 둘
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
