#include "interaction.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mc {
namespace {

bool overlap(const Box& a, const Box& b) {
    // Shapes.joinIsNotEmpty 에서는 이보다 가까운 두 경계를 같은 평면으로 본다.
    for (int i = 0; i < 3; i++)
        if (a.min[i] + 1e-7 >= b.max[i] || b.min[i] + 1e-7 >= a.max[i] || b.max[i] - b.min[i] < 1e-7) return false;
    return true;
}

double waterTop(const Game& game, int x, int y, int z, bool camera) {
    const auto& f = game.blocks[game.world.block(x, y, z)];
    if (!RayContext::water(game, f)) return -std::numeric_limits<double>::max();
    const auto& above = game.blocks[game.world.block(x, y + 1, z)];
    const bool full = above.fluid == f.fluid || (camera && f.is(BlockFacts::FluidSource) && (above.sturdy & 1));
    return double(y) + (full ? 1.0 : double(f.fluidHeight));
}

bool sunk(const Game& game, const Box& boat) {
    const double top = boat.max[1] + 0.001;
    for (int x = mth::floor(boat.min[0]); x < boat.max[0]; x++)
        for (int y = mth::floor(boat.max[1]); y < top; y++)
            for (int z = mth::floor(boat.min[2]); z < boat.max[2]; z++)
                if (top < waterTop(game, x, y, z, false)) return true;
    return false;
}

}  // namespace

bool Interaction::obstructed(BlockPos p, int state, bool playerOnly) const {
    const Entity* me = g.entities.find(g.playerId);
    if (!me) return false;
    const auto& block = g.blocks[state];
    // 일반 블록은 정해진 상자를 그대로 읽고 비계·가루눈처럼 상황에 따라 달라질 때만 계산한다.
    std::vector<Box> dynamic;
    if (block.is(BlockFacts::DynamicShape) || block.shapeOffset) {
        RayContext context{inventory.hand().item, me->pos[1]};
        if (playerOnly) {
            const auto* flags = me->get<int>(entityField("Entity.DATA_SHARED_FLAGS_ID"));
            context.descending = flags && (*flags & 2);
            context.leatherBoots = inventory.item(36).item == "minecraft:leather_boots"
                || g.registries.tagged("minecraft:entity_type", "powder_snow_walkable_mobs", me->type);
        }
        dynamic = context.collision(g.blocks, p, state, !playerOnly);
        if (dynamic.empty()) return false;
    }
    const auto& shape = dynamic.empty() ? g.blocks.shape(block.collision) : dynamic;
    if (shape.empty()) return false;
    auto touches = [&](const Entity& e) {
        const Box body = entityBox(e);
        return std::any_of(shape.begin(), shape.end(), [&](const Box& b) {
            if (!dynamic.empty()) return overlap(b, body);
            Box moved{{b.min[0] + p.x, b.min[1] + p.y, b.min[2] + p.z},
                      {b.max[0] + p.x, b.max[1] + p.y, b.max[2] + p.z}};
            return overlap(moved, body);
        });
    };
    // 서버의 원상 복구는 내 몸만 검사한다. 놓을 때는 탑승한 것까지 모두 본다.
    if (playerOnly) return touches(*me);
    bool blocked = false;
    g.entities.each([&](const Entity& e) {
        if (!blocked && RayContext::blocksBuilding(g, e) && touches(e)) blocked = true;
    });
    return blocked;
}

bool Interaction::underWater() const {
    const auto* me = g.entities.find(g.playerId);
    if (!me) return false;
    const auto eye = eyePosition(*me);
    Box b = entityBox(*me);
    for (int i = 0; i < 3; i++) b.min[i] += 0.001, b.max[i] -= 0.001;
    if (const auto* vehicle = g.entities.find(me->vehicle)) {
        const auto& name = entityType(vehicle->type).name;
        if (name.size() >= 4 && (name.compare(name.size() - 4, 4, "boat") == 0 || name.compare(name.size() - 4, 4, "raft") == 0)) {
            const auto boat = entityBox(*vehicle);
            if (!sunk(g, boat)) b.min[1] = std::max(b.min[1], boat.max[1]);
            if (b.min[1] >= b.max[1]) return false;
        }
    }
    // EntityFluidInteraction 은 수류를 볼 이웃 청크까지 와 있어야 물속으로 친다.
    for (int x = (mth::floor(b.min[0]) - 1) >> 4; x <= (int(std::ceil(b.max[0])) >> 4); x++)
        for (int z = (mth::floor(b.min[2]) - 1) >> 4; z <= (int(std::ceil(b.max[2])) >> 4); z++)
            if (!g.world.loaded(x, z)) return false;
    const int x = mth::floor(eye[0]), z = mth::floor(eye[2]);
    for (int y = mth::floor(b.min[1]); y < b.max[1] && y <= eye[1]; y++)
        if (eye[1] <= waterTop(g, x, y, z, true)) return true;
    return false;
}

float Interaction::destroyStep(int state, bool submerged) const {
    const auto* me = g.entities.find(g.playerId);
    if (!me) return 0;
    const float hardness = g.blocks.type(state).destroyTime;
    if (hardness == -1) return 0;
    const auto& f = g.blocks[state];
    const auto& stack = inventory.hand();
    float speed = 1;
    bool correct = !f.is(BlockFacts::NeedsTool);
    if (const auto* spec = stack.component("minecraft:tool"); spec && !stack.empty()) {
        speed = float(spec->number("default_mining_speed", 1));
        bool gotSpeed = false, gotDrops = correct;
        // 첫 속도 규칙과 첫 드롭 규칙이 서로 다른 줄일 수 있다.
        if (const auto* rules = spec->find("rules")) for (const auto& rule : rules->list) {
            const auto* set = rule.find("blocks");
            if (!set || !matches(*set, f.block)) continue;
            if (const auto* s = rule.find("speed"); s && !gotSpeed) speed = float(s->number()), gotSpeed = true;
            if (const auto* d = rule.find("correct_for_drops"); d && !gotDrops) correct = d->i32() != 0, gotDrops = true;
            if (gotSpeed && gotDrops) break;
        }
    }
    auto attribute = [&](const char* name, double fallback, double limit) {
        return float(std::clamp(me->attribute(name, fallback), 0.0, limit));
    };
    auto effect = [&](const char* name) {
        const auto it = g.effects.find(name);
        return it == g.effects.end() ? 0 : it->second + 1;
    };
    if (speed > 1) speed += attribute("minecraft:mining_efficiency", 0, 1024);
    const int haste = std::max(effect("minecraft:haste"), effect("minecraft:conduit_power"));
    if (haste) speed *= 1.0f + float(haste) * 0.2f;
    if (const int fatigue = effect("minecraft:mining_fatigue")) speed *= float(std::pow(0.3, double(fatigue)));
    speed *= attribute("minecraft:block_break_speed", 1, 1024);
    if (submerged) speed *= attribute("minecraft:submerged_mining_speed", 0.2, 20);
    if (!me->onGround) speed /= 5.0f;
    return speed / hardness / (correct ? 30.0f : 100.0f);
}

}  // namespace mc
