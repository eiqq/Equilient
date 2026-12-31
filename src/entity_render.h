#pragma once
#include "entity_models.h"
#include "block_models.h"
#include "item_stack.h"
#include "json.h"
#include "random.h"
#include <limits>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>

namespace mc {

struct EntityLeash {
    std::array<double,3> offset{}, end{};
    int startLight = 0xf00000, endLight = 0xf00000;
    bool slack = true;
};
struct EntityShadowBlock { int brightness = 0; Float3 min{}, max{1,1,1}; float opacity = 1; };
struct EntityMapDecoration {
    int x = 0, y = 0, rotation = 0;
    bool renderOnFrame = false;
    std::string atlas, label;
    Float4 uv{0,0,1,1};
    float labelWidth = 0;
};
struct EntityMap {
    std::string texture;
    std::vector<EntityMapDecoration> decorations;
};

// 이름으로 찾는 작은 표. 해시만 한 줄로 늘어놓고 훑는다: 칸이 마흔 개쯤일 때 std::map 보다 훨씬 빠르다 (엔티티마다 프레임마다 수십 번 찾는다)
class EntityData {
public:
    using Item = std::pair<std::string, Nbt>;
    using iterator = std::vector<Item>::iterator;
    using const_iterator = std::vector<Item>::const_iterator;
    iterator begin() { return items.begin(); }
    iterator end() { return items.end(); }
    const_iterator begin() const { return items.begin(); }
    const_iterator end() const { return items.end(); }
    std::size_t size() const { return items.size(); }
    int revision = 0;  // 값이 바뀌었을 수 있을 때마다 커진다
    iterator find(std::string_view key) { return items.begin() + std::ptrdiff_t(index(key, false)); }
    const_iterator find(std::string_view key) const { return items.begin() + std::ptrdiff_t(index(key, false)); }
    iterator lookup(std::string_view key) { return items.begin() + std::ptrdiff_t(index(key, true)); }  // 앞에 클래스 이름이 붙은 것도 찾는다 ("ArmorStand.DATA_X" 를 "DATA_X" 로)
    const_iterator lookup(std::string_view key) const { return items.begin() + std::ptrdiff_t(index(key, true)); }
    std::size_t count(std::string_view key) const { return index(key, false) != items.size(); }
    std::size_t erase(std::string_view key);
    Nbt& operator[](std::string_view key);
    void set(std::string_view key, std::int64_t value);  // Nbt 를 새로 만들지 않고 정수만 바꾼다

private:
    std::vector<std::uint32_t> hashes;  // 마지막 점 뒤의 이름
    std::vector<Item> items;
    bool dotted = false;                // 앞에 클래스 이름이 붙은 것이 있다
    std::size_t index(std::string_view key, bool loose) const;
};

struct Dressing;  // 사람 모양이 걸친 것을 그리는 차례 (entity_render_humanoid.cpp)
struct EntityLook;

constexpr int kNoMap = std::numeric_limits<int>::min(), kAskMap = kNoMap + 1;  // 액자의 mapId: 지도가 없다, 아직 보지 않았다. 나머지는 음수도 진짜 번호다
struct EntityView {
    int revision = -1; // Entity에서 마지막으로 읽은 메타데이터
    std::vector<EntityLeash> leashes;
    std::string type, name, pose = "standing", variant; // minecraft: 생략
    int id = 0, tickCount = 0, light = kFullBright, hurtTime = 0, deathTime = 0;
    float partialTick = 0, width = 0.6f, height = 1.8f, eyeHeight = 1.62f, scale = 1;
    std::array<double, 3> pos{}, prevPos{}, camera{};
    std::array<double, 3> velocity{}, prevVelocity{}, cloak{}, prevCloak{};
    Float3 wing{}, prevWing{};
    int flyingTicks = 0;
    int swingTicks = -1, swingDuration = 6;
    float bob = 0, prevBob = 0, walkDist = 0, prevWalkDist = 0;
    Quat cameraRotation;
    float yaw = 0, prevYaw = 0, pitch = 0, prevPitch = 0;
    float bodyYaw = 0, prevBodyYaw = 0, headYaw = 0, prevHeadYaw = 0;
    unsigned lookAtSerial = 0;
    bool slim = false, baby = false, riding = false, crouching = false, inWater = false;
    bool invisible = false, seeInvisible = false, glowing = false, frozen = false, spin = false;
    const gpu::Texture *skin = nullptr, *cape = nullptr, *elytra = nullptr;
    const EntityLook* look = nullptr;  // 애드온이 정한 모습. 월드를 그리는 동안에만 있다 (EntityScene::submit)
    EntityData data;
    int looks = -1;  // Entity::looks 의 어디까지 반영했나
    int gameTime = -1;
    bool extractObjects = false, extractMobs = false, extractHumanoid = false;
    int extractedRevision = -1, extractedLooks = -1, extractedEpoch = -1, handTags = -1;
    int lastSwing = 0, lastHurt = 0, lastDamage = 0;
    LegacyRandom visualRandom{0};
    const class ModelDrawer* drawer = nullptr;
    struct Kept {    // 다시 만들면 되는 기억이라 베끼면 비운다
        std::shared_ptr<Dressing> is;
        Kept() = default;
        Kept(const Kept&) {}
        Kept(Kept&&) = default;
        Kept& operator=(const Kept&) { return is.reset(), *this; }
        Kept& operator=(Kept&&) = default;
    };
    mutable Kept worn;
    std::map<std::string, ItemStack, std::less<>> equipment; // mainhand, offhand, head, chest, legs, feet, body, saddle, item
    float walkPos = 0, walkSpeed = 0, prevWalkSpeed = 0, swim = 0, prevSwim = 0, attack = 0, prevAttack = 0;
    std::map<std::string, int> animations; // 시작 틱
    std::optional<std::pair<std::array<double, 3>, double>> shadowFrom;  // 있으면 그림자를 이 자리와 카메라까지의 거리(제곱)로 구한다 (주워지는 아이템)
    std::optional<EntityPose> parent;      // 있으면 자리와 카메라 대신 이 자세에서 시작한다 (소환기 속 몹)
    int i(std::string_view key, int fallback = 0) const;
    float f(std::string_view key, float fallback = 0) const;
    std::string str(std::string_view key, std::string fallback = {}) const;
    const ItemStack& item(std::string_view slot) const;
    bool startSwing(bool offhand, std::string typeName, int duration);
    bool flying() const;
    bool visuallySwimming() const;
};

class Resources;
struct EntityCallbacks {
    const Resources* resources = nullptr;
    // 팩의 json 을 한 번만 읽는다. 없거나 틀렸으면 빈 Json. meta: 그림 옆의 .mcmeta. 팩이 바뀌면 콜백째 새로 만든다
    const Json& file(const std::string& id, bool meta = false) const;
    std::shared_ptr<std::unordered_map<std::string, Json>> files = std::make_shared<std::unordered_map<std::string, Json>>();
    std::function<const gpu::Texture*(const std::string&)> texture;
    std::function<void(const ItemStack&, ItemDisplayContext, const EntityPose&, int light, int overlay)> item;
    std::function<void(int, const EntityPose&, int, int)> block;
    std::function<void(int state, std::array<int, 3> at, std::array<int, 3> seed, const EntityPose&)> movingBlock;  // 떨어지는 블록. at: 빛을 읽을 자리, seed: 떨어지기 시작한 곳
    std::function<Float4(const std::string&)> sprite;
    std::function<std::pair<std::string, Float4>(const std::string&, const std::string&)> paletted;
    std::function<EntityMap(int)> map;
    std::function<void(const std::string&, const EntityPose&, int light, int order)> mapLabel;
    std::function<EntityShadowBlock(int,int,int)> shadowBlock;
    float ambientLight = 0;
    std::function<void(const std::string&, const EntityPose&, int, bool, int)> nameTag;
    std::function<void(Features::Phase, Features::Kind, const RenderType&, const std::string&, const std::vector<std::uint8_t>&, int order)> observe;
};

void tick(EntityView& view);
struct Entity;
void tick(EntityView& view, const Entity& source); // Entities::tick 뒤에 개체별로 호출한다. 첫 생성 시에도 호출 가능
bool renderEntity(const EntityModels& models, const EntityView& view, Features* features, const EntityCallbacks& callbacks = {});
bool renderEntity(const EntityModels& models, EntityView& view, Features* features, const EntityCallbacks& callbacks);  // 베끼지 않는다. 끝나면 view 는 부르기 전과 같다

namespace entity {
enum class ArmPose : std::uint8_t { Empty, Item, Brush, ThrowTrident, Block, BowAndArrow, CrossbowHold, CrossbowCharge, Spyglass, TootHorn, Spear };

struct Hands {  // 두 손에 든 것과 하는 일 (ArmedEntityRenderState)
    enum class Swing : std::uint8_t { Whack, Stab, Other };
    explicit Hands(const EntityView& v);
    const ItemStack& item(bool isRight) const { return isRight == mainRight ? *mainhand : *offhand; }

