#include "raycast.h"
#include "gizmos_data.h"
#include "rows.h"

#include <algorithm>
#include <limits>

namespace mc {
namespace {

struct PickType {
    bool pickable = false;
    float radius = 0;
    bool projectile = false, living = false, obstacle = false;
    EntitySize normal, baby;
};

std::map<int, std::vector<Box>> faces, lowScaffold;
std::vector<PickType> pickTypes;

constexpr double epsilon = 1e-7, farthest = std::numeric_limits<double>::max();
constexpr int negativeFace[] = {4, 0, 2};  // X, Y, Z
constexpr Box full{{0, 0, 0}, {1, 1, 1}};

Double3 delta(Double3 to, Double3 from) { return {to[0] - from[0], to[1] - from[1], to[2] - from[2]}; }
Double3 along(Double3 p, Double3 v, double t) { return {p[0] + v[0] * t, p[1] + v[1] * t, p[2] + v[2] * t}; }
double dot(Double3 a, Double3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double distanceSq(Double3 a, Double3 b) { const auto v = delta(a, b); return dot(v, v); }
BlockPos cell(Double3 p) { return {mth::floor(p[0]), mth::floor(p[1]), mth::floor(p[2])}; }

int nearest(Double3 v) {
    int result = 2;
    float best = MC >= 260400 ? -1e38f : std::numeric_limits<float>::denorm_min();  // Direction.getApproximateNearest: 26.4 는 -무한대
    for (int i = 0; i < 6; i++) {
        const auto& d = kSteps[i];
        const float f = float(v[0]) * float(d[0]) + float(v[1]) * float(d[1]) + float(v[2]) * float(d[2]);
        if (f > best) best = f, result = i;
    }
    return result;
}

bool contains(const Box& b, Double3 p) {
    for (std::size_t i = 0; i < 3; i++) if (p[i] < b.min[i] || p[i] >= b.max[i]) return false;
    return true;
}

// 면의 모서리가 겹치면 처음 통과한 상자의 X, Y, Z 순서가 우선이다.
void intersect(const Box& b, Double3 from, Double3 diff, double& t, int& face) {
    for (std::size_t i = 0; i < 3; i++) {
        if (std::abs(diff[i]) <= epsilon) continue;
        const bool reverse = diff[i] < 0;
        const double f = ((reverse ? b.max[i] : b.min[i]) - from[i]) / diff[i];
        if (!(0 < f && f < t)) continue;
        auto inside = [&](std::size_t j) {
            const double value = from[j] + f * diff[j];
            return b.min[j] - epsilon < value && value < b.max[j] + epsilon;
        };
        if (inside((i + 1) % 3) && inside((i + 2) % 3)) t = f, face = negativeFace[i] + int(reverse);
    }
}

std::optional<Double3> intersect(const Box& b, Double3 from, Double3 to) {
    const auto diff = delta(to, from);
    double t = 1;
    int face = -1;
    intersect(b, from, diff, t, face);
    if (face < 0) return {};
    return along(from, diff, t);
}

Double3 shapeOffset(const BlockFacts& f, BlockPos p) {
    if (!f.shapeOffset) return {};
    // 첫 곱만 자바 int 에서 넘친 뒤 long 이 된다.
    auto s = std::uint64_t(std::int32_t(unsigned(p.x) * 3129871u)) ^ (std::uint64_t(p.z) * 116129781ull);
    s = (s * s * 42317861 + s * 11) >> 16;
    const auto sample = [&](int shift) { return double(float(s >> shift & 15) / 15.0f); };
    const double limit = f.maxHorizontalOffset;
    const auto side = [&](int shift) { return std::clamp((sample(shift) - 0.5) * 0.5, -limit, limit); };
    return {side(0), f.offset == 2 ? (sample(4) - 1) * f.maxVerticalOffset : 0, side(8)};
}

HitResult shapeHit(Double3 from, Double3 diff, BlockPos pos, const Box* boxes, std::size_t count, Double3 offset = {}) {
    if (!count || dot(diff, diff) < epsilon) return {};
    const auto test = along(from, diff, 0.001);
    const Double3 origin{double(pos.x), double(pos.y), double(pos.z)}, local = delta(test, origin);
    int face = -1;
    double t = 1;
    for (std::size_t n = 0; n < count; n++) {
        Box b = boxes[n];
        for (std::size_t i = 0; i < 3; i++) b.min[i] += offset[i], b.max[i] += offset[i];
        if (contains(b, local)) return {HitResult::Block, test, pos, opposite(nearest(diff)), -1, true};
        for (std::size_t i = 0; i < 3; i++) b.min[i] += origin[i], b.max[i] += origin[i];
        intersect(b, from, diff, t, face);
    }
    if (face < 0) return {};
    return {HitResult::Block, along(from, diff, t), pos, face};
}

const std::vector<Box>& localShape(const Blocks& blocks, BlockPos pos, int state, RayBlock block, const RayContext* context, bool placing) {
    const BlockFacts& f = blocks[state];
    const auto& shape = blocks.shape(block == RayBlock::Collider ? f.collision : f.outline);
    if (!context) return shape;
    const auto& name = blocks.type(state).name;
    if (block == RayBlock::Outline) {
        if ((name == "minecraft:light" || name == "minecraft:scaffolding") && name == context->held) return blocks.shape(1);
        return shape;
    }
    const bool above = context->bottom > pos.y + 1.0 - 1e-5f && !context->descending;
    if (name == "minecraft:scaffolding") {
        if (placing) return blocks.shape(0);
        if (above) return shape;
        const auto i = lowScaffold.find(state);
        return i != lowScaffold.end() && context->bottom > double(pos.y) - 1e-5f ? i->second : blocks.shape(0);
    }
    if (name == "minecraft:powder_snow" && !placing) {
        static const std::vector<Box> falling{{{0, 0, 0}, {1, 0.9f, 1}}};
        if (context->fallDistance > 2.5) return falling;
        if (above && context->leatherBoots) return blocks.shape(1);
    }
    return shape;
}

HitResult blockHit(const Game& game, BlockPos pos, Double3 from, Double3 diff, RayBlock block, RayFluid fluid, const RayContext* context) {
    const int state = game.world.block(pos.x, pos.y, pos.z);
    const BlockFacts& f = game.blocks[state];
    if (f.is(BlockFacts::Air)) return {};
    const auto& shape = localShape(game.blocks, pos, state, block, context, false);
    auto hit = shapeHit(from, diff, pos, shape.data(), shape.size(), shapeOffset(f, pos));
    const double distance = hit.type == HitResult::Miss ? farthest : distanceSq(hit.location, from);
    if (hit.type == HitResult::Block) {
        // 가마솥 안쪽처럼 실제로 맞은 위치는 그대로 두고 면만 바뀌는 모양이 있다.
        if (const auto i = faces.find(state); i != faces.end()) {
            const auto other = shapeHit(from, diff, pos, i->second.data(), i->second.size());
            if (other.type == HitResult::Block && distanceSq(other.location, from) < distance) hit.face = other.face;
        }
    }
    if (f.fluid == Fluid::None || fluid == RayFluid::None || (fluid == RayFluid::SourceOnly && !f.is(BlockFacts::FluidSource))) return hit;
    if (fluid == RayFluid::Water && !RayContext::water(game, f)) return hit;
    // FlowingFluid 는 같은 유체 상태의 모양을 처음 구할 때 위 칸을 확인해 저장한다.
    static float heights[3][2][2][10]{};
    float& height = heights[int(f.fluid)][f.is(BlockFacts::FluidSource)][f.is(BlockFacts::FluidFalling)][f.fluidAmount];
    const bool sameAbove = game.blocks[game.world.block(pos.x, pos.y + 1, pos.z)].fluid == f.fluid;
    const bool fullHeight = f.fluidAmount == 9 && sameAbove;
    if (!fullHeight && height == 0) height = sameAbove ? 1 : f.fluidHeight;
    Box liquid = full;
    if (!fullHeight) liquid.max[1] = height;
    const auto wet = shapeHit(from, diff, pos, &liquid, 1);
    return wet.type == HitResult::Block && distanceSq(wet.location, from) < distance ? wet : hit;
}

}  // namespace

void loadRaycast(const std::filesystem::path& tsv) {
    Rows in(tsv);
    if (!in) throw std::runtime_error("조준 표를 열 수 없음: " + tsv.u8string());
    faces.clear(), lowScaffold.clear(), pickTypes.clear();
    for (std::string what; in >> what;) {
        std::size_t id = 0;
        in >> id;
        if (what == "entity" || what == "baby") {
            if (id >= pickTypes.size()) pickTypes.resize(id + 1);
            PickType& t = pickTypes[id];
            if (what == "entity") in >> t.pickable >> t.radius >> t.projectile >> t.living;
            EntitySize& d = what == "entity" ? t.normal : t.baby;
            in >> d.width >> d.height >> d.eyeHeight;
        } else if (what == "obstacle") {
            in >> pickTypes.at(id).obstacle;
        } else if (what == "face" || what == "low") {
            Box& b = (what == "face" ? faces : lowScaffold)[int(id)].emplace_back();
            for (double& n : b.min) in >> n;
            for (double& n : b.max) in >> n;
        } else throw std::runtime_error("모르는 조준 표 줄: " + what);
        if (!in) throw std::runtime_error("잘못된 조준 표: " + tsv.u8string());
    }
}

Double3 viewVector(float yaw, float pitch) {
    const float x = pitch * kDegToRad, y = -yaw * kDegToRad, c = mth::cos(x);
    return {mth::sin(y) * c, -mth::sin(x), mth::cos(y) * c};
}

HitResult clip(const Game& game, Double3 from, Double3 to, RayBlock block, RayFluid fluid, const RayContext* context) {
    const Double3 diff = delta(to, from);
    if (from != to) {
        Double3 t{}, dt{};
        int sign[3], p[3];
        for (std::size_t i = 0; i < 3; i++) {
            const double start = mth::lerp(-epsilon, from[i], to[i]), end = mth::lerp(-epsilon, to[i], from[i]), d = end - start;
            p[i] = mth::floor(start);
            const double fraction = start - p[i];
            sign[i] = d == 0 ? 0 : d > 0 ? 1 : -1;
            dt[i] = d == 0 ? farthest : sign[i] / d;
            t[i] = dt[i] * (sign[i] > 0 ? 1 - fraction : fraction);
        }
        for (;;) {
            auto hit = blockHit(game, {p[0], p[1], p[2]}, from, diff, block, fluid, context);
            if (hit.type != HitResult::Miss) return hit;
            // 모서리를 지날 때는 Z, Y, X 순으로 한 축씩만 넘어간다.
            const std::size_t i = t[0] < t[1] ? (t[0] < t[2] ? 0 : 2) : (t[1] < t[2] ? 1 : 2);
            if (!(t[i] <= 1)) break;  // 좌표가 NaN 이어도 끝난다
            p[i] += sign[i], t[i] += dt[i];
        }
    }
    return {HitResult::Miss, to, cell(to), nearest(delta(from, to))};
}

namespace {

const PickType& facts(const Entity& e) { return pickTypes.at(std::size_t(e.type)); }

int metadata(const Entity& e, const char* field) {
    const int* v = e.get<int>(entityField(field));
    return v ? *v : 0;
}

bool isBaby(const Entity& e) {
    if (entityType(e.type).name == "minecraft:armor_stand") return (metadata(e, "ArmorStand.DATA_CLIENT_FLAGS") & 1) != 0;
    const auto& fields = entityType(e.type).fields;
    for (std::size_t i = 0; i < fields.size(); i++) if (fields[i].name.find(".DATA_BABY_ID") != std::string::npos) {
        const auto* v = e.get<bool>(int(i));
        return v && *v;
    }
    return false;
}

EntitySize dimensions(const Entity& e) {
    const auto& t = entityType(e.type);
    const auto& info = facts(e);
    if (t.name == "minecraft:interaction") {
        const float* w = e.get<float>(entityField("Interaction.DATA_WIDTH_ID"));
        const float* h = e.get<float>(entityField("Interaction.DATA_HEIGHT_ID"));
        if (w && h) return {*w, *h, *h * 0.85f};
    }
    if (!info.living) return info.normal;
    static const int poseId = entityField("Entity.DATA_POSE");
    const auto* pose = e.get<std::string>(poseId);
    if (pose && *pose == "sleeping") return t.size(*pose);
    EntitySize d = info.normal;
    if (pose && *pose != "standing") {
        const auto it = t.poses.find(*pose);
        if (it != t.poses.end()) d = it->second;
    }
    if (info.baby.width > 0 && isBaby(e)) d = info.baby;
    float factor = 1;
    if (t.name == "minecraft:armor_stand" && (metadata(e, "ArmorStand.DATA_CLIENT_FLAGS") & 16)) return {};
    if (t.name == "minecraft:slime" || t.name == "minecraft:magma_cube" || t.name == "minecraft:sulfur_cube")
        factor = float(metadata(e, "AbstractCubeMob.ID_SIZE"));
    if (t.name == "minecraft:phantom") factor = 1 + 0.15f * float(metadata(e, "Phantom.ID_SIZE"));
    if (t.name == "minecraft:salmon") factor = 0.5f * float(1 + std::clamp(metadata(e, "Salmon.DATA_TYPE"), 0, 2));
    if (t.name == "minecraft:pufferfish") {
        d = {t.width, t.height, t.eyeHeight};
        const int n = metadata(e, "Pufferfish.PUFF_STATE");
        factor = n == 0 ? 0.5f : n == 1 ? 0.7f : 1.0f;
    }
    const float scale = std::clamp(e.scale(), 0.0625f, 16.0f);
    return {d.width * factor * scale, d.height * factor * scale, d.eyeHeight * factor * scale};
}

Double3 currentEye(const Entity& e) {
    return {e.pos[0], e.pos[1] + dimensions(e).eyeHeight, e.pos[2]};
}

Box centered(Double3 p, Double3 size) {
    Box box{};
    for (std::size_t i = 0; i < 3; i++) box.min[i] = p[i] - size[i] / 2, box.max[i] = p[i] + size[i] / 2;
    return box;
}

Box bounds(const Entity& e, const Registries* reg) {
    const auto& name = entityType(e.type).name;
    if (name == "minecraft:item_frame" || name == "minecraft:glow_item_frame" || name == "minecraft:painting") {
        const int dir = std::clamp(e.spawnData, 0, 5);
        const Double3& center = e.pos;  // Entities 가 이미 벽에 붙인 가운데로 옮겨 두었다
        Double3 size{};
        if (name == "minecraft:painting") {
            const int key = entityField("Painting.DATA_PAINTING_VARIANT_ID");
            const Nbt* variant = e.get<Nbt>(key);
            if (const auto* id = e.get<std::string>(key); reg && id)
                variant = reg->value("minecraft:painting_variant", reg->id("minecraft:painting_variant", *id));
            const int w = variant ? variant->i32("width", 1) : 1, h = variant ? variant->i32("height", 1) : 1;
            size = {double(w), double(h), double(w)};
        } else {
            const auto* item = e.get<ItemStack>(entityField("ItemFrame.DATA_ITEM"));
            size.fill(item && item->component("minecraft:map_id") ? 1.0 : 0.75);
        }
        size[dir < 2 ? 1 : dir < 4 ? 2 : 0] = 0.0625;
        return centered(center, size);
    }
    const auto d = dimensions(e);
    const double w = std::abs(d.width) / 2, h = d.height;
    Double3 p = e.pos;
    if (name == "minecraft:leash_knot") p = {std::floor(p[0]) + 0.5, std::floor(p[1]) + 0.375, std::floor(p[2]) + 0.5};
    Box b{{p[0] - w, p[1] + std::min(0.0, h), p[2] - w}, {p[0] + w, p[1] + std::max(0.0, h), p[2] + w}};
    if (name == "minecraft:shulker") {
        const int side = opposite(std::clamp(metadata(e, "Shulker.DATA_ATTACH_FACE_ID"), 0, 5));
        const float open = float(metadata(e, "Shulker.DATA_PEEK_ID")) * 0.01f;
        const double peek = 0.5f - mth::sin((0.5f + open) * kPi) * 0.5f;
        for (int i = 0; i < 3; i++) {
            const double v = kSteps[side][i] * peek * d.width;
            (v < 0 ? b.min : b.max)[i] += v;
        }
    }
    return b;
}

double entityRange(const Entity& e) { return std::clamp(e.attribute("minecraft:entity_interaction_range", 3), 0.0, 64.0); }

int gameMode(const Game& game, const Entity& e) {
    if (e.id == game.playerId) return std::max(0, game.listedMode());  // 목록에 없어도 플레이어다 (AttackRange.effectiveMaxRange)
    if (entityType(e.type).name != "minecraft:player") return -1;
    const auto* info = game.infoOf(e);
    return info ? info->gameMode : 0;
}

struct AttackRange {
    float min, max, margin;
    AttackRange(const Nbt& n, int mode) {
        const float scale = mode < 0 ? float(n.number("mob_factor", 1)) : 1;
        min = float(n.number(mode == 1 ? "min_creative_reach" : "min_reach")) * scale;
        max = float(mode == 1 ? n.number("max_creative_reach", 5) : n.number("max_reach", 3)) * scale;
        margin = float(n.number("hitbox_margin", 0.3f));
    }
};

Box expanded(Box box, Double3 movement, double pad) {
    for (std::size_t i = 0; i < 3; i++) {
        box.min[i] += std::min(0.0, movement[i]);
        box.max[i] += std::max(0.0, movement[i]);
        box.min[i] -= pad, box.max[i] += pad;
    }
    return box;
}

struct Target {
    std::int64_t section;
    const Entity* entity;
    Box box;
    double radius;
    int id;
    std::size_t order;
};

const std::vector<Target>& candidates(const Game& game, const Entity& source, const Box& area) {
    thread_local std::vector<Target> result;
    result.clear();
    auto add = [&](std::int64_t section, const Entity& e, const Box& b, double radius, int id) {
        for (int i = 0; i < 3; i++) if (b.max[i] <= area.min[i] || b.min[i] >= area.max[i]) return;
        result.push_back({section, &e, b, radius, id, result.size()});
    };
    const SectionPos lo{mth::floor(area.min[0] - 2) >> 4, mth::floor(area.min[1] - 4) >> 4, mth::floor(area.min[2] - 2) >> 4};
    const SectionPos hi{mth::floor(area.max[0] + 2) >> 4, mth::floor(area.max[1]) >> 4, mth::floor(area.max[2] + 2) >> 4};
    game.entities.eachActor([&](const Entity& e) {
        if (&e == &source) return;
        if (e.dragon) {  // 부위는 본체 구역과 무관하게 마지막에 검사한다.
            for (int i = 0; i < 8; ++i) {
                const auto& p = e.dragon->pos[i];
                const double w = gizmo_data::partSize[i][0] * 0.5, h = gizmo_data::partSize[i][1];
                const Box box{{p[0]-w,p[1],p[2]-w},{p[0]+w,p[1]+h,p[2]+w}};
                add(std::numeric_limits<std::int64_t>::max(), e, box, 0, int(unsigned(e.id) + 1 + unsigned(i)));
            }
            return;
        }
        const auto p = cell(e.pos);
        const SectionPos section{p.x >> 4, p.y >> 4, p.z >> 4};
        if (section.x < lo.x || section.x > hi.x || section.y < lo.y || section.y > hi.y || section.z < lo.z || section.z > hi.z) return;
        const auto& t = facts(e);
        double radius = t.radius;
        if (t.projectile) {
            if (entityType(e.type).name != "minecraft:shulker_bullet") {
                const auto* tag = game.registries.tag("minecraft:entity_type", "redirectable_projectile");
                if (!(tag ? tag->count(e.type) != 0 : t.pickable)) return;
                const auto* grounded = e.get<bool>(entityField("AbstractArrow.IN_GROUND"));
                if (grounded && *grounded) return;
            }
            radius = 1;
        } else if (!t.pickable || gameMode(game, e) == 3) return;
        if (entityType(e.type).name == "minecraft:armor_stand" && (metadata(e, "ArmorStand.DATA_CLIENT_FLAGS") & 16)) return;
        add(section.node(), e, bounds(e, &game.registries), radius, e.id);
    });
    // 같은 거리는 EntitySectionStorage 의 구역 순서, 그 안에서는 등장 순서다.
    std::sort(result.begin(), result.end(), [](const Target& a, const Target& b) {
        return a.section == b.section ? a.order < b.order : a.section < b.section;
    });
    return result;
}

HitResult filtered(const HitResult& hit, Double3 eye, double range) {
    if (distanceSq(hit.location, eye) < range * range) return hit;
    return {HitResult::Miss, hit.location, cell(hit.location), nearest(delta(hit.location, eye))};
}

HitResult withBorder(const Game& game, Double3 from, Double3 to, const RayContext& context) {
    auto hit = clip(game, from, to, RayBlock::Outline, RayFluid::None, &context);
    const auto [west, east, north, south] = game.border.edges(1);
    auto within = [&](Double3 v) { return v[0] >= west && v[0] < east && v[2] >= north && v[2] < south; };
    if (within(from) && !within(hit.location)) {
        auto p = hit.location;
        p[0] = std::clamp(p[0], west, east - 1e-5f);
        p[2] = std::clamp(p[2], north, south - 1e-5f);
        return {HitResult::Block, p, cell(p), nearest(delta(hit.location, from)), -1, false, true};
    }
    return hit;
}

HitResult rangedPick(const Game& game, const Entity& source, Double3 eye, const AttackRange& range, const RayContext& context) {
    // 사거리 구성요소는 현재 머리 방향과 속도를 쓴다. 보간된 눈은 거리 비교에만 쓴다.
    const auto look = viewVector(facts(source).living ? source.headYRot : source.yRot, source.xRot);
    const auto origin = currentEye(source), from = along(origin, look, range.min);
    auto to = along(origin, look, range.max + std::max(0.0, dot(source.motion, look)));
    auto result = withBorder(game, origin, to, context);
    if (result.type == HitResult::Block) {
        to = result.location;
        if (distanceSq(origin, to) < distanceSq(origin, from)) return result;
    }
    double best = farthest;
    const Box start = centered(from, {range.margin, range.margin, range.margin});
    for (const auto& target : candidates(game, source, expanded(start, delta(to, from), 1))) {
        const auto& b = target.box;
        auto point = contains(b, from) ? std::optional<Double3>(from) : intersect(b, from, to);
        if (!point && range.margin > 0) {
            const auto outside = intersect(expanded(b, {}, range.margin), from, to);
            if (!outside) continue;
            Double3 center{};
            for (std::size_t i = 0; i < 3; i++) center[i] = mth::lerp(0.5, b.min[i], b.max[i]);
            // 여유 폭에만 걸리면 표면까지 다시 쏴서 중간 벽을 확인한다.
            const auto wall = withBorder(game, *outside, center, context);
            point = intersect(b, *outside, wall.location);
        }
        if (!point) continue;
        const double d = distanceSq(eye, *point);
        if (d < best) best = d, result = {HitResult::Entity, *point, {}, 0, target.id};
    }
    return result;
}

}  // namespace

Double3 eyePosition(const Entity& e, float partial) {
    auto p = e.at(partial);
    p[1] += dimensions(e).eyeHeight;
    return p;
}

Box entityBox(const Entity& e) { return bounds(e, nullptr); }

std::vector<Box> RayContext::collision(const Blocks& blocks, BlockPos pos, int state, bool placing) const {
    auto boxes = localShape(blocks, pos, state, RayBlock::Collider, this, placing);
    const auto offset = shapeOffset(blocks[state], pos);
    const int p[] = {pos.x, pos.y, pos.z};
    for (auto& b : boxes) for (std::size_t i = 0; i < 3; i++) {
        b.min[i] = (b.min[i] + offset[i]) + p[i];
        b.max[i] = (b.max[i] + offset[i]) + p[i];
    }
    return boxes;
}

bool RayContext::blocksBuilding(const Game& game, const Entity& e) {
    if (!facts(e).obstacle || gameMode(game, e) == 3) return false;
    return entityType(e.type).name != "minecraft:armor_stand" || !(metadata(e, "ArmorStand.DATA_CLIENT_FLAGS") & 16);
}

bool RayContext::water(const Game& game, const BlockFacts& f) {
    if (f.fluid == Fluid::None) return false;
    const auto* tag = game.registries.tag("minecraft:fluid", "water");
    if (!tag) return f.fluid == Fluid::Water;
    const bool source = MC >= 260400 || f.is(BlockFacts::FluidSource);  // 26.4 는 흐르는 물도 같은 유체다
    const char* id = f.fluid == Fluid::Water ? (source ? "water" : "flowing_water") : (source ? "lava" : "flowing_lava");
    return tag->count(game.registries.id("minecraft:fluid", id)) != 0;
}

Double3 interactionPosition(const Game& game, const Entity& e) {
    const auto& name = entityType(e.type).name;
    if (name != "minecraft:painting" && name != "minecraft:item_frame" && name != "minecraft:glow_item_frame" && name != "minecraft:leash_knot") return e.pos;
    const auto box = bounds(e, &game.registries);
    Double3 p{};
    for (std::size_t i = 0; i < 3; i++) p[i] = mth::lerp(0.5, box.min[i], box.max[i]);
    if (name == "minecraft:leash_knot") p[1] = box.min[1];
    return p;
}

bool withinEntityReach(const Game& game, const Entity& target) {
    const Entity* me = game.entities.find(game.playerId);
    if (!me) return false;
    const auto eye = currentEye(*me);
    const Box box = bounds(target, &game.registries);
    Double3 p{};
    for (std::size_t i = 0; i < 3; i++) p[i] = std::clamp(eye[i], box.min[i], box.max[i]);
    const double r = entityRange(*me);
    return distanceSq(eye, p) < r * r;
}

bool withinAttackReach(const Game& game, const ItemStack& weapon, Double3 hit) {
    const Nbt* n = weapon.component("minecraft:attack_range");
    const Entity* me = game.entities.find(game.playerId);
    if (!me) return false;
    if (!n || weapon.empty()) return true;
    const AttackRange range(*n, std::max(0, game.listedMode()));
    const double d = std::sqrt(distanceSq(currentEye(*me), hit));
    return d >= range.min - range.margin && d <= range.max + range.margin;
}

HitResult looking(const Game& game, const Entity& source, std::string_view held, double range, RayFluid fluid) {
    const bool own = source.id == game.playerId && !source.rides();  // LocalPlayer.getViewXRot: 내가 걸을 때는 늘 지금의 고개다
    const bool head = source.id != game.playerId && facts(source).living;
    const auto from = eyePosition(source, 0);
    RayContext context{source.id == game.playerId ? held : std::string_view{}, source.pos[1]};
    if (const auto item = source.equipment.find("mainhand"); item != source.equipment.end()) context.held = item->second.item;
    return clip(game, from, along(from, viewVector(own ? source.yRot : head ? source.oldHeadYRot : source.oldYRot, own ? source.xRot : source.oldXRot), range), RayBlock::Outline, fluid, &context);
}

HitResult pick(const Game& game, const ItemStack& active, float partial) {
    const Entity* me = game.entities.find(game.playerId);
    if (!me) return {};
    const Entity& source = game.cameraEntity() ? *game.cameraEntity() : *me;
    const auto from = eyePosition(source, partial);
    const double blocks = std::clamp(me->attribute("minecraft:block_interaction_range", 4.5), 0.0, 64.0), entities = entityRange(*me);
    RayContext context{active.item, source.pos[1]};
    if (const auto item = source.equipment.find("mainhand"); item != source.equipment.end()) context.held = item->second.item;
    if (const Nbt* range = active.component("minecraft:attack_range"); range && !active.empty() && !game.ghost()) {
        auto hit = rangedPick(game, source, from, AttackRange(*range, gameMode(game, source)), context);
        if (hit.type == HitResult::Block) hit = filtered(hit, from, blocks);
        if (hit.type != HitResult::Miss) return hit;
    }
    const bool head = &source != me && facts(source).living;
    const float yaw = head ? (partial == 1 ? source.headYRot : mth::rotLerp(partial, source.oldHeadYRot, source.headYRot)) : source.yaw(partial);
    const auto direction = viewVector(yaw, source.pitch(partial));
    double reach = std::max(blocks, entities), best = reach * reach;
    const auto block = clip(game, from, along(from, direction, reach), RayBlock::Outline, RayFluid::None, &context);
    const double limit = distanceSq(block.location, from);
    if (block.type == HitResult::Block) best = limit, reach = std::sqrt(limit);
    const auto to = along(from, direction, reach);
    const int vehicle = game.entities.root(source);
    HitResult hit;
    for (const auto& target : candidates(game, source, expanded(entityBox(source), along({}, direction, reach), 1))) {
        const auto& e = *target.entity;
        const Box b = expanded(target.box, {}, target.radius);
        const auto point = intersect(b, from, to);
        if (contains(b, from)) {
            if (entityType(e.type).name == "minecraft:sulfur_cube") {
                const auto body = e.equipment.find("body");
                if (body != e.equipment.end() && !body->second.empty()) continue;
            }
            hit = {HitResult::Entity, point.value_or(from), {}, 0, target.id};
            best = 0;
        } else if (point) {
            const double d = distanceSq(from, *point);
            if (!(d < best || best == 0)) continue;
            if (e.dragon || game.entities.root(e) != vehicle) best = d;
            else if (best != 0) continue;
            hit = {HitResult::Entity, *point, {}, 0, target.id};
        }
    }
    if (hit.type == HitResult::Entity && distanceSq(hit.location, from) < limit) return filtered(hit, from, entities);
    return filtered(block, from, blocks);
}

HitResult across(const Game& game, Double3 from, Double3 to) {
    static const Entity nobody{};
    HitResult hit;
    double best = farthest;
    for (const auto& target : candidates(game, nobody, expanded(centered(from, {}), delta(to, from), 1))) {
        const Box b = expanded(target.box, {}, target.radius);
        if (contains(b, from)) continue;
        if (const auto point = intersect(b, from, to)) if (const double d = distanceSq(from, *point); d < best) best = d, hit = {HitResult::Entity, *point, {}, 0, target.id};
    }
    return hit;
}

}  // namespace mc
