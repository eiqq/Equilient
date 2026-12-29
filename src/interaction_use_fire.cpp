#include "interaction.h"

#include <algorithm>

namespace mc {
namespace {

// 공기 중에서 판정이 달라질 수 있는 식물만 주변 칸을 더 읽는다.
enum Plant {
    Fixed, Water, AirAbove, AirBelow, Leaves, Moss, Bamboo, TallGrass, Spread, DrySpread, Pickle, Fungus, NetherRock,
    Kelp, KelpBody, KelpGrass, UpVine, UpBody, DownVine, DownBody, Dripleaf, LeafStem, SmallLeaf, HangingMoss,
    Lichen, MossCarpet, Pitcher
};
enum { PlantClass = 3, BlockTags, Ground };
enum { Flags = 3, Target = 7 };
enum { Support = 0, Waterlogged = 7 };  // 배치 표
enum { Burns = 2048, Grows = 4096, Shearable = 8192, Unlit = 16384, Shade = 32768 };
enum { Soul = 1, Flame = 2, Frame = 4, Candle = 8, Cake = 16, Soil = 32, DrySoil = 64, Coral = 128, Nylium = 256 };

BlockPos step(BlockPos p, int d) {
    return {p.x + kSteps[d][0], p.y + kSteps[d][1], p.z + kSteps[d][2]};
}

// 문이 이미 한 칸이라도 있으면 빈 틀이 아니다. 생성 자체는 서버가 한다.
template <class StateAt, class Tagged>
bool portal(const Dimension& dim, BlockPos p, StateAt state, Tagged tagged, const Blocks& blocks) {
    if (dim.name != "minecraft:overworld" && dim.name != "minecraft:the_nether") return false;
    bool touches = false;
    for (int d = 0; d < 6; ++d) touches |= tagged(state(step(p,d)), Frame);
    if (!touches) return false;
    auto empty = [&](int s) { return blocks[s].is(BlockFacts::Air) || tagged(s, Flame); };
    int bottom = std::max(dim.minY, p.y - 21);
    while (p.y > bottom && empty(state(step(p,0)))) --p.y;
    auto valid = [&](int d) {
        auto at = [&](int x, int y) { return state({p.x + x*kSteps[d][0], p.y + y, p.z + x*kSteps[d][2]}); };
        int lo = 0, hi = 0;
        while (lo > -21 && empty(at(lo-1,0))) --lo;
        while (hi < 21 && empty(at(hi+1,0))) ++hi;
        if (hi == lo || hi-lo >= 21) return false;
        for (int x = lo; x <= hi; ++x) if (!tagged(at(x,-1), Frame)) return false;
        for (int y = 0; y <= 21; ++y) {
            bool roof = tagged(at(lo,y), Frame);
            if (roof && y < 3) return false;
            for (int x = lo; x <= hi; ++x)
                if (roof ? !tagged(at(x,y), Frame) : !empty(at(x,y))) return false;
            if (roof) return true;
            if (!tagged(at(lo-1,y), Frame) || !tagged(at(hi+1,y), Frame)) return false;
        }
        return false;
    };
    return valid(4) || valid(3);
}

}  // namespace

namespace interaction_detail {
int plantClass(const std::string& cls) {
    static const std::map<std::string, Plant> kinds{
        {"GrassBlock", AirAbove}, {"BambooSaplingBlock", AirAbove}, {"NyliumBlock", AirAbove},
        {"RootedDirtBlock", AirBelow}, {"MangroveLeavesBlock", Leaves}, {"BonemealableFeaturePlacerBlock", Moss},
        {"BambooStalkBlock", Bamboo}, {"TallGrassBlock", TallGrass}, {"FireflyBushBlock", Spread}, {"BushBlock", Spread},
        {"TallDryGrassBlock", DrySpread}, {"SeaPickleBlock", Pickle}, {"NetherFungusBlock", Fungus}, {"NetherrackBlock", NetherRock},
        {"KelpBlock", Kelp}, {"KelpPlantBlock", KelpBody}, {"SeagrassBlock", KelpGrass},
        {"TwistingVinesBlock", UpVine}, {"TwistingVinesPlantBlock", UpBody}, {"WeepingVinesBlock", DownVine},
        {"WeepingVinesPlantBlock", DownBody}, {"BigDripleafBlock", Dripleaf}, {"BigDripleafStemBlock", LeafStem},
        {"SmallDripleafBlock", SmallLeaf}, {"HangingMossBlock", HangingMoss}, {"GlowLichenBlock", Lichen},
        {"MossyCarpetBlock", MossCarpet}, {"PitcherCropBlock", Pitcher}
    };
    auto it = kinds.find(cls);
    return it == kinds.end() ? Fixed : it->second;
}
}  // namespace interaction_detail

void Interaction::initFireUse() {
    fireStates[0] = g.blocks.defaultState("minecraft:fire");
    fireStates[32] = g.blocks.defaultState("minecraft:soul_fire");
    for (int mask = 1; mask < 32; ++mask) {
        int d = 1;
        while (!(mask & (1 << (d-1)))) ++d;
        fireStates[mask] = property(fireStates[mask & (mask-1)], wire::enumName("Direction", d), "true");
    }
    for (std::size_t i = 0; i < blockUse.size(); ++i) {
        auto& rule = blockUse[i];
        const auto& type = g.blocks.types[i];
        if (type.name == "minecraft:water") rule[PlantClass] = Water;
        if (rule[PlantClass] == Fungus)
            rule[Ground] = g.registries.id("minecraft:block", type.name == "minecraft:warped_fungus" ? "warped_nylium" : "crimson_nylium");
        for (int s = type.firstState; s < type.firstState + type.states; ++s) {
            const auto& props = states[s].props;
            auto has = [&](std::string_view value) { return props.find(value) != props.npos; };
            int flags = blockStates[s][Flags];
            int& detail = blockStates[s][Target];
            if (flags & Unlit) detail = property(s, "lit", "true");
            if (flags & Shearable) detail = property(s, "age", "25");
            if (rule[PlantClass] == Bamboo) detail = has("stage=1");
            if (rule[PlantClass] == Pitcher) detail = has("half=upper") ? -1 : int(props[props.find("age=")+4]-'0');
            if (rule[PlantClass] == Lichen || rule[PlantClass] == MossCarpet) {
                for (int d = 0; d < 6; ++d) {
                    const auto key = wire::enumName("Direction", d) + "=";
                    if (has(key+"true") || has(key+"low") || has(key+"tall")) detail |= 1 << d;
                    if (has(key+"tall")) detail |= 64 << d;
                }
                if (has("bottom=true")) detail |= 4096;
            }
        }
    }
}

Interaction::Result Interaction::plantOrFire(int hand, const HitResult& hit, bool creative, int kind, InteractionEvent& feedback) {
    auto state = [&](BlockPos q) { return g.world.block(q.x, q.y, q.z); };
    auto type = [&](int s) { return blockUse[g.blocks[s].block][PlantClass]; };
    auto tagged = [&](int s, int mask) { return (blockUse[g.blocks[s].block][BlockTags] & mask) != 0; };
    auto air = [&](int s) { return g.blocks[s].is(BlockFacts::Air); };
    const BlockPos p = hit.pos;
    const int s = state(p), flags = blockStates[s][Flags], detail = blockStates[s][Target];
    if (kind == 3) {
        if (!(flags & Shearable)) return Pass;
        feedback.use = Use::Crop;
        predict(p, detail);
        return Swing;
    }
    if (fireTagRevision != g.registries.tagRevision) {
        for (auto& row : blockUse) row[BlockTags] = 0;
        auto cache = [&](std::string_view key, int mask) {
            if (auto set = g.registries.tag("minecraft:block", key)) for (int b : *set)
                if (b >= 0 && b < int(blockUse.size())) blockUse[b][BlockTags] |= mask;
        };
        cache("soul_fire_base_blocks", Soul); cache("fire", Flame); cache("nether_portal_frame", Frame);
        cache("candles", Candle); cache("campfires", Candle); cache("candle_cakes", Cake);
        cache("supports_vegetation", Soil); cache("supports_dry_vegetation", DrySoil);
        cache("coral_blocks", Coral); cache("nylium", Nylium);
        fireTagRevision = g.registries.tagRevision;
    }
    const auto& dim = g.world.dimension();
    const auto adjacent = step(p, hit.face);
    if (kind < 2) {
        if ((flags & Unlit) && (tagged(s, Cake) || (tagged(s, Candle) && placeStates[s][Waterlogged] < 0))) {
            predict(p, detail);
        } else {
            if (!air(state(adjacent))) return Fail;
            if constexpr (MC >= 260400) if (adjacent.y < dim.minY || adjacent.y >= dim.minY + dim.height) return Fail;  // BaseFireBlock.canBePlacedAt
            const int supportState = state(step(adjacent,0));
            bool soul = tagged(supportState, Soul);
            int pattern = 0;
            if (!soul && !(g.blocks[supportState].sturdy & 2) && !(blockStates[supportState][Flags] & Burns)) {
                for (int d = 1; d < 6; ++d)
                    if (blockStates[state(step(adjacent,d))][Flags] & Burns) pattern |= 1 << (d-1);
                if (!pattern && !portal(dim, adjacent, state, tagged, g.blocks)) return Fail;
            }
            predict(adjacent, fireStates[soul ? 32 : pattern]);
            feedback.pos = adjacent;
        }
        if (kind == 0) feedback.use = Use::Ignite;  // 26.4 에서는 아무 소리도 내지 않는다
        if (kind == 1 && !creative) --inventory.hand(hand).count;
        return Swing;
    }
    const int up = state(step(p,1)), down = state(step(p,0));
    const int low = dim.minY, high = low + dim.height;
    auto inside = [&](BlockPos q) { return q.y >= low && q.y < high; };
    auto support = [&](BlockPos q, int d) { return (placeStates[state(step(q,d))][Support] & (4096 << opposite(d))) != 0; };
    auto canGrow = [&]() -> bool {
        const int plant = type(s);
        switch (plant) {
            case AirAbove: return p.y+1 < high && air(up);
            case AirBelow: return p.y > low && air(down);
            case Moss: return air(up);
            case Leaves: return air(down);
            case TallGrass: return p.y+1 < high && air(up) && tagged(down, Soil);
            case Spread: case DrySpread:
                for (int d = 2; d < 6; ++d) {
                    auto side = step(p,d);
                    if (air(state(side)) && tagged(state(step(side,0)), plant == Spread ? Soil : DrySoil)) return true;
                }
                return false;
            case Pickle: return placeStates[s][Waterlogged] > 0 && tagged(down, Coral);
            case Fungus: return p.y+1 < high && g.blocks[down].block == blockUse[g.blocks[s].block][Ground];
            case NetherRock:
                if (blockStates[up][Flags] & Shade) return false;
                for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) for (int z = -1; z <= 1; ++z)
                    if (tagged(g.world.block(p.x+x,p.y+y,p.z+z), Nylium)) return true;
                return false;
            case Bamboo: {
                int height = 1;
                BlockPos q = step(p,1);
                while (height < 16 && type(state(q)) == Bamboo) { ++height; ++q.y; }
                if (!air(state(q)) || !inside(q) || blockStates[state(step(q,0))][Target]) return false;
                for (q = step(p,0); height < 16 && type(state(q)) == Bamboo; --q.y) ++height;
                return height < 16;
            }
            case KelpGrass: return type(up) == Water;
            case KelpBody: case UpBody: case DownBody: case LeafStem: case HangingMoss:
            case Kelp: case UpVine: case DownVine: case Dripleaf: {
                int d = plant == DownBody || plant == DownVine || plant == HangingMoss ? 0 : 1;
                BlockPos q = step(p,d);
                if (plant == KelpBody || plant == UpBody || plant == DownBody || plant == LeafStem || plant == HangingMoss) {
                    while (type(state(q)) == plant) q = step(q,d);
                    if (plant != HangingMoss) {
                        int head = plant == KelpBody ? Kelp : plant == UpBody ? UpVine : plant == DownBody ? DownVine : Dripleaf;
                        if (type(state(q)) != head) return false;
                        q = step(q,d);
                    }
                }
                if (!inside(q)) return false;
                int next = state(q);
                if (plant == Kelp || plant == KelpBody) return type(next) == Water;
                if (plant == Dripleaf || plant == LeafStem) return air(next) || type(next) == Water || type(next) == SmallLeaf;
                return air(next);
            }
            case Pitcher: {
                BlockPos q = detail < 0 ? step(p,0) : p;
                int lower = state(q), age = blockStates[lower][Target];
                if (type(lower) != Pitcher || age < 0 || age >= 4 || q.y+1 >= high) return false;
                if (std::max(g.world.blockLight(q.x,q.y,q.z),g.world.skyLight(q.x,q.y,q.z)) < 8) return false;
                return age < 2 || detail < 0 || air(up) || type(up) == Pitcher;
            }
            case MossCarpet: {
                bool same = type(up) == MossCarpet;
                if (!(detail & 4096) || (same ? (blockStates[up][Target] & 4096) != 0 : !g.blocks[up].is(BlockFacts::Replaceable))) return false;
                int sides = 0;
                for (int d = 2; d < 6; ++d) if ((detail & (1 << d)) && support(step(p,1),d)) sides |= 1 << d;
                return sides && (!same || sides != blockStates[up][Target]);
            }
            case Lichen: {
                auto spread = [&](BlockPos q, int d) {
                    int old = state(q);
                    return (air(old) || (type(old) == Lichen && !(blockStates[old][Target] & (1 << d)))
                        || (type(old) == Water && g.blocks[old].is(BlockFacts::FluidSource))) && support(q,d);
                };
                for (int a = 0; a < 6; ++a) if (detail & (1 << a)) for (int b = 0; b < 6; ++b) {
                    if (a/2 == b/2 || (detail & (1 << b))) continue;
                    auto side = step(p,b);
                    if (spread(p,b) || spread(side,a) || spread(step(side,a),opposite(b))) return true;
                }
                return false;
            }
#if MC >= 260400
            case SmallLeaf: {  // SmallDripleafBlock.hasOtherHalf
                const bool upper = states[s].props.find("half=upper") != std::string::npos;
                const int half = upper ? down : up;
                return g.blocks[half].block == g.blocks[s].block && (states[half].props.find("half=upper") != std::string::npos) != upper;
            }
#endif
            default: return (flags & Grows) != 0;
        }
    };
    if (canGrow()) return Swing;
    int other = state(adjacent);
    return (g.blocks[s].sturdy & (1 << hit.face)) && type(other) == Water && g.blocks[other].fluidAmount == 8 ? Swing : Pass;
}

}  // namespace mc