    const EntityView& v;
    const ItemStack *mainhand, *offhand;
    bool mainRight, usingItem, useRight, swinging, swingRight;
    Swing swing;
    ArmPose right, left;
    float useTicks;

private:
    ArmPose pose(bool isRight) const;
};

struct Render {
    const EntityModels& models;
    const EntityView& v;
    Features* features;
    const EntityCallbacks& cb;
    EntityPose pose;
    float age, yaw, pitch, bodyRot, yRot, xRot, walkPos, walkSpeed, swim, attack, death;
    bool upsideDown;
    int overlay;

    void livingStart();
    void rotations(float flip = 90, bool shake = false);
    void livingEnd(float x = 1, float y = 1, float z = 1); // -1,-1,1 뒤 크기 적용 후 -1.501
    void body(const EntityModel& model, const std::string& texture, PipelineName pipeline = "entity_cutout", std::uint32_t color = 0xffffffff,
              const gpu::Texture* handle = nullptr, int order = 0) const;
    // uv: 그림이 아틀라스의 한 칸이면 그 자리
    void draw(const EntityModel& model, const EntityPose& p, const std::string& texture, PipelineName pipeline, int light,
              int overlayCoords = kNoOverlay, std::uint32_t color = 0xffffffff, const gpu::Texture* handle = nullptr,
              const Mat4& textureMatrix = {}, int order = 0, bool affectsOutline = true, const Float4* uv = nullptr) const;
    void submit(Features::Phase phase, Features::Kind kind, RenderType type, const std::string& texture, std::vector<std::uint8_t> bytes,
                float distanceSq = -1, int order = 0) const;
    void submitOutlined(Features::Phase phase, Features::Kind kind, RenderType type, const std::string& texture, Bytes bytes,
                        float distanceSq, int order, bool affectsOutline = true) const;

