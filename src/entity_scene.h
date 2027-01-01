#pragma once
// 월드의 엔티티를 골라 그리기 모음에 넣는다 (LevelExtractor.extractVisibleEntities, EntityRenderDispatcher). 모양은 entity_render.h
#include "game.h"
#include "gizmos.h"
#include "maps.h"
#include "model_drawer.h"
#include "options.h"
#include "terrain.h"
#include "third_person.h"

namespace mc {

class SceneLook;

// 이름표에 뜰 이름 (EntityRenderer.getNameTag). 없으면 이름표도 없다. player: 플레이어면 그 이름. always: 애드온이 늘 보이게 했다
std::optional<Component> nameOf(const Entity& e, const Blocks& blocks, const std::string* player, bool always = false);

class EntityScene {
public:
    struct Assets {
        const Game& game;
        const Options& options;
        ModelDrawer& drawer;
        const ItemModels& itemModels;
        const BlockModels& blockModels;
        Textures& textures;
        Font& font;
        const Language& language;
    };
    explicit EntityScene(Assets assets);
    void bind(Maps& m) { m.bind(callbacks), maps = &m; }  // 액자 속 지도
    float lineWidth = 2.5f, fov = 70, aspect = 16.0f / 9;  // 낚싯줄이 본다. 프레임마다 채운다

    void tick();  // Game::tick 다음에
    // 직접 놀 때: 내 몸은 서버를 기다리지 않고 이것들로 만든다
    ThirdPerson* eyes = nullptr;
    const SceneLook* look = nullptr;
    const Interaction* play = nullptr;
    Gizmos* gizmos = nullptr;  // F3+B
    int pickId = -1;          // 블록 테두리와 같은 광선을 쓴다
    bool hideHud = false;  // F1. 이름표도 사라진다
    int drawn = 0;         // 지난번에 그린 엔티티 수
    const EntityCallbacks& looks() const { return callbacks; }  // submit 다음에: 이번 프레임의 그림자 설정이 들어 있다
    const EntityView* viewOf(int id) const { const auto it = views.find(id); return it == views.end() ? nullptr : &it->second.view; }
    // 렌더패스 밖에서. level 은 월드만 채운 것(시계와 나침반 모델이 본다), skyDarken 은 그림자가 본다
    void submit(Features& out, const Camera& camera, const Sight::Timing::Result& time, const Terrain& terrain, const ItemContext& level, int skyDarken);

private:
    struct Tag {
        StyledText text;
        int width = 0;
        struct Ready { bool made = false, through = false; int offset = 0; std::uint32_t plate = 0, faint = 0; PreparedText front, back; };
        mutable Ready ready;  // 늘어놓은 글. 이름과 바탕이 그대로인 동안 또 쓴다
    };
    Assets a;
    BlockEntityCallbacks callbacks;
    struct Shown {
        EntityView view;
        std::uint64_t life = 0;  // 어느 몸의 것인가 (Entity::life)
        bool hideHud = false, picked = false, highlighted = false;
        // 스킨, 이름표, 팀: 아래 다섯 가운데 하나라도 바뀌었을 때만 다시 만든다
        int data = -1, board = -1, players = -1, skins = -1;
        int petAge = -1;                              // 제 팀이 없는 길들인 짐승: 팀을 마지막으로 본 나이. 주인이 오고 간다
        const Scoreboard::Team* petTeam = nullptr;
        std::uint64_t look = 0;  // 그리고 애드온이 정한 모습 (EntityLook::stamp)
        Tag name, below;
        std::optional<int> teamColor;
        bool friend_ = false;  // 우리 팀이고 투명한 동료가 보인다
        // 자리(ItemDisplayContext)마다 고른 아이템 모델. 바깥 사정을 안 보는 것은 장비가 바뀔 때까지 그대로 쓴다
        struct Held { const ItemStack* of = nullptr; int data = -1, looks = -1; bool fixed = false; ItemRender item; };
        std::array<Held, 10> held;
    };
    std::unordered_map<int, Shown> views;  // 엔티티 번호
    // 지금 넣는 중인 것
    Features* out = nullptr;
    const Entity* current = nullptr;
    ItemContext holder;
    Shown* dressed = nullptr;
    int skyDarken = 0;
    bool ghost = false;  // 내 몸이 관전자다 (Game::ghost)
    std::uint32_t faintText = 0;
    const Maps* maps = nullptr;

    bool visible(const Entity& e, const Double3& at, const Camera& camera, const Terrain& terrain, float partial, double scale, double grow) const;  // grow: 애드온이 키운 만큼
    int lightAt(const Entity& e, const Double3& at) const;
    bool frozen(const Entity& e) const;  // 서버가 멈춘 시간에 묶였다 (TickRateManager.isEntityFrozen)
    void dress(Shown& s, const Entity& e, const EntityLook* style);
    void drawItem(const ItemStack& stack, ItemDisplayContext where, const EntityPose& pose, int light, int overlay);
    void drawTag(const Tag& tag, const EntityPose& pose, int light, bool through, int offset);
    EntityShadowBlock shadowUnder(int x, int y, int z) const;
    Tag tagOf(const Component& c) const;
};

}  // namespace mc
