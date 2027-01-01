#pragma once
#include "inventory.h"
#include "raycast.h"
#include <algorithm>

namespace mc {

struct RecordedBody;
struct InteractionInput {
    int attack = 0, use = 0, pick = 0, drop = 0, swap = 0;  // 이번 틱에 새로 누른 횟수
    bool attackHeld = false, useHeld = false, pickHeld = false, dropHeld = false, swapHeld = false;
    int selected = -1;
    bool sneak = false, control = false, busy = false, grabbed = true, screen = false;
    bool gameMaster = false, overlay = false, slotSynced = false;
    std::optional<bool> submerged;  // 생략하면 눈 위치의 물 높이로 판정
    int realAttack = -1, realUse = -1;
    bool autoAttack = false, autoUse = false;
    std::optional<HitResult> hit;   // 그릴 때 이미 조준했으면 그 결과를 쓴다
};

struct InteractionEvent {
    enum Kind { Swing, ItemUsed, Crack, HitSound, HitParticles, BreakSound, BreakParticles, PlaceSound, UseSound, UseParticles, EditBlock, EditMinecart, OreDust, Riptide } kind;
    BlockPos pos{};
    int state = 0, face = 0, hand = 0, stage = -1;
    std::string animation;
    int duration = 0, entity = -1;
    // 사용이 끝나면 손의 물건이나 대상 블록이 이미 바뀌어 있다.
    enum class Use { Default, CowMilk, GoatMilk, ScreamingGoatMilk, Dye, AllayCopy, AllayGive, AllayTake,
        CreeperFlint, CreeperCharge, Ignite, Crop, Wax, BottleWater, BottleHoney,
        BucketFill, BucketWater, BucketLava, BucketMob, Evaporate } use = Use::Default;
    int sound = -1;
    float strength = 0;
    const Nbt* transform = nullptr;  // 블록을 바꾼 규칙 하나 (BlockTransformer.BlockTransformData)
};

class Interaction {
public:
    using Notify = std::function<void(const InteractionEvent&)>;
    using Send = Inventory::Send;
    explicit Interaction(Game& game, const std::filesystem::path& data = "data");
    Inventory inventory;
    std::function<void(int state, float progress)> onDestroyBlock;
    void seedPlacement(std::int64_t seed) { placementRandom.setSeed(seed); }
    bool handle(const Packet& packet, bool creativeScreen = false);  // play, Game::handle 전에. true 면 이미 처리한 블록 패킷
    void tick(Connection& net, const InteractionInput& input, const Notify& notify = {});
    void tick(const Send& send, const InteractionInput& input, const Notify& notify = {});
    void mirror(const RecordedBody& body);  // 다시 보기: tick 대신. 조작하지 않고 적힌 대로 쥐고 쓴다
    const ItemStack& activeItem() const;
    HitResult target(float partial = 1) const;
    bool menuProvider(const Entity& entity) const;
    std::string_view blockProperties(int state) const { return states[state].props; }
    bool rowing(const Entity& player) const;
    bool handsBusy() const { return busy; }
    bool infiniteItems() const { return instabuild.value_or(g.gameMode == 1); }
    bool usingItem() const { return usingHand >= 0; }
    int usedHand() const { return usingHand; }
    int useRemaining() const { return remaining; }
    int useDuration() const { return duration; }
    int useChargeDuration() const { return chargeTicks; }
    const HitResult& brushed() const { return brushHit; }
    float speedMultiplier() const;
    bool canSprint() const;
    bool destroying() const { return breaking; }
    void stopDestroy(const Send& send, const Notify& notify = {});
#if MC >= 260400
    void cancelUse(const Send& send);  // 일시 정지하면 먹던 것, 당기던 활을 그만둔다 (LocalPlayer.cancelUsingItem)
#endif
    float destroyProgress() const { return progress; }
    int destroyStage() const { return progress > 0 ? int(progress * 10) : -1; }
    int sequence() const { return seq; }
    int rightClickDelay() const { return delay; }
    std::pair<float, float> attackGauge(const Entity& player) const {
        const float ticks = float(20.0 / player.attribute("minecraft:attack_speed", 4));
        return {std::clamp(float(attackTicks()) / ticks, 0.0f, 1.0f), ticks};
    }
    int attackTicks() const { return charge; }  // 마지막으로 때리거나 무기를 바꾼 뒤의 틱
    int swapTicks() const { return swapTime; }
    int missTime() const { return miss; }
    float destroyStep(int state, bool submerged) const;

private:
    friend struct InteractionCheck;
    enum Result { Pass, Swing, Consume, Fail, Server };
    static bool success(Result r) { return r==Swing || r==Consume || r==Server; }
    bool mayBuild() const { return g.gameMode==0 || g.gameMode==1; }
    bool invulnerable() const { return immune.value_or(g.gameMode==1 || g.spectator()); }
    int itemId(const ItemStack& s) const;
    std::vector<int> itemIndex;
    std::optional<bool> immune;
    LegacyRandom placementRandom{42};
    std::vector<std::array<int,8>> entityUse, entityItems, blockUse, blockItems, blockStates, placeItems, placeStates, placeBlocks;
    struct Growth { int lockedUntil=0, tadpoleAge=0; bool persistent=false; };
    std::map<int,Growth> growth;
    std::map<int,int> useLeashes, weaknessUntil, cartFuel;
    std::map<int,Nbt> useStew, stewEffects;
    int entityTagRevision=-1, blockTagRevision=-1;
    void entityUsePacket(const Packet& p);
    using Use = InteractionEvent::Use;
    Result interactEntity(int hand, Entity& e, const HitResult& hit, bool sneak, bool creative, bool master, InteractionEvent& feedback);
    Result useBlock(int hand, const HitResult& hit, bool sneak, bool creative, bool master, InteractionEvent& feedback);
    Result placeBlock(int hand, const HitResult& hit, bool sneak, bool creative, bool master, BlockPos& placedPos);
    bool canPlaceBlock(int hand, const HitResult& hit, bool sneak) const;
    int placementItem(int hand, const HitResult& hit, bool sneak, BlockPos& p) const;
    bool replaceable(int state, int item, const HitResult& hit, bool sneak, bool direct) const;
    int wireState(BlockPos p, int wire, bool dot) const;
    int wireSide(BlockPos p, int d) const;  // 0 끊김, 1 옆, 2 위
    int refreshedState(BlockPos p, int state, int changedFace = -1, int by = 0) const;  // by: 바뀐 옆 칸의 상태
    void nudgeNeighbours(BlockPos p, int old, int state, bool immediate, int limit);
    void oreParticles(BlockPos p);
    int attackState(int state) const;
    bool survivesDrain(BlockPos p, int state) const;
    HitResult brushHit;
    bool brushTarget();
    bool hasAmmo(bool crossbow) const;
    void releaseUse(bool creative, const Notify& notify);
    bool canSpawnEgg(const ItemStack& stack) const;
    bool peaceful=false;
    std::vector<unsigned char> eggTypes;
    struct LiquidRule { int flags=0, fill=0, drain=0, filled=0; };
    std::vector<LiquidRule> liquidRules;
    Result spawnItem(int hand, const HitResult& hit, bool sneak, bool creative, int kind);
    Result applyItem(int hand, int id, const HitResult& hit, bool sneak, bool creative, bool master, BlockPos& placed, InteractionEvent& feedback);
    Result airItem(int hand, int id, bool sneak, bool creative, bool master, InteractionEvent& feedback);
    HitResult itemRay(RayFluid fluid) const;
    void exchangeItem(int hand, ItemStack result, bool creative);
    void initItems(const std::filesystem::path& data);
    void initSpawn(const std::filesystem::path& data);
    std::vector<int> spawnFlags, spawnStates;
    std::vector<int> waxed;
    std::vector<std::pair<std::int64_t,int>>* predictions=nullptr;  // 검사용: 직접 바꾼 칸. 그 때문에 이어진 모양이 바뀐 이웃은 nudged 에
    std::vector<std::int64_t>* nudged=nullptr;
    int useTrace=0;
    void initBlockUse(const std::filesystem::path& data);
    void initFireUse();
    int fireTagRevision=-1;
    int placementTagRevision=-1;
    std::array<std::uint64_t,5> placementFluids{};
    std::array<int,33> fireStates{};
    Result plantOrFire(int hand, const HitResult& hit, bool creative, int kind, InteractionEvent& feedback);
    void initPlaceUse(const std::filesystem::path& data);
    void initEntityUse(const std::filesystem::path& data);
    struct BlockRule { bool master = false, editor = false; std::array<int,48> placement{}; int pickupSound = -1; };
    struct StateRule { int fluid = 0, action = 0, after = 0, waxNeighbor = -1; std::string props; };
    struct ItemRule {
        int ticks=0, action=0, consumed=0, kind=0, liquid=0;
        bool holds=false, enabled=true;
        int emptySound=-1;
        std::string name;
    };
    struct Pending { int sequence, state; Double3 player; };
    std::optional<BlockPos> checkedBlock;
    bool allowedAttack = true, userMining = false;
    Game& g;
    std::vector<BlockRule> blocks;
    std::vector<StateRule> states;
    std::vector<ItemRule> items;
    std::vector<std::array<int,4>> entityActions;
    std::optional<bool> instabuild;
    std::map<std::int64_t,Pending> pending;
    int epoch = -1, seq = 0, teleport = -1;
    int delay = 0, miss = 0, destroyDelay = 0, direction = -1, charge = 0, swapTime = 0;
    bool breaking = false, busy = false;
    float progress = 0;
    BlockPos digging{-1,-1,-1};
    ItemStack tool, used;
    int usingHand = -1, remaining = 0, duration = 0, chargeTicks = 25;
    std::string lastItem;

    void reset(bool newWorld);
    static constexpr int kAlone = -1;  // 이웃을 건드리지 않는 predict (Block.UPDATE_KNOWN_SHAPE)
    void predict(BlockPos p, int state, bool immediate = false, int limit = 512);
    void acknowledge(int n);
    bool obstructed(BlockPos p, int state, bool playerOnly) const;
    bool matches(const Nbt& set, int block) const;
    bool adventure(const ItemStack& stack, BlockPos pos, bool destroy) const;
    int property(int state, const std::string& key, const std::string& value) const;
    int transformed(ItemStack& held, BlockPos p, int face, bool creative, InteractionEvent& feedback) const;
    Result bucket(int hand, bool creative, bool sneak, InteractionEvent& feedback);
    bool sameTarget(BlockPos pos) const;
    bool underWater() const;
    void stopUsing();
    void beginUse(int hand);
    void consume(int hand, bool creative);
    void afterUse(const ItemStack& before, ItemStack& held, bool creative);
    struct Tick;
};

}  // namespace mc