    bool direct() const { return features && !cb.observe; }  // 정점을 CPU 로 만들지 않고 GPU 에 맡긴다. 검사할 때(observe)만 거짓
    const Hands& hands() const { return held ? *held : held.emplace(v); }
    const ModelPlacement& placed(const EntityModel& body) const;  // pose 에 놓은 몸. 갑옷과 손에 든 것이 함께 쓴다
    std::uint32_t outlineColor() const { return v.glowing ? std::uint32_t(v.i("outlineColor", -1)) : 0u; }  // 0 이면 테두리가 없다
    mutable std::optional<Hands> held;
    mutable const EntityModel* stood = nullptr;  // placed 가 놓아 둔 몸
    mutable Dressing* recording = nullptr;       // 있으면 draw 가 무엇을 그렸는지 적어 둔다
};

bool humanoid(Render& r);
void effects(const Render& r);
void shadow(Features* features, const EntityCallbacks& cb, const EntityPose& pose, const std::array<double,3>& pos,
            double distSq, float radius, float strength, float ambient);
void tickAvatar(EntityView& v);
void tickObjects(EntityView& v);
void tickMobs(EntityView& v);
float atan2Mth(double y, double x);
bool objects(Render& r);
bool mobs(Render& r);
bool other(Render& r);
void setupHumanoid(EntityModel& model, const Render& r);
void humanoidLayers(const EntityModel& model, const Render& r, const std::string& armorLayer);
int equipmentLayers(const Render& r, const EntityModel& model, const ItemStack& stack, const std::string& equipmentType, int order);
}  // namespace entity
}  // namespace mc
