#pragma once
#include "entity_render.h"
#include "entities.h"

namespace mc {
class Maps;
class ModelDrawer;
class ItemModels;
class Scoreboard;
struct ItemContext;
struct Camera;

struct EntityExtract {
    const World* world = nullptr;
    const Blocks* blocks = nullptr;
    const Entities* entities = nullptr;
    const Registries* registries = nullptr;
    const BlockModels* blockModels = nullptr;
    const Maps* maps = nullptr;
    const Camera* camera = nullptr;
    float lineWidth = 1, fov = 70;
    bool firstPerson = false;
    double aspect = 16.0 / 9;
    const ModelDrawer* drawer = nullptr;
    const ItemModels* itemModels = nullptr;
    const ItemContext* holder = nullptr;
    int registryEpoch = 0;
    int cameraId = -1;
    int (*light)(int,int,int) = nullptr;  // 그림이 걸린 칸의 밝기. 비워 두면 world에서 읽는다.
    // EntityScene::dress가 이미 팀을 반영했으면 비워 둔다.
    const Scoreboard* scoreboard = nullptr;
    const std::string* viewer = nullptr;
    bool spectator = false;
};

// dress가 팀과 스킨을 정하고 partialTick, camera, cameraRotation, light가 채워진 뒤 한 번.
void extractEntity(EntityView& v, const Entity& e, const EntityExtract& context);

namespace entity {
void syncObjects(EntityView&, const Entity&, bool changed);
void syncMobs(EntityView&, const Entity&, bool changed);
void syncHumanoid(EntityView&, const Entity&, bool changed);
void extractObjects(EntityView&, const Entity&, const EntityExtract&);
void extractMobs(EntityView&, const Entity&, const EntityExtract&);
void extractHumanoid(EntityView&, const Entity&, const EntityExtract&);
}
}  // namespace mc
