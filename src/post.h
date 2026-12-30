#pragma once
// 포스트 이펙트: assets/*/post_effect/*.json (바닐라 PostChain, PostPass)
#include "render_context.h"

#include <atomic>
#include <mutex>

namespace mc {

class PostEffects {
public:
    // 팩에 적힌 것만 읽는다. 파이프라인은 뒤에서 하나씩 만들고, 그 전에 쓰게 되면 그때 만든다. 그림(textures/effect)은 바닐라처럼 처음 쓸 때 읽는다 (ShaderManager.getOrLoadPostChain):
    // 효과가 수십 개이고 그림이 수백 MB 인 서버 팩이 있다. 모두 만들고 나서 들어가면 서버가 기다려 주지 않는다
    PostEffects(RenderContext& context, const Resources& resources);
    ~PostEffects() { warm->stop = true; }

    std::vector<std::string> problems;       // 읽지 못한 것
    bool has(const std::string& id) const { return chains.count(fullId(id)) != 0; }
    bool mainOnly(const std::string& id) const;
    // 화면(minecraft:main)에 효과를 건다. 다른 바깥 대상을 쓰는 효과는 external 로 준다. 없거나 만들 수 없는 효과면 거짓
    bool apply(const std::string& id, const gpu::TexturePtr& color, const gpu::TexturePtr& depth,
               const std::map<std::string, std::pair<gpu::TexturePtr, gpu::TexturePtr>>& external = {});
    void forget(const std::string& id);      // 이번 프레임에 안 쓰면 부른다: 프레임 사이에 남는 그림(persistent)을 버린다

private:
    struct Target { int width = 0, height = 0; bool persistent = false; Float4 clear{}; };  // 크기 0 은 화면 크기
    struct Input { std::string sampler, target, image; bool depth = false, linear = false; gpu::TexturePtr texture; };  // image: 다른 그림 대신 쓰는 팩의 그림. texture 는 그것을 올린 것
    struct Stage {  // 파이프라인 하나. 셰이더와 입력의 이름이 같은 단계끼리 함께 쓴다: 단계 764개에 다른 것은 28개뿐인 서버 팩이 있다. 뒤의 스레드와 그리는 스레드 가운데 먼저 온 쪽이 만들고, 만드는 중이면 기다린다
        gpu::PipelineInfo info;
        std::once_flag once;
        gpu::PipelinePtr made;
    };
    struct Pass { std::shared_ptr<Stage> stage; std::vector<Input> inputs; std::string output; std::vector<std::pair<std::string, Std140>> uniforms; bool copies = false; };  // copies: 화면으로 그대로 베끼기만 한다
    struct Images { gpu::TexturePtr color, depth; };
    struct Chain { std::map<std::string, Target> targets; std::vector<Pass> passes; std::map<std::string, Images> images; bool ready = false, broken = false; };

    RenderContext& gfx;
    const Resources& resources;
    std::map<std::string, Chain> chains;
    std::map<std::string, std::shared_ptr<Stage>> stages;  // [셰이더와 입력의 이름]
    std::map<std::string, gpu::TexturePtr> pictures;  // 올린 팩의 그림. 효과끼리 함께 쓴다

    Chain load(const std::string& id, const std::string& json);
    bool ready(const std::string& id, Chain& chain);  // 쓸 수 있게 마저 한다. 만들 수 없는 것이면 거짓
    const gpu::TexturePtr& picture(const std::string& file);
    static const gpu::PipelinePtr& build(Stage& s, gpu::Device& device, const ShaderFiles& files, const ShaderCompiler& compiler);
    struct Warm {  // 뒤의 스레드가 쥐는 것. 서버를 나가거나 팩을 바꿀 때 아무도 그 스레드를 기다리지 않는다: 셰이더 하나에 40초가 걸리는 서버 팩이 있다
        std::vector<std::shared_ptr<Stage>> stages;
        ShaderFiles files;
        std::atomic<bool> stop = false;
    };
    const std::shared_ptr<Warm> warm = std::make_shared<Warm>();
};

}  // namespace mc
