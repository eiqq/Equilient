#pragma once
// 월드에 있는 엔티티: 나타남, 움직임, 메타데이터, 탑승, 디스플레이 보간 (ClientLevel, LinearInterpolationHandler, Display)
#include "entity_packets.h"
#include "random.h"

#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <unordered_map>

namespace mc {

struct Transform {  // com.mojang.math.Transformation
    Float3 translation{}, scale{1, 1, 1};
    Quat left, right;
    Mat4 matrix() const;
    Transform mix(const Transform& to, float t) const { return mix(to, t, left.arc(to.left), right.arc(to.right)); }
    Transform mix(const Transform& to, float t, const Quat::Arc& leftArc, const Quat::Arc& rightArc) const;
};

struct DisplayState {
    bool ready = false;  // 메타데이터를 한 번도 못 받은 디스플레이는 그리지 않는다
    Transform from, to;
    Quat::Arc leftArc, rightArc;  // from 과 to 의 회전 사이. 둘이 바뀔 때 함께 셈한다
    float shadowRadius[2] = {0, 0}, shadowStrength[2] = {1, 1};  // [앞, 뒤]
    int billboard = 0;                                           // 0 고정, 1 세로축, 2 가로축, 3 가운데
    int brightness = -1;                                         // -1 이면 주변 빛
    float viewRange = 1, width = 0, height = 0;                  // 받는 대로 바뀐다 (틱을 기다리지 않는다)
    int glowColor = -1, blockState = 0, itemContext = 0;
    ItemStack item;
    Nbt text;
    int lineWidth = 200, style = 0;
    int contents = 0;  // 위의 내용이 바뀔 때마다 커진다. 다른 디스플레이의 것과도 겹치지 않는다
    int background[2] = {0, 0}, opacity[2] = {-1, -1};           // 글자 디스플레이만

    float progress(int age, float partial) const;  // 그릴 때 부른다. 마지막 값이 다음 보간의 출발점이 되므로 기억한다

    bool startChanged = false, durationChanged = false, changed = false, contentChanged = true;
    std::int64_t startTick = -2147483648LL;
    int duration = 0;
    bool interpolating = false;
    Transform transformation(float t) const { return !interpolating || t >= 1 ? to : from.mix(to, t, leftArc, rightArc); }
    int textOpacity(float t) const;
    int backgroundColor(float t) const;
    mutable float lastProgress = 0;
};

// 서버가 알려 준 자리까지 가는 방법 (InterpolationHandler)
struct Glide {
    enum Kind : std::uint8_t { Direct, Linear, Stepped } kind = Direct;  // 바로 옮김, steps 틱에 나눠 옮김, 지나온 자리들을 차례로 밟음(살아 있는 것)
    struct Point { Double3 pos{}; float yRot = 0, xRot = 0; };
#if MC >= 260400
    struct Step : Point { float ticks = 0; };  // 남은 무게. 틱 수로 시작해 지나간 만큼 준다
#else
    struct Step : Point { int ticks = 0; };
#endif
    int steps = 0;
    Point target;
    int remaining = 0;                 // Linear
    std::deque<Step> path;             // Stepped
    Point last, previous;
    float inStep = 0, left = 0, speed = 1;
    float head = 0;                    // 머리가 돌아가는 곳
    int headSteps = 0;

#if MC >= 260400
    float ticksLeft = 0;               // Stepped: 다 밟을 때까지의 틱. last 는 지금 자리, left 는 남은 무게의 합이다
    bool active() const { return kind == Linear ? remaining > 0 : ticksLeft > 0; }
    void cancel() { remaining = 0, path.clear(), left = 0, ticksLeft = 0; }
#else
    bool active() const { return kind == Linear ? remaining > 0 : !path.empty(); }
    void cancel() { remaining = 0, path.clear(), left = 0, speed = 1; }
#endif
};

struct CartMotion {
    std::vector<packet::MoveMinecart::Step> pending, current;
    packet::MoveMinecart::Step old;
    double weight = 0;
    int delay = 0;
    Double3 targetMotion{};
};

struct Entity {
    int id = 0, type = 0, spawnData = 0;
    std::uint64_t life = 0;  // 소환된 몸마다 다르다. 같은 번호와 UUID 로 다시 온 것도 다른 몸이다
    Uuid uuid{};
    std::shared_ptr<const packet::PlayerInfo> info;  // 접속자 목록에서 빠진 뒤에도 쥐고 있는 것. 볼 때는 Game::infoOf (AbstractClientPlayer.playerInfo)
    Double3 pos{}, old{}, motion{};
    Double3 base{};  // 서버가 마지막으로 알린 자리 (VecDeltaCodec)
    float yRot = 0, xRot = 0, oldYRot = 0, oldXRot = 0, headYRot = 0, oldHeadYRot = 0;
    bool onGround = false;
    int age = 0;       // tickCount
    int deathTime = 0;
    std::uint64_t lastTick = 0;
    int revision = 0;  // 메타데이터를 받을 때마다 커진다. 그리는 쪽이 만들어 둔 것을 다시 만들지 정한다
    static constexpr int kNobody = std::numeric_limits<int>::min();  // 플러그인이 만든 엔티티는 번호가 음수이기도 하다
    int vehicle = kNobody;
    bool rides() const { return vehicle != kNobody; }
    std::vector<int> passengers;
    std::vector<EntityValue> data;                // 자리 = entityField(이름)
    std::map<std::string, ItemStack> equipment;   // "mainhand" ...
    std::map<std::string, double> attributes;     // "minecraft:scale" -> 셈을 마친 값. 서버가 준 것만
    int looks = 0;                                // 장비나 속성이 바뀔 때마다 커진다
    std::unique_ptr<DisplayState> display;

