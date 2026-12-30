#pragma once
#include "entity_render.h"
#include "font.h"
#include "item_models.h"
#include "random.h"
#include "world.h"

namespace mc {

struct BlockEntityAnimation {
    std::string type;
    int ticks = 0, direction = -1, wobble = -1, cooldown = 0, delay = 20, minDelay = 200;
    bool opening = false, active = false, hunting = false, powered = false, playerInRange = false, hasDisplayEntity = false;
    std::optional<std::array<double, 3>> playerDelta;  // 마법 부여대 중심에서 가장 가까운 플레이어까지
    float prevOpen = 0, open = 0, prevFlip = 0, flip = 0, flipTarget = 0, flipSpeed = 0;
    float prevRot = 0, rot = 0, targetRot = 0, activeRotation = 0, prevProgress = 0, progress = 0;
    double prevSpin = 0, spin = 0, trialSpeed = -1;
    std::int64_t gameTime = 0, nextMobSpawnsAt = 0;
};

class BlockEntityAnimations {
public:
    // 처음 보이면 load, 매 틱 주위 환경을 at에 넣고 tick, 그릴 때 at의 값을 view.anim에 복사한다.
    BlockEntityAnimation& at(BlockPos pos, std::string_view type);
    void load(BlockPos pos, std::string_view type, const Nbt& data);
    void event(BlockPos pos, int id, int parameter);
    void tick();
    void erase(BlockPos pos) { entries.erase(World::packed(pos)); }
    void clear() { entries.clear(); }
    void seed(std::int64_t value) { random.setSeed(value); }
private:
    std::unordered_map<std::int64_t, BlockEntityAnimation> entries;
    LegacyRandom random{0};
};

struct BlockEntityView {
    std::string type;  // 레지스트리 이름. 비우면 상태 번호에서 찾는다
    BlockPos pos;
    Float3 origin{};  // 블록 왼쪽 아래 모서리에서 카메라 위치를 뺀 값
    int state = 0, light = kFullBright;
    Nbt data;
    float partialTick = 0;
    std::int64_t gameTime = 0;
    Quat cameraRotation;
    std::array<double, 3> camera{};
    std::optional<std::array<double, 3>> cameraEntity;
    BlockEntityAnimation anim;
    PistonMotion piston;
    ItemContext itemContext;
    int renderDistance = 12, maxY = 319;
    bool scoping = false, gameMaster = false, firstPerson = true;
    int breakStage = -1;
    bool improvedTransparency = false;
    std::vector<std::pair<std::uint32_t, int>> beamSections;  // 색, 높이
    struct Sign {  // 표지판의 줄을 나눠 늘어놓은 것 (SignText.renderMessages). 내용이 그대로인 동안 다시 쓴다
        struct Face { bool drawn = false, glowing = false, black = false; PreparedText lines[4], edges[4]; } faces[2];
        bool obfuscated = false;  // §k 가 있으면 프레임마다 다시 만든다
    };
    mutable std::shared_ptr<Sign> sign;
};

enum class BlockDisplayContext { Display, Minecart, Enderman, CopperGolem, Tnt, MushroomCow, SnowGolem, SulfurCube };

struct BlockEntityCallbacks : EntityCallbacks {
    const Blocks* blocks = nullptr;
    const Registries* registries = nullptr;
    Font* font = nullptr;
    const Language* language = nullptr;
    bool christmas = false;  // 리소스 로드 때의 날짜 판정
    std::function<void(const PreparedText&, const EntityPose&, int, TextMode, bool)> text;
    std::function<int(BlockPos)> state, light;
    std::function<float(BlockPos, float)> openness;
    std::function<const Sprite&(const std::string&, const std::string&)> atlasSprite;  // 아틀라스 ID, 그림 ID
    std::function<std::string(const Nbt&)> skin;
    std::function<std::string(const std::string&)> pattern;
    std::function<Mat4(float)> glint;
    // 포털은 Sampler1에 덧씌움 대신 엔드 포털 무늬를 쓴다.
    std::function<void(const RenderType&, const gpu::Texture*, const Bytes&)> portal;
    std::function<ItemStack(const Nbt&)> itemStack;
    std::function<Box(const ItemStack&, ItemDisplayContext, const ItemContext&)> itemBounds;
    std::function<void(const ItemStack&, ItemDisplayContext, const ItemContext&, const EntityPose&, int, int)> drawItem;
    std::function<std::array<float, 2>(const Nbt&)> spawnSize;
    std::function<void(const Nbt&, const EntityPose&, int)> spawn;  // 몹 NBT, 부모 자세, 빛
    std::function<void(int, BlockPos, const EntityPose&)> moving;  // 상태, 빛을 읽을 자리, 자세
    std::function<void(const Box&, std::uint32_t, bool, bool)> cuboid;  // 절대 좌표, ARGB, 채움, 색 모서리
    std::function<void(BlockPos, const Component&)> marker;
};

bool shouldRenderBlockEntity(const BlockEntityView& v);
int blockEntityViewDistance(std::string_view type, int renderDistance = 12);
bool blockEntityOffScreen(std::string_view type);

namespace ber { struct Tables; }

class BlockEntityRenderer {
public:
    explicit BlockEntityRenderer(const EntityModels& models, const std::filesystem::path& data = "data");
    bool render(const BlockEntityView& v, Features* features, const BlockEntityCallbacks& cb = {}) const;
    // pose는 ItemLayer 변환을 적용한 뒤의 값, getExtents는 변환 전 모델 좌표다.
    bool special(const SpecialModel& model, const ItemStack& stack, const EntityPose& pose, ItemDisplayContext context,
                 int light, int overlay, bool foil, Features* features, const BlockEntityCallbacks& cb = {}, std::uint32_t edge = 0) const;  // edge: 발광 테두리의 색 (ARGB)
    std::vector<Float3> getExtents(const SpecialModel& model) const;
    std::string property(int state, std::string_view key) const;  // 블록 상태의 속성. 없으면 빈 글자
    // 일반 면은 cb.block에서 그린다. 그 콜백 안에서는 이 함수를 다시 부르지 않는다.
    void block(int state, BlockDisplayContext context, const EntityPose& pose, int light, int overlay,
               Features* features, const BlockEntityCallbacks& cb, std::uint32_t edge = 0) const;
private:
    const EntityModels& models;
    std::shared_ptr<const ber::Tables> tables;
};

namespace ber {
struct Render {
    const Tables& tables;
    const EntityModels& models;
    const BlockEntityView& v;
    Features* features;
    const BlockEntityCallbacks& cb;
    const std::string& type;
    EntityPose pose;
    int light, overlay;
    bool world = false;
    float anim[4]{};
    int order = 0;
    std::uint32_t edge = 0;  // 발광 테두리의 색. 무늬와 광택에는 두르지 않는다

