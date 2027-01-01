#pragma once
// 내 눈으로 보는 것: 걸음과 피격의 흔들림, 손에 든 것, 화면을 덮는 물과 불 (GameRenderer.bobView·bobHurt, FirstPersonHandsAndItemsRenderer, ScreenEffectRenderer)
#include "hands.h"
#include "interaction.h"
#include "maps.h"
#include "model_drawer.h"

namespace mc {

class FirstPerson {
public:
    struct Assets {
        const Game& game;
        const Options& options;
        const Interaction& play;
        ModelDrawer& drawer;
        const ItemModels& itemModels;
        const BlockModels& blockModels;
        const Atlases& atlases;
    };
    explicit FirstPerson(Assets assets);
    void bind(Maps& maps) { maps.bind(callbacks); }  // 손에 든 지도

    void tick();  // Interaction::tick 다음에
    void event(const InteractionEvent& e);
    void protect(std::int64_t seed);
    bool activating() const { return effects.ticks > 0 && !hidden; }
    const FirstPersonHands& held() const { return hands; }

    // seen: 눈을 빌린 몸(대개 나)의 움직임. 걸은 거리와 흔들림, 맞은 것
    FirstPersonView view(const EntityView* seen, float partial, float depthFar, bool fluid) const;
    // 외곽선을 합성하기 전. keepDepth: 포스트 이펙트가 깊이를 읽을 수 있다
    void draw(RenderContext& gfx, const Camera& camera, const FirstPersonView& view, const ItemContext& level, int skyDarken, float partial, const gpu::Texture& color, const gpu::Texture& depth,
              const gpu::Texture& lightmap, const gpu::Texture& overlay, bool keepDepth, bool firstPerson);

    bool hidden = false;  // F1
    bool noHands = false;  // 애드온이 손만 감췄다 (ViewTweaks). 눈앞의 불과 물은 그대로다
    void crosshair(int scale) { hud.crosshairScale = scale; }

private:
    Assets a;
    const Atlas& blocks;
    FirstPersonHands hands;
    int lastSwing = 0, life = -1;
    ScreenEffects effects;
    Hud3d hud;
    Hud3d::Callbacks callbacks;
};

}  // namespace mc
