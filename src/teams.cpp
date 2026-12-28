#include "teams.h"

#include "game.h"

namespace mc::teams {
namespace {

using Team = Scoreboard::Team;

const Team* direct(const Game& game, const Entity& e) {
    if (entityType(e.type).name == "minecraft:player") {
        const auto it = game.players.find(e.uuid);
        if (it == game.players.end()) return nullptr;
        const auto* name = it->second.profile.find("name");
        return name ? game.scoreboard.teamOf(name->text) : nullptr;
    }
    // Scoreboard는 문자열을 키로 받으므로 UUID 버퍼만 돌려 쓴다.
    static thread_local std::string key(36, '-');
    std::size_t j = 0;
    for (std::size_t i = 0; i < e.uuid.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) ++j;
        key[j++] = "0123456789abcdef"[e.uuid[i] >> 4];
        key[j++] = "0123456789abcdef"[e.uuid[i] & 15];
    }
    return game.scoreboard.teamOf(key);
}

bool hasField(const Entity& e, int index, std::string_view name) {
    const auto& fields = entityType(e.type).fields;
    return index < int(fields.size()) && fields[index].name == name;
}

const Entity* vehicle(const Entities& world, const Entity* e) {
    for (std::size_t n = world.size(); n && e->vehicle >= 0; --n) {
        const auto* next = world.find(e->vehicle);
        if (!next) break;
        e = next;
    }
    return e;
}

}  // namespace

bool pushableBy(const Team* source, const Team* target, bool local, bool pushable, bool spectator) {
    if (!local || !pushable || spectator) return false;
    const int a = source ? source->collision : 0, b = target ? target->collision : 0;
    // 이름과 반대로 pushOwnTeam(3)은 같은 팀을, pushOtherTeams(2)는 다른 팀을 제외한다.
    const int blocked = source && source == target ? 3 : 2;
    return a != 1 && b != 1 && a != blocked && b != blocked;
}

const Team* teamOf(const Game& game, const Entity& entity) {
    if (game.scoreboard.teams.empty()) return nullptr;
    if (const auto* own = direct(game, entity)) return own;
    static const int flags = entityField("TamableAnimal.DATA_FLAGS_ID");
    static const int owner = entityField("TamableAnimal.DATA_OWNERUUID_ID");
    static const int horse = entityField("AbstractHorse.DATA_ID_FLAGS");
    static const int health = entityField("LivingEntity.DATA_HEALTH_ID");
    const int* f = entity.get<int>(flags);
    if (!f || !(*f & 4)) return nullptr;
    // 중간 주인의 팀은 보지 않는다. 순환하거나 마지막 주인이 월드에 없으면 팀이 없다.
    const auto& world = game.entities;
    const Entity* e = &entity;
    for (std::size_t n = world.size(); n && hasField(*e, owner, "TamableAnimal.DATA_OWNERUUID_ID"); --n) {
        const auto* id = e->get<Uuid>(owner);
        if (!id) return nullptr;
        const auto* me = world.find(game.playerId);
        e = me && me->uuid == *id ? me : nullptr;
        if (!e) world.each([&](const Entity& other) { if (other.uuid == *id) e = &other; });
        if (!e || e == &entity || e->removed || !e->get<float>(health)) return nullptr;
        if (hasField(*e, owner, "TamableAnimal.DATA_OWNERUUID_ID")) continue;
        // 말과 벡스의 소유 정보는 클라이언트에 동기화되지 않는다.
        if (hasField(*e, horse, "AbstractHorse.DATA_ID_FLAGS") || entityType(e->type).name == "minecraft:vex") return nullptr;
        return direct(game, *e);
    }
    return nullptr;
}

bool pushesPlayer(const Game& game, const Entity& source) {
    if (game.spectator() || game.health <= 0 || source.removed || source.id == game.playerId) return false;
    const Entity* me = game.entities.find(game.playerId);
    if (!me || me->removed || !me->passengers.empty()) return false;
    if (me->vehicle >= 0 && vehicle(game.entities, me) == vehicle(game.entities, &source)) return false;
    static const int pose = entityField("Entity.DATA_POSE");
    if (const auto* p = me->get<std::string>(pose); p && *p == "sleeping") return false;
    const auto& type = entityType(source.type).name;
    if (type == "minecraft:armor_stand" || type == "minecraft:bat" || type == "minecraft:parrot") return false;
    if (type == "minecraft:player") {
        const auto it = game.players.find(source.uuid);
        if (it != game.players.end() && it->second.gameMode == 3) return false;
    }
    if (game.scoreboard.teams.empty()) return true;
    return pushableBy(teamOf(game, source), teamOf(game, *me), true, true, false);
}

}  // namespace mc::teams
