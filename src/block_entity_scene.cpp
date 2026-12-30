#include "block_entity_scene.h"
#include "scene_look.h"
#include "gizmos.h"
#include "interaction.h"
#include "transient_blocks.h"

#include <algorithm>
#include <set>
#include <string>
#include <tuple>

namespace mc {
namespace {

Double3 center(BlockPos p) { return {p.x + 0.5, p.y + 0.5, p.z + 0.5}; }
Double3 between(const Double3& from, const Double3& to) { return {to[0] - from[0], to[1] - from[1], to[2] - from[2]}; }
double square(const Double3& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; }

// 소환기 콜백에는 위치나 변경 번호가 없다. 같은 주소에 새 NBT가 올 수 있다.
bool sameSpawn(const Nbt& a, const Nbt& b) {
    if (a.type != b.type || a.integer != b.integer || a.real != b.real || a.text != b.text || a.numbers != b.numbers ||
        a.list.size() != b.list.size() || a.fields.size() != b.fields.size()) return false;
    for (std::size_t i = 0; i < a.list.size(); ++i) if (!sameSpawn(a.list[i], b.list[i])) return false;
    for (std::size_t i = 0; i < a.fields.size(); ++i)
        if (a.fields[i].first != b.fields[i].first || !sameSpawn(a.fields[i].second, b.fields[i].second)) return false;
    return true;
}

struct SpawnerSize {
    struct Saved { Nbt tag; EntityView view; std::int64_t seen = 0; };
    const BlockEntityScene::Assets& assets;
    EntityCallbacks looks;
    std::unordered_map<const Nbt*, Saved> entries;
    EntityView* current = nullptr;
    std::int64_t clean = 0;

    void properties(EntityView& v, const Nbt& mob) const {
        const Nbt* props = nullptr;
        const char* field = nullptr;
        if (v.type == "copper_golem" || v.type == "sulfur_cube") {
            const bool golem = v.type == "copper_golem";
            field = golem ? "blockOnAntenna" : "containedBlock";
            props = v.item(golem ? "saddle" : "body").component("minecraft:block_state");
        } else {
            const char* source;
            if (v.type == "enderman") source = "carriedBlockState", field = "DATA_CARRY_STATE";
            else if (v.type == "falling_block") source = "BlockState", field = "spawnData";
            else if (v.type == "tnt") source = "block_state", field = "DATA_BLOCK_STATE_ID";
            else if (v.type.find("minecart") != v.type.npos) source = "DisplayState", field = "DATA_ID_CUSTOM_DISPLAY_BLOCK";
            else return;
            if (const auto* block = mob.find(source)) props = block->find("properties");
        }
        const int base = v.i(field);
        if (!base || !props || props->fields.empty()) return;
        const auto& type = assets.game.blocks.type(base);
        const auto& renderer = assets.drawer.blockEntities;
        // 상태 번호는 속성별 값 목록의 곱 순서다. 바뀐 속성의 차이만 더한다.
        int state = base;
        for (const auto& [key, value] : props->fields) {
            const auto def = renderer.property(base, key);
            if (def.empty() || def == value.text) continue;
            int from = -1, to = -1;
            for (int i = type.firstState; i < type.firstState + type.states && (from < 0 || to < 0); ++i) {
                const auto s = renderer.property(i, key);
                if (from < 0 && s == def) from = i;
                if (to < 0 && s == value.text) to = i;
            }
            if (from >= 0 && to >= 0) state += to - from;
        }
        if (state >= type.firstState && state < type.firstState + type.states) v.data.set(field, state);
    }

