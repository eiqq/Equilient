#include "entity_extract.h"
#include "camera.h"
#include "scoreboard.h"
#include <algorithm>

namespace mc {
namespace {
void angle(EntityData& data, std::string_view field, float value) {
    auto it = data.find(field);
    auto& n = it == data.end() ? data[field] : it->second;
    n.type = Nbt::Float;
    n.real = value;
}

std::string memberId(const Uuid& id) {
    std::string s(36, '-');
    int i = 0;
    for (const auto b : id) {
        if (i == 8 || i == 13 || i == 18 || i == 23) ++i;
        s[i++] = "0123456789abcdef"[b >> 4];
        s[i++] = "0123456789abcdef"[b & 15];
    }
    return s;
}

void teams(EntityView& v, const Entity& e, const EntityExtract& c) {
    const auto& board = *c.scoreboard;
    if (v.i("teamRevision",-1) != board.revision || v.extractedRevision != v.revision) {
        const auto* team = v.type == "player" ? board.teamOf(v.name) : board.teamOf(memberId(e.uuid));
        const auto* mine = c.viewer ? board.teamOf(*c.viewer) : nullptr;
        if (team) {
            static const char* const names[] = {"always","never","hideForOtherTeams","hideForOwnTeam"};
            auto& visibility = v.data["teamVisibility"];
            visibility.type = Nbt::String;
            visibility.text = names[std::clamp(team->nameTags,0,3)];
        } else v.data.erase("teamVisibility");
        v.data.set("hasViewerTeam", mine != nullptr);
        v.data.set("allied", team && mine == team);
        v.data.set("friendlyInvisibles", team && team->seeInvisible);
        const auto color = team && team->color ? Scoreboard::rgb(*team->color) : 0xffffffu;
        v.data.set("outlineColor",v.glowing ? int(0xff000000u | color) : 0);
        v.data.set("teamRevision",board.revision);
    }
    v.seeInvisible = c.spectator || (v.i("allied") && v.i("friendlyInvisibles"));
}
}

void extractEntity(EntityView& v, const Entity& e, const EntityExtract& c) {
    if (c.camera) v.camera = c.camera->position, v.cameraRotation = c.camera->rotation;
    if (v.extractObjects || v.extractMobs || v.extractHumanoid || c.scoreboard) {
        if (c.scoreboard) teams(v,e,c);
        if (v.extractObjects) entity::extractObjects(v,e,c);
        if (v.extractMobs) entity::extractMobs(v,e,c);
        if (v.extractHumanoid) entity::extractHumanoid(v,e,c);
        v.extractedRevision = v.revision;
        v.extractedLooks = v.looks;
        v.extractedEpoch = c.registryEpoch;
    }
    if (e.dragon && c.entities) {  // EnderDragonRenderer: 회복시켜 주는 수정에서 오는 빛줄기
        const Entity* crystal = c.entities->find(e.dragon->crystal);
        const auto place = [&](const char* key, const Double3& at) {
            Nbt& n = v.data[key];
            n.type = Nbt::List, n.list.resize(3);
            for (std::size_t i = 0; i < 3; i++) n.list[i].type = Nbt::Double, n.list[i].real = at[i];
        };
        if (crystal && crystal->life == e.dragon->crystalLife) place("nearestCrystalPos", crystal->pos), place("nearestCrystalPrevPos", crystal->old), v.data.set("nearestCrystalTime", crystal->crystalTime);
        else v.data.erase("nearestCrystalPos");
    }
    if (v.riding && c.entities) {
        static const int health = entityField("LivingEntity.DATA_HEALTH_ID");
        const auto* mount = c.entities->find(e.vehicle);
        if (mount && mount->get<float>(health)) {
            angle(v.data,"vehiclePrevBodyYaw",mount->oldBodyYRot);
            angle(v.data,"vehicleBodyYaw",mount->bodyYRot);
        } else v.data.erase("vehicleBodyYaw");
    }
}
}  // namespace mc
