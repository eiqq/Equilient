#pragma once
// 포스트 이펙트: assets/*/post_effect/*.json (바닐라 PostChain, PostPass)
#include "render_context.h"

namespace mc {

class PostEffects {
public:
    PostEffects(RenderContext& context, const Resources& resources);

    std::vector<std::string> problems;       // 읽거나 만들지 못한 것
    bool has(const std::string& id) const { return chains.count(fullId(id)) != 0; }
    bool mainOnly(const std::string& id) const;
    // 화면(minecraft:main)에 효과를 건다. 다른 바깥 대상을 쓰는 효과는 external 로 준다
    void apply(const std::string& id, const gpu::TexturePtr& color, const gpu::TexturePtr& depth,
               const std::map<std::string, std::pair<gpu::TexturePtr, gpu::TexturePtr>>& external = {});
    void forget(const std::string& id);      // 이번 프레임에 안 쓰면 부른다: 프레임 사이에 남는 그림(persistent)을 버린다

private:
    struct Target { int width = 0, height = 0; bool persistent = false; Float4 clear{}; };  // 크기 0 은 화면 크기
    struct Input { std::string sampler, target; bool depth = false, linear = false; gpu::TexturePtr texture; };
    struct Pass { gpu::PipelinePtr pipeline; std::vector<Input> inputs; std::string output; std::vector<std::pair<std::string, Std140>> uniforms; bool copies = false; };  // copies: 화면으로 그대로 베끼기만 한다
    struct Images { gpu::TexturePtr color, depth; };
    struct Chain { std::map<std::string, Target> targets; std::vector<Pass> passes; std::map<std::string, Images> images; std::string error; };

    RenderContext& gfx;
    std::map<std::string, Chain> chains;

    Chain load(const std::string& id, const std::string& json, const Resources& resources);
};

}  // namespace mc
