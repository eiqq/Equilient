#pragma once
// 그래픽 카드에 올린 그림: PNG 하나짜리(SimpleTexture)와 아틀라스(TextureAtlas, 움직이는 그림 포함)
#include "atlas.h"
#include "render_context.h"

namespace mc {

struct LoadedTexture {
    gpu::TexturePtr texture;
    gpu::SamplerInfo sampler;  // .mcmeta 의 texture { blur, clamp }
    bool dynamic = false;
};

class Textures {
public:
    Textures(gpu::Device& device, const Resources& resources) : device(device), resources(resources) {}
    const LoadedTexture& get(const std::string& id);  // "minecraft:textures/entity/cow/cow.png". 없으면 자주·검정 바둑판. 렌더패스 밖에서
    const LoadedTexture& add(const std::string& id, const Image& image, const gpu::SamplerInfo& sampler = {}, bool dynamic = true);
    void lend(const std::string& id, gpu::TexturePtr texture);  // 다른 곳에서 그린 그림을 이 이름으로 쓰게 한다. 비면 놓는다
    const auto& loaded() const { return all; }
    // 색판을 갈아 끼운 그림 (PalettedTextureManager): 갑옷 장식. 돌려주는 것은 get 에 넣을 이름이다. 바닐라는 한 장에 모으지만 우리는 하나씩 둔다
    std::string paletted(const std::string& base, const std::string& palette);

private:
    gpu::Device& device;
    const Resources& resources;
    std::unordered_map<std::string, LoadedTexture> all;
};

class AtlasTexture {
public:
    AtlasTexture(RenderContext& context, Atlas atlas);
    Atlas atlas;
    const gpu::Texture& texture() const { return *image; }
    const gpu::TexturePtr& pointer() const { return image; }
    void tick();  // 렌더패스 밖에서 틱마다: 움직이는 그림을 넘긴다

private:
    struct Animated {
        const Sprite* sprite;
        std::map<int, gpu::TexturePtr> frames;
        std::vector<gpu::Slice> uniforms;  // 밉 단계별
        int frame = 0, subFrame = 0;
        bool dirty = true;
    };
    RenderContext& gfx;
    gpu::TexturePtr image;
    std::vector<gpu::TexturePtr> mips;
    gpu::BufferPtr uniforms;
    std::vector<Animated> animated;
    void draw();
};

// 바닐라의 아틀라스 전부 (AtlasManager)
class Atlases {
public:
    Atlases(RenderContext& context, const Resources& resources, int mipmapLevels, int anisotropyBit);
    static AtlasLimits limits(const gpu::Device& device);
    const AtlasTexture& at(std::string_view id) const { return *all.find(id)->second; }  // "minecraft:blocks". kAtlasIds 에 있는 것만
    const AtlasTexture* find(std::string_view id) const;                                 // 없으면 nullptr
    const AtlasTexture* byTexture(std::string_view path) const;                          // "minecraft:textures/atlas/blocks.png". 아틀라스가 아니면 nullptr
    void tick();
    void dropPixels();  // 모델까지 다 구운 다음에: 메모리에 남은 원본 그림을 버린다

private:
    std::map<std::string, std::unique_ptr<AtlasTexture>, std::less<>> all;
};

}  // namespace mc
