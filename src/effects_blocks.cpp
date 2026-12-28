#include "game.h"
#include "particles.h"

#include <algorithm>
#include <limits>

namespace mc::effect_blocks {
int uuidOf(const Nbt&, const Entities&);

namespace {

struct Emitters {
    int campfire, spawner, vault, conduit, sulfur;
    explicit Emitters(const Registries& reg) {
        const auto id = [&](const char* name) { return reg.id("minecraft:block_entity_type",name); };
        campfire = id("campfire");
        spawner = id("mob_spawner");
        vault = id("vault");
        conduit = id("conduit");
        sulfur = id("potent_sulfur");
    }
};

bool hasItem(const Nbt& stack) {
    const auto* id = stack.find("id");
    return id && !id->text.empty() && id->text != "minecraft:air" && id->text != "air" && stack.i32("count",1) > 0;
}

void conduitFrame(const Game& game, BlockPos at, ParticleEngine::BlockTick& tick) {
    tick.frame.clear();
    tick.active = false;
    const auto cell = [&](int x, int y, int z) -> const BlockFacts& {
        return game.blocks[game.world.block(at.x+x,at.y+y,at.z+z)];
    };
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
            for (int z = -1; z <= 1; ++z)
                if (cell(x,y,z).fluid != Fluid::Water) return;
    const auto* blocks = game.registries.tag("minecraft:block","conduit_effect_block");
    if (!blocks) return;
    // 문턱인 16개가 안 돼도 입자는 난수를 이 순서로 소비한다.
    for (int x = -2; x <= 2; ++x)
    for (int y = -2; y <= 2; ++y)
    for (int z = -2; z <= 2; ++z) {
        if (x && y && z) continue;
        if (std::max({std::abs(x),std::abs(y),std::abs(z)}) != 2) continue;
        if (blocks->count(cell(x,y,z).block)) tick.frame.push_back({at.x+x,at.y+y,at.z+z});
    }
    tick.active = tick.frame.size() >= 16;
}

}  // namespace

std::optional<std::vector<int>> vault(const Game& game, Int3 pos) {
    static const Emitters types(game.registries);
    std::vector<int> players;
    const auto* be = game.world.blockEntity({pos[0],pos[1],pos[2]});
    if (!be || be->type != types.vault) return std::nullopt;
    const auto* shared = be->data.find("shared_data");
    const auto* connected = shared ? shared->find("connected_players") : nullptr;
    if (!connected) return players;
    // UUID 목록 순서가 입자를 하나씩 뽑는 순서다.
    for (const auto& uuid : connected->list) {
        const int id = uuidOf(uuid,game.entities);
        const auto* player = game.entities.find(id);
        if (player && entityType(player->type).name == "minecraft:player" &&
            std::find(players.begin(),players.end(),id) == players.end()) players.push_back(id);
    }
    return players;
}

void update(const Game& game, const BlockEntity& be, ParticleEngine&, ParticleEngine::BlockTick& tick, bool changed) {
    static const Emitters types(game.registries);
    if (be.type == types.conduit) {
        if (tick.time % 40 == 0) conduitFrame(game,be.pos,tick);
        const auto* target = be.data.find("Target");
        if (!target) tick.target = -1;
        else if (changed || !game.entities.find(tick.target)) {
            const int id = uuidOf(*target,game.entities);
            const auto* entity = game.entities.find(id);
            static const int health = entityField("LivingEntity.DATA_HEALTH_ID");
            tick.target = entity && entity->get<float>(health) ? id : -1;
        }
    } else if (be.type == types.sulfur) {
        for (const auto& event : game.blockEvents) {
            if (event.position == Int3{be.pos.x,be.pos.y,be.pos.z} && event.block == "minecraft:potent_sulfur") tick.age = 0;
        }
    } else if (!changed) return;
    else if (be.type == types.campfire) {
        tick.slots = 0;
        if (const auto* items = be.data.find("Items")) for (const auto& stack : items->list) {
            const int slot = stack.i32("Slot") & 255;
            if (slot < 4 && hasItem(stack)) tick.slots |= 1 << slot;
        }
    } else if (be.type == types.spawner) {
        const auto* data = be.data.find("SpawnData");
        const auto* entity = data ? data->find("entity") : nullptr;
        const int range = be.data.i32("RequiredPlayerRange",16);
        tick.active = range != 0 && entity && game.registries.id("minecraft:entity_type",entity->string("id")) >= 0;
        tick.range = range < 0 ? std::numeric_limits<double>::infinity() : double(range);
    } else if (be.type == types.vault) {
        const auto* shared = be.data.find("shared_data");
        const auto* item = shared ? shared->find("display_item") : nullptr;
        tick.active = item && hasItem(*item);
        tick.range = shared ? std::abs(shared->number("connected_particles_range",4.5)) : 4.5;
        if (!tick.range) tick.range = std::numeric_limits<double>::min();
    }
}

}  // namespace mc::effect_blocks
