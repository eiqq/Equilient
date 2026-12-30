#pragma once
#include "entity_render.h"
#include "interaction.h"
#include "physics.h"

namespace mc {

enum class CameraType { FirstPerson, Back, Front };

class ThirdPerson {
public:
    CameraType type = CameraType::FirstPerson;
    void cycle() { type = CameraType((int(type) + 1) % 3); }
    bool firstPerson(const Game& game) const { return type == CameraType::FirstPerson && !game.tweaks.detached(); }
    // Game::tick 직전, 물리 자세가 바뀌기 전의 눈높이를 한 번만 읽는다.
    void tick(const Game& game, const PlayerPhysics* physics = nullptr);
    Camera setup(const Game& game, float partial) const;
    static void move(Camera& camera, float forward, float up, float right);
    static float getMaxZoom(const Game& game, const Camera& camera, float distance, bool descending = false, float corner = .1f);
    float corner = .1f;  // 벽에 닿는지 볼 때 카메라의 둘레를 이만큼 벌린다. 26.4 부터는 화면 모서리까지의 거리라 시야각이 넓으면 커진다 (render 가 정한다)

    // EntityScene::submit의 카메라 제외 조건을 대신한다. 나의 거리 판정도 여기서 한다.
    bool shouldRender(const Game& game, const Entity& e, const Camera& camera, double viewScale = 1) const;
    void moved(const PlayerPhysics& physics);  // PlayerControl::moved 안에서
    // 내 EntityView에만 mc::tick(view, e) 대신 부른다. 장비는 보일 때만 반영한다.
    void tickBody(EntityView& view, const Game& game, const Interaction& play);
    // dress 다음, renderEntity 직전에 카메라와 내 모습을 갱신한다.
    void frame(EntityView& view, const Game& game, const Interaction& play, const Camera& camera, float partial, int modelParts = -1, bool hideHud = false);

private:
    float eye = 0, oldEye = 0;
    struct Body {
        int pose = -1;
        bool crouching = false, swimming = false, sprinting = false, fallFlying = false, autoSpinAttack = false, inWater = false;
    } body;
    int sourceLooks = -1, bodyLooks = 0, dressedTick = -1;
    EntitySize size{};
};

// EntityScene::submit에서 if (e.display) 바로 앞부터 renderEntity까지 발광하는 물체 하나에만 둔다.
//   std::optional<ModelGlow> glow;
//   if (auto c = ModelGlow::color(e, a.game.scoreboard)) glow.emplace(a.drawer.callbacks, features, c);
// ModelDrawer::item에서 flatItems의 if (fresh) 블록 직후
//   if (auto g = ModelGlow::active(callbacks)) g->item(p.pose, *l.model, flat->second.texture, flat->second.solid, flat->second.clear);
// ModelDrawer::faces 마지막 줄
//   if (auto g = ModelGlow::active(callbacks)) g->block(type, m);
class ModelGlow {
public:
    static std::uint32_t color(const Entity& e, const Scoreboard& board);
    ModelGlow(EntityCallbacks& callbacks, Features& features, std::uint32_t argb);
    ModelGlow(const ModelGlow&) = delete;
    ModelGlow& operator=(const ModelGlow&) = delete;
    ~ModelGlow();
    static const ModelGlow* active(const EntityCallbacks& callbacks) {
        if (!callbacks.observe) return nullptr;
        const auto* hook = callbacks.observe.target<Hook>();
        return hook ? hook->scope : nullptr;
    }
    void item(const Mat4& pose, const ItemGeometry& model, const gpu::Texture* atlas, const QuadMesh& solid, const QuadMesh& clear) const;
    void block(const RenderType& type, const MeshInstance& instance) const;

private:
    struct Hook {
        const ModelGlow* scope;
        void operator()(Features::Phase, Features::Kind, const RenderType&, const std::string&, const Bytes&, int) const;
    };
    EntityCallbacks& cb;
    Features& out;
    std::uint32_t edge;
    decltype(EntityCallbacks::observe) saved;
};

}  // namespace mc