    Glide glide;
    float bodyYRot = 0, oldBodyYRot = 0, stableHead = 0;
    unsigned lookAtSerial = 0;
    int stableTicks = 0, motionSteps = 0, following = kNobody;
    Double3 targetMotion{};
    bool horizontalCollision = false, verticalCollision = false, inWater = false, inLava = false, local = false, removed = false;
    Double3 stuck{};
    int crystalTime = 0;
    Int3 attachment{};
    int eventSerial = 0, lastEvent = 0, eventAge = 0;
    std::array<float,4> witherHeads{};
    float guardianTail = 0, guardianSpikes = 0;
    float eyeBeforeScale = -1;  // 속성 패킷을 받고 대상이 자기 차례에 크기를 갱신하기 전까지
    int guardianTarget = 0, guardianTime = 0;
    struct Bolt { int life = 2, flashes = 0; std::int64_t seed = 0; float thunder = 0, impact = 0; };
    std::optional<Bolt> bolt;
    std::optional<Int3> jukebox;
    struct Dragon {
        struct Sample { double y; float yaw; };
        std::array<Sample,64> history{};
        int head = -1;
        int crystal = kNobody;          // 회복시켜 주는 수정. 거기서 빛줄기가 온다
        std::uint64_t crystalLife = 0;
        std::array<Double3,8> pos{}, old{};
        void tick(const Entity& e);
    };
    std::unique_ptr<Dragon> dragon;
    float bobOffset = 0;
    LegacyRandom random{0};
    double waterDepth = 0, lavaDepth = 0;
#if MC >= 260400
    float waterTop = 0;  // 몸이 닿은 물의 윗면 (Entity.doWaterSplashEffect)
#endif
    bool eyeInWater = false;
    std::int64_t gameTime = 0;

    float standAnim = 0, oldStandAnim = 0, walkSpeed = 0, walkPos = 0;
    float deltaRotation = 0, paddlePositions[2]{}, bubbleMultiplier = 0, bubbleAngle = 0, oldBubbleAngle = 0;
    float jumpScale = 0, pendingJump = 0, cartRotation = 0;
    mutable float playerRotation = 0;
    int boatStatus = -1, jumpTicks = 0, standCounter = 0, dashCooldown = 0, boostTicks = -1;
    bool jumpDown = false, horseJumping = false, allowStandSliding = false, onRails = false, rotateWithCart = false;
    double lastYd = 0, coldSpeed = -1;
    std::optional<Int3> support;  // 내가 모는 탈것을 받치는 칸 (Entity.mainSupportingBlockPos)
    bool groundless = false;
    std::uint8_t ridingKeys = 0;
    mutable bool canEquipMount = false;
    mutable int mountLooks = -1, mountTags = -1;
    std::unique_ptr<CartMotion> cart;

    double accelerationPower = 0.1;
    int inGroundTime = 0, hookState = 0;
    LegacyRandom hookRandom{0};  // 입질은 UUID와 월드 시각으로 동기화한다
    bool dealtDamage = false, leftOwner = false;
    std::vector<int> pierced;

    // 서버가 알린 순간의 일. 그리는 쪽은 번호가 바뀐 것을 보고 시작한다
    struct Swing { int serial = 0; bool offhand = false; std::string type; int duration = 6; } swing;
    int hurtSerial = 0, damageSerial = 0, damageCooldown = 0;
    float hurtDir = 0;  // 맞은 방향 (내 화면이 기우는 쪽)
    int swingTicks = -1, swingModifier = 0, useTicks = 0;
    void startSwing(bool offhand, const std::string& typeName, int duration);
    void tickSwing() { if (swingTicks >= 0) swingTicks = swingTicks > swing.duration ? -1 : swingTicks + 1; }

