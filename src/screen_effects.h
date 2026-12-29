#pragma once
#include "block_models.h"
#include "entity_models.h"
#include "item_stack.h"
#include "random.h"
#include <functional>

namespace mc {

class World;
class Blocks;
class BlockModels;
class Atlas;

struct ScreenEffects {
    struct Callbacks {
        std::function<const gpu::Texture*(const std::string&)> texture;
        std::function<void(const ItemStack&, ItemDisplayContext, const EntityPose&, int, int)> item;
        std::function<void(Features::Phase, Features::Kind, const RenderType&, const std::string&, const Bytes&, int)> observe;
    };
    struct Head {
        std::array<double, 3> eye{};  // 보간 전 플레이어의 눈
#if MC >= 260400
        std::array<double, 3> camera{};  // 3인칭이면 뒤로 물러난 자리다
#endif
        float width = 0.6f, scale = 1;
        bool noPhysics = false;
        int skyDarken = 0;
        Mat4 view;
        float cullFov = 70, depthFar = 768;  // max(카메라 시야각, 설정 시야각)
        std::function<bool(int, int, int)> shulkerOpen;
        int blockingState(const Blocks& blocks, float aspect, const std::function<int(int,int,int)>& blockAt) const;
    };
    struct Input {
        Float4 blockUv{0, 0, 1, 1}, fireUv{0, 0, 1, 1};
        bool block = false, eyeInWater = false, onFire = false, sleeping = false;
        bool hasPlayer = true, firstPerson = true, spectator = false, hideGui = false;
        float brightness = 1, yaw = 0, pitch = 0, partialTick = 0, aspect = 1;
        // 물·불 여부와 보간 전 회전은 플레이어에서 채운다. 여기서는 블록, 밝기, UV만 구한다.
        void extract(const Head& head, const World& world, const Blocks& blocks, const BlockModels& models, const Atlas& atlas);
    };

    ItemStack item;
    int ticks = 0;
    float offX = 0, offY = 0;
    void activate(const ItemStack& stack, LegacyRandom& random);
    void tick();
    void reset();
    // 손과 같은 투영과 깊이 버퍼, 단위 뷰 행렬. 발동 중에는 ITEMS_3D 조명을 쓴다.
    static gpu::Slice activationLight(RenderContext& gfx);
    void submit(const Input& input, Features* out, const Callbacks& cb = {}) const;
};

}  // namespace mc