    std::array<float, 2> operator()(const Nbt& mob) {
        const auto& game = assets.game;
        const auto now = game.clocks.gameTime;
        if (now < clean || now - clean >= 200) {
            for (auto i = entries.begin(); i != entries.end();)
                i = now < clean || i->second.seen < clean ? entries.erase(i) : std::next(i);
            clean = now;
        }
        auto& slot = entries[&mob];
        if (!sameSpawn(slot.tag, mob)) {
            slot.tag = mob;
            slot.view = spawner::load(mob, game.registries, &game.blocks, assets.drawer.callbacks.language);
            properties(slot.view, mob);
        }
        slot.seen = now;
        current = &slot.view;
        return {current->width, current->height};
    }
};

}  // namespace

BlockEntityScene::BlockEntityScene(Assets assets) : a(assets), callbacks(assets.drawer.callbacks) {
    callbacks.state = [this](BlockPos p) { return a.game.world.block(p.x, p.y, p.z); };
    callbacks.light = [this](BlockPos p) { return lightAt(p); };
    callbacks.moving = [this](int state, BlockPos p, const EntityPose& pose) { a.drawer.moving.submit(*out, a.drawer, state, p, p, pose.pose); };
    callbacks.cuboid = [this](const Box& box, std::uint32_t color, bool fill, bool corner) {
        if (gizmos) gizmos->cuboid(box, color, fill, corner);
    };
    callbacks.marker = [this](BlockPos p, const Component& text) {
        if (!gizmos) return;
        auto& markers = current->markers;
        if (markerIndex == markers.size()) {
            std::u16string plain;
            for (const auto& part : flatten(text, *callbacks.language)) plain += part.text;
            const auto line = visualOrder({{{}, std::move(plain)}});
            markers.push_back(callbacks.font->prepare(line, -float(callbacks.font->width(line))/2, 0, 0xffffffff, false));
        }
        gizmos->label(a.drawer, {p.x + 0.5, p.y + 1.2, p.z + 0.5}, markers[markerIndex++], 0xffffffff, 0.16f, true);
    };
    callbacks.openness = [this](BlockPos p, float partial) {
        const Shown* s = at(p);
        if (!s) return 0.0f;
        const BlockEntityAnimation& half = animations.at(p, s->view.type);
        return mth::lerp(partial, half.prevOpen, half.open);
    };
    callbacks.portal = [this](const RenderType& sky, const gpu::Texture* second, const Bytes& vertices) {
        RenderType type = sky;
        type.second = second;
        std::vector<std::uint8_t>& to = out->submit(Features::Solid, Features::Custom).vertices(type);
        to.insert(to.end(), vertices.begin(), vertices.end());
    };
    SpawnerSize preview{a, callbacks, {}};
    preview.looks.block = [this](int state, const EntityPose& p, int l, int overlay) {
        const auto& t = callbacks.spawnSize.target<SpawnerSize>()->current->type;
        const auto context = t == "copper_golem" ? BlockDisplayContext::CopperGolem : t == "enderman" ? BlockDisplayContext::Enderman :
            t == "mooshroom" ? BlockDisplayContext::MushroomCow : t == "tnt" ? BlockDisplayContext::Tnt :
            t == "snow_golem" ? BlockDisplayContext::SnowGolem : t == "sulfur_cube" ? BlockDisplayContext::SulfurCube :
            t.find("minecart") != t.npos ? BlockDisplayContext::Minecart : BlockDisplayContext::Display;
        a.drawer.block(*out, state, p, l, overlay, context);
    };
    callbacks.spawnSize = std::move(preview);
}

BlockEntityScene::Shown* BlockEntityScene::at(BlockPos p) {
    const BlockEntity* e = a.game.world.blockEntity(p);
    const std::int64_t key = World::packed(p);
    if (!e) {
        shown.erase(key), animations.erase(p);
        return nullptr;
    }
    Shown& s = shown[key];
    if (s.revision != e->revision || s.view.type.empty()) {
        s.revision = e->revision;
        s.view.type = a.game.registries.name("minecraft:block_entity_type", e->type);
        s.view.pos = p;
        static const std::set<std::string> kLooks{"minecraft:skull", "minecraft:enchanting_table", "minecraft:conduit", "minecraft:mob_spawner", "minecraft:trial_spawner"};  // surroundings 가 다루는 것
        s.looks = kLooks.count(s.view.type) != 0;
        s.view.data = e->data;
        s.markers.clear(), s.view.sign.reset();
        animations.load(p, s.view.type, e->data);
    }
    s.view.piston = e->piston, s.view.improvedTransparency = a.options.improvedTransparency;
    s.view.state = a.game.world.block(p.x, p.y, p.z);
    return &s;
}

int BlockEntityScene::lightAt(BlockPos p) const {  // LevelRenderer.getLightCoords
    const World& w = a.game.world;
    const BlockFacts& f = a.game.blocks[w.block(p.x, p.y, p.z)];
    if (f.is(BlockFacts::Emissive)) return kFullBright;
    return std::max(w.blockLight(p.x, p.y, p.z), int(f.lightEmission)) << 4 | w.skyLight(p.x, p.y, p.z) << 20;
}

void BlockEntityScene::clear() {
    shown.clear();
    animations.clear();
    beacons.clear();
}

// 둘레를 보고 움직임을 정하는 것들 (각 BlockEntity 의 clientTick)
void BlockEntityScene::surroundings(BlockEntityAnimation& anim, const Shown& s) const {
    const World& w = a.game.world;
    const BlockPos p = s.view.pos;
    const Double3 middle = center(p);
    const BlockEntityRenderer& looks = a.drawer.blockEntities;
    auto nearest = [&](double range) -> std::optional<Double3> {  // 관전자가 아닌 가장 가까운 플레이어까지
        static const int kPlayer = a.game.registries.id("minecraft:entity_type", "player");
        std::optional<Double3> best;
        a.game.entities.eachActor([&](const Entity& e) {
            if (e.type != kPlayer) return;
            const auto info = a.game.players.find(e.uuid);
            if (info != a.game.players.end() && info->second.gameMode == 3) return;
            const Double3 d = between(middle, e.pos);
            if (square(d) < range * range && (!best || square(d) < square(*best))) best = d;
        });
        return best;
    };
    if (anim.type == "skull") {
        anim.powered = looks.property(s.view.state, "powered") == "true";
    } else if (anim.type == "enchanting_table") {
        anim.playerDelta = nearest(3);
    } else if (anim.type == "conduit") {
        if (a.game.clocks.gameTime % 40 != 0) return;
        bool wet = true;
        for (int i = 0; i < 27 && wet; i++) wet = a.game.blocks[w.block(p.x + i / 9 - 1, p.y + i / 3 % 3 - 1, p.z + i % 3 - 1)].fluid == Fluid::Water;
        int ring = 0;
        for (int x = -2; x <= 2 && wet; x++)
            for (int y = -2; y <= 2; y++)
                for (int z = -2; z <= 2; z++) {
                    const int ax = std::abs(x), ay = std::abs(y), az = std::abs(z);
                    if (ax <= 1 && ay <= 1 && az <= 1) continue;
                    if (!((x == 0 && (ay == 2 || az == 2)) || (y == 0 && (ax == 2 || az == 2)) || (z == 0 && (ax == 2 || ay == 2)))) continue;
                    ring += a.game.registries.tagged("minecraft:block", "conduit_effect_block", a.game.blocks[w.block(p.x + x, p.y + y, p.z + z)].block);
                }
        anim.active = wet && ring >= 16;
        anim.hunting = ring >= 42;
    } else if (anim.type == "mob_spawner") {
        anim.playerInRange = nearest(s.view.data.i32("RequiredPlayerRange", 16)).has_value();
        const Nbt *spawn = s.view.data.find("SpawnData"), *mob = spawn ? spawn->find("entity") : nullptr;
        anim.hasDisplayEntity = mob && !mob->string("id").empty();
    } else if (anim.type == "trial_spawner") {
        const std::string state = looks.property(s.view.state, "trial_spawner_state");
        anim.trialSpeed = state == "waiting_for_players" ? 200 : state == "active" ? 1000 : -1;
        anim.gameTime = a.game.clocks.gameTime;
    }
}

void BlockEntityScene::tick() {
    const World& w = a.game.world;
    for (const packet::BlockEvent& e : a.game.blockEvents) {
        const BlockPos p{e.position[0], e.position[1], e.position[2]};
        if (at(p)) animations.event(p, e.b0, e.b1);
    }
    const bool sweep = ++ticks % 100 == 0;  // 없어진 것을 지우는 일은 가끔만. 틱마다 할 일은 둘레를 보는 몇 종류에만 있다
    for (auto it = shown.begin(); it != shown.end();) {
        const BlockPos p = it->second.view.pos;
        const bool looks = it->second.looks;
        ++it;  // at 이 지울 수 있다
        if (!looks && !sweep) continue;
        if (Shown* s = at(p); s && s->looks) surroundings(animations.at(p, s->view.type), *s);
    }
    animations.tick();

    beacons.clear();
    const int reach = std::max(6, w.effectiveDistance(a.options.renderDistance)) + 1;  // 구조물 경계는 96칸
    for (const BlockPos p : w.globalBlockEntities())
        if (std::abs((p.x >> 4) - w.viewCenterX) <= reach && std::abs((p.z >> 4) - w.viewCenterZ) <= reach) beacons.push_back(p);
    std::sort(beacons.begin(), beacons.end(), [](BlockPos p, BlockPos q) { return std::tuple(p.x >> 4, p.z >> 4, p.y, p.z, p.x) < std::tuple(q.x >> 4, q.z >> 4, q.y, q.z, q.x); });
}

void BlockEntityScene::draw(BlockPos p, const Camera& camera, float partial, const ItemContext& level) {
    Shown* s = at(p);
    if (!s || s->frame == frame) return;  // 구역과 전역 목록에 모두 있는 것은 한 번만 그린다
    s->frame = frame;
    BlockEntityView& v = s->view;
    const Double3& eye = camera.position;
    v.origin = {float(p.x - eye[0]), float(p.y - eye[1]), float(p.z - eye[2])};
    v.camera = eye, v.cameraRotation = camera.rotation;
    v.renderDistance = a.game.world.effectiveDistance(a.options.renderDistance);
    if (!shouldRenderBlockEntity(v)) return;
    v.scoping = a.game.scoping, v.firstPerson = firstPerson;
    v.gameMaster = canSeeBoxes;
    v.light = lightAt(p);
    v.partialTick = partial, v.gameTime = a.game.clocks.gameTime;
    if (const Entity* e = a.game.cameraEntity()) v.cameraEntity = e->pos;
    v.anim = animations.at(p, v.type);
    v.itemContext = level;
    v.maxY = a.game.world.dimension().minY + a.game.world.dimension().height - 1;
    const auto crack = a.game.cracks.find(World::packed(p));
    v.breakStage = crack == a.game.cracks.end() ? -1 : crack->second;
    current = s, markerIndex = 0;
    if (out->scene) out->material = -1-out->scene->material("block",a.game.world.block(p.x,p.y,p.z));
    a.drawer.blockEntities.render(v, out, callbacks);
    out->material = 0;
}

void BlockEntityScene::submit(Features& features, const Camera& camera, float partial, const Terrain& terrain, const ItemContext& level) {
    ++frame;
    canSeeBoxes = a.game.spectator() || (a.game.permission >= 2 && (play ? play->infiniteItems() : a.game.gameMode == 1));
    out = &features;
    a.drawer.aim(features);
    callbacks.spawn = [this, &camera, &level, partial](const Nbt&, const EntityPose& pose, int light) {
        auto& preview = *callbacks.spawnSize.target<SpawnerSize>();
        EntityView& view = *preview.current;  // 바로 앞에서 크기를 잰 개체
        if (view.type.empty()) return;
        view.parent = pose, view.light = light, view.partialTick = partial;
        view.camera = camera.position, view.cameraRotation = camera.rotation;
        if (view.type == "mannequin") {
            const auto profile = view.data.lookup("DATA_PROFILE");
            static const Nbt empty;
            const auto skin = a.drawer.skins.get(profile == view.data.end() ? empty : profile->second, {}, false);
            view.skin = skin.body, view.cape = skin.cape, view.elytra = skin.elytra, view.slim = skin.slim;
        }
        preview.looks.item = [this, &level, &view](const ItemStack& item, ItemDisplayContext where, const EntityPose& p, int l, int overlay) {
            ItemContext owner = level;
            owner.owner = true, owner.living = view.data.count("DATA_HEALTH_ID") != 0;
            owner.x = view.pos[0], owner.y = view.pos[1], owner.z = view.pos[2], owner.yaw = view.bodyYaw;
            owner.entityType = "minecraft:" + view.type;
            owner.leftHanded = !view.i("DATA_PLAYER_MAIN_HAND", !(view.i("DATA_MOB_FLAGS_ID") & 2));
            owner.seed = view.id + (owner.living ? int(where) : 0);
            callbacks.drawItem(item, where, owner, p, l, overlay);
        };
        renderEntity(a.drawer.models, view, out, preview.looks);
    };
    terrain.visitBlockEntities([&](BlockPos p) { draw(p, camera, partial, level); });
    for (const BlockPos p : beacons) draw(p, camera, partial, level);
}

}  // namespace mc