    template <class T> const T* get(int field) const { return field < int(data.size()) ? std::get_if<T>(&data[std::size_t(field)]) : nullptr; }
    bool playerLeftHanded() const {
        static const int hand = entityField("Avatar.DATA_PLAYER_MAIN_HAND");
        const auto* side = get<std::string>(hand);
        return side && (*side == "left" || *side == "LEFT");
    }
    double attribute(const std::string& name, double otherwise) const { const auto it = attributes.find(name); return it == attributes.end() ? otherwise : it->second; }
    float scale() const;
    float paddle(int side, float partial) const;
    float bubble(float partial) const;
    Double3 at(float partial) const;
    float yaw(float partial) const { return partial == 1 ? yRot : mth::rotLerp(partial, oldYRot, yRot); }
    float pitch(float partial) const { return partial == 1 ? xRot : mth::lerp(partial, oldXRot, xRot); }
};

class Entities;
class Blocks;
class Inventory;
class World;

struct MotionContext {
    Entities& entities;
    const Blocks* blocks = nullptr;
    std::function<int(int,int,int)> block = [](int,int,int) { return 0; };
    std::function<bool(int,int)> loaded;
    std::function<void(int,const Bytes&)> send;
    std::optional<std::int64_t> randomSeed;  // 재현 검사에서만 지정
    std::int64_t gameTime = 0;
    float relativeTickSpeed = 1;
    std::uint8_t keys = 0;
    bool newMinecarts = false, fastLava = false, rotateWithMinecart = false;
    Inventory* inventory = nullptr;  // 내 장비는 선택한 칸과 인벤토리에 연결된다
    mutable int warmTags = -1;
    mutable std::vector<std::uint8_t> striderWarm;
    void bind(const World& world, const Blocks& table);
};

class Entities {
public:
    explicit Entities(const Registries& registries);
    const std::map<Uuid, packet::PlayerInfo>* profiles = nullptr;

    bool handle(int packet, Reader r);  // 엔티티 패킷이 아니면 거짓
    void tick(bool running = true, int simulationDistance = -1);  // running 이 거짓이면 플레이어만
    void recordPlaying(Int3 pos, bool playing);
    bool skyFlash = false;
    std::map<std::string, double> baseAttributes;  // 내 몸의 속성에서 덧붙은 것을 뺀 값. 되살아나면 이것만 남는다
    void clear() { all.clear(); order.clear(); actors.clear(); context.gameTime = 0; removedVehicle = Entity::kNobody; }
    MotionContext context{*this};
    bool justBoarded = false;  // SET_PASSENGERS 직후 하차 안내용
    std::uint64_t tickNumber = 0;  // 동결 중에도 플레이어와 그 탈것은 틱을 실행한다
    int playerId = -1;             // 나
    Entity& add(int id, int type);  // 같은 번호가 있으면 바꾼다. 내 플레이어는 패킷으로 오지 않으므로 이것으로 넣는다

    Entity* find(int id);
    const Entity* find(int id) const { return const_cast<Entities*>(this)->find(id); }
    template <class F> void each(F f) const { for (std::size_t i = 0; i < order.size(); i++) f(static_cast<const Entity&>(*order[i])); }  // 나타난 순서. 도는 동안 지우지 않는다
    template <class F> void eachActor(F f) const { for (std::size_t i = 0; i < actors.size(); i++) f(static_cast<const Entity&>(*actors[i])); }  // 디스플레이 셋만 뺀 것. 부딪히지도 겨눠지지도 않아서 그런 것을 찾을 때는 볼 까닭이 없다
    std::size_t size() const { return all.size(); }
    bool spectates(const Entity& player) const;            // 관전 중인 플레이어
    int root(const Entity& e) const;                       // Entity.getRootVehicle 의 번호. 같으면 서로 부딪히지도 밀지도 않는다
    static constexpr int kRiders = 256;  // 바닐라는 끝까지 간다. 고리는 SET_PASSENGERS 에서 막으므로 스택이 넘치지 않을 만큼만
    void carry(const Entity& vehicle, int depth = 0);      // 틱 밖에서 움직인 것(내 몸)을 탄 것들이 따라온다
    const Registries& registry() const { return registries; }

private:
    const Registries& registries;
    std::unordered_map<int, std::unique_ptr<Entity>> all;
    std::vector<Entity*> order;  // 나타난 차례
    std::vector<Entity*> actors;  // order 에서 디스플레이를 뺀 것
    int removedVehicle = Entity::kNobody;

    void remove(int id);
    void unlink(const Entity& e);  // 탄 것과 태운 것의 연결을 끊는다
    void tickOne(Entity& e);
    void findCrystal(Entity& dragon);
    void place(Entity& rider, const Entity& vehicle, std::size_t seat);
    void setData(Entity& e, std::vector<EntityDatum> values);
    void updateDisplay(Entity& e);
    void moveTo(Entity& e, const packet::PositionPath* path, const float* yRot, const float* xRot);  // Entity.moveOrInterpolateTo
    void seatPlayer(const Entity& vehicle);  // 태운 것이 순간이동했으면 플레이어도 바로 따라간다
    static void snap(Entity& e, const Double3& pos, float yRot, float xRot);
};

}  // namespace mc
