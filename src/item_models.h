#pragma once
// 아이템 모델 정의(items/*.json)를 읽어, 아이템 한 칸을 어떤 면들로 그릴지 정한다 (바닐라 ItemModelResolver, ItemStackRenderState)
#include "block_models.h"
#include "item_stack.h"
#include "registries.h"

namespace mc {

class KeyBinds;

enum class FoilType { None, Standard, Special };  // 마법 부여 반짝임. Special 은 나침반과 시계 (무늬가 화면에 맞춰 흐른다)

// 아이템 모델의 조건이 보는 바깥 사정. 그대로 두면 바닐라에서 level 과 owner 가 null 일 때와 같다
struct ItemContext {
    struct Place {
        std::string dimension;  // "minecraft:overworld"
        int x = 0, y = 0, z = 0;
    };
    // 월드
    bool level = false;
    std::string dimension;
    std::int64_t gameTime = 0;
    float sunAngle = 0;               // 환경 속성 visual/sun_angle (도, 든 자리에서)
    int moonPhase = 0;                // 환경 속성 visual/moon_phase 의 번호 0~7
    std::optional<Place> spawn;       // 월드 스폰 (보통 나침반)
    // 아이템을 든 것 (ItemOwner: 엔티티, 액자, 선반 등)
    bool owner = false;
    double x = 0, y = 0, z = 0;
    float yaw = 0;                    // getVisualRotationYInDegrees
    // 든 것이 살아 있는 엔티티일 때
    bool living = false;
    std::string entityType;           // "minecraft:zombie"
    bool leftHanded = false;          // 주로 쓰는 손이 왼손
    std::optional<int> teamColor;     // 팀 색 RGB
    bool usingItem = false;           // 지금 쓰고 있는 것이 바로 이 아이템 (getUseItem() == 이 칸)
    int useTicksRemaining = 0;        // getUseItemRemainingTicks. 이 아이템이 아니어도 채운다 (crossbow/pull 이 본다)
    int useDuration = 0;              // 이 아이템의 getUseDuration
    int crossbowChargeDuration = 25;  // CrossbowItem.getChargeDuration (빠른 장전 반영)
    // 든 것이 플레이어일 때
    bool player = false, localPlayer = false;
    std::optional<Place> lastDeath;      // 만회 나침반
    float cooldown = 0;                  // getCooldownPercent(이 아이템, 0)
    bool fishing = false;                // 낚싯찌를 던졌고, 그 낚싯대가 이 칸이다
    bool selected = false, carried = false;  // 내 핫바에서 고른 칸, 마우스가 든 것
    bool viewEntity = false;             // 카메라가 붙은 엔티티가 든 것
    bool tickRateNormal = true;          // /tick freeze, step 이 아님
    // 입력
    bool shiftDown = false;
    std::function<bool(const std::string&)> keyDown;  // "key.attack" 등이 눌렸는가
    int bundleSelected = -1;  // 이 꾸러미에서 휠로 고른 칸. 클라이언트만 아는 값이라 구성요소에 없다
    int seed = 0;             // updateForTopItem 의 seed. 살아 있는 엔티티는 id + display 번호, 그 밖의 엔티티는 id, 화면에서는 칸 번호
};

struct SpecialModel {
    std::string type;  // "minecraft:chest"
    Json data;         // 그 모델의 json (texture, openness, kind, color ...). 바닐라 코덱이 받는 모양인지 검사해 두었다. 없는 칸은 기본값
};

struct ItemLayer {
    const ItemGeometry* model = nullptr;     // 면, 부술 때의 그림, 화면에서의 빛. special 이면 면은 비어 있다
    const SpecialModel* special = nullptr;   // 상자, 방패, 머리처럼 코드가 그리는 것. 필요한 구성요소는 ItemStack 에서 읽는다
    Mat4 transform;                          // display 와 transformation 을 합친 것. 0~1 좌표에 곱한다
    const ItemTransform* display = nullptr;  // 합치기 전의 것. 다른 행렬 뒤에 비트까지 맞춰 곱하려면 applyItemTransform
    const JomlMatrix* local = nullptr;
    std::vector<std::uint32_t> tints;        // ARGB
    FoilType foil = FoilType::None;

    std::uint32_t tint(int index) const { return index >= 0 && index < int(tints.size()) ? tints[std::size_t(index)] : 0xFFFFFFFFu; }
};

struct ItemRender {
    ItemDisplayContext context = ItemDisplayContext::None;
    std::vector<ItemLayer> layers;  // 그리는 차례. ItemModels 가 살아 있는 동안만 쓸 수 있다
    bool animated = false;          // 매 프레임 다시 그려야 한다 (움직이는 그림이나 반짝임)
    bool oversizedInGui = false;    // 화면 칸 밖으로 삐져나와도 된다
    bool contextual = false;        // ItemContext 나 지금 시각을 보고 골랐다. 거짓이면 같은 아이템과 같은 자리에서는 늘 같은 결과다
};

// ItemTransform.apply 다음에 mulPose(localTransform)
void applyItemTransform(JomlMatrix& pose, const ItemTransform& display, bool leftHand, const JomlMatrix& local);
inline bool isLeftHand(ItemDisplayContext c) { return c == ItemDisplayContext::FirstPersonLeftHand || c == ItemDisplayContext::ThirdPersonLeftHand; }

class ItemModels {
public:
    struct Properties {
        bool handAnimationOnSwap = true, oversizedInGui = false;
        float swapAnimationScale = 1;
    };

    // registries 는 태그를 볼 때 쓰므로 이것보다 오래 살아야 한다. item_codec.h 의 loadItems 를 먼저 부른다
    ItemModels(const Resources& resources, const Models& models, const Registries& registries, const KeyBinds* keys = nullptr);
    ~ItemModels();
    bool inputChanged() const;  // HUD를 다시 그려야 하는 키만 검사한다

    // 나침반과 시계의 바늘이 흔들리는 상태를 안에 갖고 있어서 한 스레드에서만 부른다
    void resolve(const ItemStack& stack, ItemDisplayContext display, const ItemContext& context, ItemRender& out) const;
    const Properties& properties(const ItemStack& stack) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace mc
