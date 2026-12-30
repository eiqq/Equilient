#include "render_context.h"

#include "log.h"

#include <algorithm>
#include <execution>
#include <mutex>
#include <random>

namespace mc {

// NVIDIA 610.74: 드라이버가 셰이더 컴파일러를 처음 깨울 때 스레드 여럿이 겹치면 그 안에서 죽는다 (400번에 11번. dev/기록/진행_20261230.md).
// 드라이버의 캐시에 있는 것을 만들어서는 깨지 않으므로, 전에 없던 셰이더를 먼저 혼자 만든다.
// 이것이 없으면 켤 때는 멀쩡하다가 기본 셰이더를 바꾸거나 화면 효과를 넣은 서버 팩을 읽는 순간에 게임이 꺼진다
static void wakeCompiler(gpu::Device& device, const ShaderCompiler& compiler) {
    static std::once_flag once;
    std::call_once(once, [&] {
        std::random_device dice;
        ShaderFiles files;
        files.sources[int(Stage::Vertex)]["wake"] = "#version 330\nvoid main() { gl_Position = vec4(0.0); }\n";
        files.sources[int(Stage::Fragment)]["wake"] = "#version 330\n#extension GL_ARB_separate_shader_objects : require\nlayout(location = 0) out vec4 color;\nvoid main() { color = vec4(" +
            std::to_string(dice()) + ".0, " + std::to_string(dice()) + ".0, 0.0, 1.0); }\n";
        gpu::PipelineInfo info = gpu::PipelineInfo::get("minecraft:post_template");
        info.name = info.vertexShader = info.fragmentShader = "wake", info.uniforms.clear();
        if (const auto made = device.createPipeline(info, files, compiler); !made->error.empty()) logWarn("%s", made->error.c_str());
    });
}

RenderContext::RenderContext(gpu::Device& dev, const ShaderCompiler& c, const Resources& r)
    : device(dev), shaders(ShaderFiles::load(r)), compiler(c), resources(r) {
    device.quadIndices(262144);  // 렌더패스 안에서는 버퍼를 못 만드니 미리 넉넉히
    device.lineIndices(16384);
    std::vector<const gpu::PipelineInfo*> infos;
    for (const auto& i : gpu::PipelineInfo::all())
        if (i.kind != "post") infos.push_back(&i);
    std::vector<gpu::PipelinePtr> made(infos.size());
    wakeCompiler(device, compiler);
    std::mutex lock;
    std::exception_ptr failed;
    std::transform(std::execution::par, infos.begin(), infos.end(), made.begin(), [&](const gpu::PipelineInfo* i) -> gpu::PipelinePtr {
        try { return build(*i); } catch (...) {  // 메모리가 모자란 때. 여기서 밖으로 나가면 게임이 꺼진다 (std::execution::par)
            const std::lock_guard guard(lock);
            return failed = std::current_exception(), nullptr;
        }
    });
    if (failed) std::rethrow_exception(failed);
    for (std::size_t i = 0; i < infos.size(); i++) {
        if (!made[i]->error.empty()) problems.push_back(infos[i]->name + ": " + made[i]->error);
        const std::string& name = infos[i]->name;
        pipelines[name] = made[i];
        if (const std::string prefix = "minecraft:pipeline/"; name.compare(0, prefix.size(), prefix) == 0) pipelines[name.substr(prefix.size())] = made[i];
    }
}

void RenderContext::derive(const std::string& name, std::string_view from, const std::function<void(gpu::PipelineInfo&)>& change) {
    if (pipelines.count(name)) return;  // 장면은 새로 만들어도 이것은 팩이 바뀔 때만
    gpu::PipelineInfo info = gpu::PipelineInfo::get(from);
    change(info);
    pipelines[name] = build(info);
}

bool RenderContext::untouched(std::initializer_list<const char*> files) const {
    return std::all_of(files.begin(), files.end(), [&](const char* f) {
        std::size_t own = 0;  // 하나뿐이어도 게임에 든 것이어야 한다: 아래의 것을 가리고(filter) 자기 것을 넣은 팩도 하나로 보인다
        return resources.readStack("minecraft:shaders/" + std::string(f), &own).size() == 1 && own == 1;
    });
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