    std::string prop(std::string_view key, std::string fallback = {}) const;
    int facing() const;
    int stateId(const Nbt& blockState) const;
    int dye(std::string_view name) const;
    std::uint32_t textColor(int index) const;
    std::uint32_t beamColor(int state) const;
    std::string sherd(std::string_view item) const;
    std::string skullTexture(std::string_view kind) const;
    const std::array<Float3, 24>& cubeVertices() const;
    int lineWidth() const;
    int lineHeight() const;
    void transform(EntityPose& p, int index = 0) const;
    void submit(Features::Phase phase, Features::Kind kind, RenderType rt, const std::string& texture, Bytes bytes, float distance = -1) const;
    void draw(const EntityModel& model, const EntityPose& p, const std::string& texture,
              const std::string& pipeline = "entity_cutout", std::uint32_t color = 0xffffffff, const std::string& sprite = {}, bool foil = false) const;
    bool breaking() const { return world && v.breakStage >= 0 && v.breakStage < 10; }
    void crumbling(const EntityModel& model, const EntityPose& p, int layer, bool translucent) const;
    void endCube(bool gateway, int mask = 63) const;
    bool special(const SpecialModel& spec, const ItemStack& stack, ItemDisplayContext context, bool foil, std::vector<Float3>* extents) const;
    bool sign() const;
    bool dynamic() const;
    bool entity();
};
}  // namespace ber
}  // namespace mc
