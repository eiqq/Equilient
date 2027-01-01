#include "game.h"
#include "entity_motion.h"
#include "physics.h"

#include "gen/packet_ids.h"

#include <algorithm>

namespace mc {
namespace {

Registries builtin(const std::filesystem::path& data, std::shared_ptr<Pack> jar) {
    Registries r(data / "registries.tsv", std::move(jar));
    loadItems(data / "item_components.tsv");
    loadEntityTypes(data / "entities.tsv", r);
    return r;
}

}  // namespace

Game::Game(const std::filesystem::path& data, std::shared_ptr<Pack> jar) : blocks(data / "blocks.tsv"), registries(builtin(data, std::move(jar))), world(registries, blocks), entities(registries), sight(data) {}

void Game::enter(const packet::SpawnInfo& info, int keep, bool newWorld) {  // ClientPacketListener.handleLogin, handleRespawn
    std::vector<EntityValue> data;
    std::map<std::string, double> attributes;
    Double3 motion{};
    float yaw = -180, pitch = 0;
    if (const Entity* me = entities.find(playerId)) {
        attributes = keep & 1 ? me->attributes : entities.baseAttributes;
        if (keep & 2) data = me->data, motion = me->motion, yaw = me->yRot, pitch = me->xRot;
    }
    lives++;
    keepInput = !data.empty();
    receivedHealth = false;
    if (newWorld) {
        epoch++;
        entities.clear();
        entities.context.bind(world, blocks);
        leashes.clear();
        weather = {};
        border = {};
        spawn = GlobalPos{info.dimension, {8,64,8}};
        const Nbt* type = registries.value("minecraft:dimension_type", world.dimension().type);
        skybox = type ? type->string("skybox", "overworld") : "overworld";
        const bool weatherHere = type && type->i32("has_skylight") && !type->i32("has_ceiling") && info.dimension != "minecraft:the_end";
        environment.emplace(registries, world.dimension().type, weatherHere, clocks, weather, tweaks);
        blockEvents.clear(), nextEvents.clear(), mining.clear(), cracks.clear();
    }
    Entity& me = entities.add(playerId, registries.id("minecraft:entity_type", "player"));
    me.uuid = myUuid;
    me.attributes = std::move(attributes);
    me.motion = motion, me.yRot = me.oldYRot = yaw, me.xRot = me.oldXRot = pitch;
    if (!data.empty()) me.data = std::move(data);
    else health = 20, food = 20;
    cameraId = playerId, dying = 0;
    playerPhysics = nullptr;
    postEffects.clear();
    gameMode = info.gameMode, previousMode = info.previousGameMode.value_or(-1);
    flat = info.flat, seaLevel = info.seaLevel;
    lastDeath = info.lastDeath;
    effects.clear();
    flySpeed = 0.05f, walkSpeed = 0.1f, flying = false;
    abilities();
}

const packet::PlayerInfo* Game::infoOf(const Entity& e) const {
    if (e.info) return e.info.get();
    if (entityType(e.type).name != "minecraft:player") return nullptr;
    const auto it = players.find(e.uuid);
    return it == players.end() ? nullptr : &it->second;
}

void Game::abilities() {
    mayFly = gameMode == 1 || gameMode == 3;
    flying = gameMode == 3 || (flying && gameMode == 1);
}

void Game::placeSelf(const packet::PlayerPosition& p) {
    using namespace packet;
    Entity* me = entities.find(playerId);
    if (!me || me->rides()) return;  // 무언가에 타고 있으면 자리를 바꾸지 않는다
    const int axis[] = {kX, kY, kZ};
    const float yaw = me->yRot, pitch = me->xRot;
    for (std::size_t i = 0; i < 3; i++) {
        const bool relative = p.relatives & axis[i];
        me->old[i] = (relative ? me->old[i] : 0) + p.change.position[i];  // 상대로 옮기면 지난 자리도 같이 옮겨 끊기지 않는다
        me->pos[i] = (relative ? me->pos[i] : 0) + p.change.position[i];
    }
    me->oldYRot = (p.relatives & kYRot ? me->oldYRot : 0) + p.change.yRot;
    me->yRot = (p.relatives & kYRot ? me->yRot : 0) + p.change.yRot;
    me->oldXRot = std::clamp((p.relatives & kXRot ? me->oldXRot : 0) + p.change.xRot, -90.0f, 90.0f);
    me->xRot = std::clamp((p.relatives & kXRot ? me->xRot : 0) + p.change.xRot, -90.0f, 90.0f);
    me->motion = p.change.velocity(me->motion, p.relatives, pitch - me->xRot, yaw - me->yRot);
    me->headYRot = me->yRot, me->oldHeadYRot = me->oldYRot;
}

void Game::handle(State state, const Packet& packet) {
    Reader r(packet.body);
    if (state == State::Configuration) {
        namespace in = packets::configuration_in;
        if (packet.id == in::POST_EFFECTS) throw ProtocolError("Cannot set player post effects before the player is created.");
        if (packet.id == in::REGISTRY_DATA) registries.collectRegistry(r);
        else if (packet.id == in::UPDATE_TAGS) registries.collectTags(r);
        else if (packet.id == in::SELECT_KNOWN_PACKS) registries.selectKnownPacks(r, replaying);
        else if (packet.id == in::FINISH_CONFIGURATION) registries.finishConfiguration(), registryEpoch++;
        else if (packet.id == in::UPDATE_ENABLED_FEATURES) {
            Registries::Features enabled{false};
            for (int n = wire::count(r); n-- > 0;) {
                const auto id = wire::id(r);
                if (id == "minecraft:vanilla") enabled.vanilla = true;
                else if (id == "minecraft:minecart_improvements") enabled.minecarts = true;
                else if (id == "minecraft:redstone_experiments") enabled.redstone = true;
                else if (id == "minecraft:trade_rebalance") enabled.trades = true;
            }
            registries.features = enabled;
            entities.context.newMinecarts = enabled.minecarts;
        }
        return;
    }
    if (state == State::Login && packet.id == packets::login_in::LOGIN_FINISHED) myUuid = r.uuid(), myName = r.utf();
    if (state != State::Play) return;
    if (packet.id == packets::play_in::START_CONFIGURATION) {
        environment.reset();
        leashes.clear();
        entities.clear();
        playerId = cameraId = entities.playerId = -1;
        postEffects.clear();
        ready = false;
        return;
    }
    if (packet.id == packets::play_in::ENTITY_EVENT) {  // LocalPlayer.handleEntityEvent
        Reader e(packet.body);
        if (e.i32() == playerId) {
            const int event = e.u8();
            if (event == 22 || event == 23) reducedDebug = event == 22;
            if (event >= 24 && event <= 28) permission = event - 24;
        }
    }
    play(packet);
    if (packet.id == packets::play_in::UPDATE_MOB_EFFECT || packet.id == packets::play_in::REMOVE_MOB_EFFECT) {
        if (auto* me = entities.find(playerId)) {
            const auto level = [&](const std::string& key) {
                const auto it = effects.find(key);
                return it == effects.end() ? 0 : it->second + 1;
            };
            const int fast = std::max(level("minecraft:haste"), level("minecraft:conduit_power"));
            me->swingModifier = fast ? -fast : 2 * level("minecraft:mining_fatigue");
        }
    }
    namespace in = packets::play_in;
    if (cameraId != playerId && (packet.id == in::SET_CAMERA || packet.id == in::PLAYER_INFO_UPDATE || packet.id == in::PLAYER_INFO_REMOVE)) {
        const Entity* e = cameraEntity();
        const packet::PlayerInfo* info = e ? infoOf(*e) : nullptr;
        watchingSpectator = info && info->gameMode == 3;
    }
    sight.handle(packet.id, Reader(packet.body), registries, playerId, epoch, &entities, cameraId);
}

void Game::play(const Packet& packet) {
    Reader r(packet.body);
    namespace in = packets::play_in;
    bool sameWorld = false;
    if (packet.id == in::RESPAWN) {
        Reader copy(packet.body);
        sameWorld = packet::Respawn::read(copy, registries).spawn.dimension == world.dimension().name;
    }
    world.prepared = packet.ready;
    world.handle(packet.id, r);
    if (leashes.handle(packet.id, r, entities)) return;
    static const int hp = entityField("LivingEntity.DATA_HEALTH_ID");
    if (entities.handle(packet.id, r)) {
        if (packet.id == in::SET_ENTITY_DATA && r.varint() == playerId)
            if (const Entity* me = entities.find(playerId)) health = motion::value<float>(*me, hp, health);
        if (cameraId != playerId && (packet.id == in::ADD_ENTITY || packet.id == in::REMOVE_ENTITIES))
            if (const Entity* seen = entities.find(cameraId); !seen || seen->life != cameraLife) cameraId = playerId;
        return;
    }
    if (border.handle(packet.id, r) || scoreboard.handle(packet.id, r, registries)) return;
    switch (packet.id) {
        case in::LOGIN: {
            const auto p = packet::Login::read(r, registries);
            playerId = entities.playerId = p.id;
            entities.profiles = &players;
            players.clear();
            playersRevision++, playersChanges++;
            reducedDebug = p.reducedDebugInfo, permission = 0, simulationDistance = p.simulationDistance;
            scoreboard = {};
            entities.baseAttributes.clear();
            enter(p.spawn, 0, true);
            break;
        }
        case in::RESPAWN: {
            const auto p = packet::Respawn::read(r, registries);
            enter(p.spawn, p.keep, !sameWorld);
            break;
        }
        case in::PLAYER_POSITION: placeSelf(packet::PlayerPosition::read(r, registries)); break;
        case in::PLAYER_LOOK_AT: {  // Entity.lookAt
            const auto p = packet::PlayerLookAt::read(r, registries);
            Entity* me = entities.find(playerId);
            const Entity* to = p.entity ? entities.find(p.entity->first) : nullptr;
            if (!me) break;
            auto eye = [](const Entity& e) { return double(motion::size(e).eyeHeight); };
            Double3 at = p.position, from = me->pos;
            if (to) {
                at = to->pos;
                if (p.entity->second == 1) at[1] += eye(*to);
            }
            if (p.fromAnchor == 1) from[1] += eye(*me);
            const double dx = at[0] - from[0], dy = at[1] - from[1], dz = at[2] - from[2], level = std::sqrt(dx * dx + dz * dz);
            me->xRot = mth::wrapDegrees(float(-(motion::atan2(dy, level) * 180.0 / double(kPi)))), me->yRot = mth::wrapDegrees(float(motion::atan2(dz, dx) * 180.0 / double(kPi)) - 90.0f);
            me->headYRot = me->oldHeadYRot = me->oldYRot = me->yRot, me->oldXRot = me->xRot;
            me->bodyYRot = me->oldBodyYRot = me->yRot;
            ++me->lookAtSerial;
            break;
        }
        case in::PLAYER_ROTATION: {
            const auto p = packet::PlayerRotation::read(r, registries);
            if (Entity* me = entities.find(playerId)) {
                me->yRot = me->headYRot = (p.relativeY ? me->yRot : 0) + p.yRot;
                me->xRot = std::clamp((p.relativeX ? me->xRot : 0) + p.xRot, -90.0f, 90.0f);
                me->oldYRot = me->oldHeadYRot = me->yRot, me->oldXRot = me->xRot;
            }
            break;
        }
        case in::SET_CAMERA: {
            const int id = packet::SetCamera::read(r, registries).id;
            if (const Entity* e = entities.find(id)) cameraId = id, cameraLife = e->life;
            break;
        }
        case in::PLAYER_ABILITIES: {
            const auto p = packet::PlayerAbilities::read(r, registries);
            flying = p.flying, mayFly = p.canFly, flySpeed = p.flyingSpeed, walkSpeed = p.walkingSpeed;
            break;
        }
        case in::SET_HEALTH: {
            const auto p = packet::SetHealth::read(r, registries);
            food = p.food;
            if (Entity* me = entities.find(playerId)) {
                const float old = motion::value<float>(*me, hp, health);
                if (receivedHealth && p.health != old) {
                    me->damageCooldown = p.health < old ? 20 : 10;
                    if (p.health < old) ++me->hurtSerial;
                }
                receivedHealth = true;
                health = std::clamp(p.health, 0.0f, float(me->attribute("minecraft:max_health", 20)));
                if (health != old) me->data[hp] = health, ++me->revision;
            }
            break;
        }
        case in::UPDATE_MOB_EFFECT: {
            const auto p = packet::UpdateMobEffect::read(r, registries);
            if (p.id == playerId) effects[p.effect] = p.amplifier;
            break;
        }
        case in::REMOVE_MOB_EFFECT: {
            const auto p = packet::RemoveMobEffect::read(r, registries);
            if (p.id == playerId) effects.erase(p.effect);
            break;
        }
        case in::SET_DEFAULT_SPAWN_POSITION: {
            spawn = packet::SetDefaultSpawnPosition::read(r, registries).position;
            const auto [west, east, north, south] = border.edges(1);
            auto& pos = spawn->pos;
            if (pos[0] < west || pos[0] >= east || pos[2] < north || pos[2] >= south) {
                const int x = mth::floor(border.centerX), z = mth::floor(border.centerZ);
                const bool valid = x >= -30000000 && z >= -30000000 && x < 30000000 && z < 30000000;
                pos = {x, valid ? world.rainHeight(x,z) : seaLevel + 1, z};
            }
            break;
        }
        case in::BLOCK_EVENT: {
            const auto& e = nextEvents.emplace_back(packet::BlockEvent::read(r, registries));
            if (e.block == "minecraft:piston" || e.block == "minecraft:sticky_piston")
                world.pistonEvent({e.position[0], e.position[1], e.position[2]}, e.b0, e.b1, e.block == "minecraft:sticky_piston");
            break;
        }
        case in::BLOCK_DESTRUCTION: {
            const auto p = packet::BlockDestruction::read(r, registries);
            destroyProgress(p.id, {p.position[0], p.position[1], p.position[2]}, p.progress);
            break;
        }
        case in::SET_TIME: clocks.setTime(r); break;
        case in::SET_SIMULATION_DISTANCE: simulationDistance = r.varint(); break;
        case in::GAME_EVENT: {
            const int event = r.u8();
            const float value = r.f32();
            if (event == 1) weather.rain = 0;
            else if (event == 2) weather.rain = 1;
            else if (event == 3) {
                const int mode = mth::floor(value + 0.5f);
                if (mode != gameMode) previousMode = std::exchange(gameMode, mode);
                abilities();
            }
            else if (event == 7) weather.rain = std::clamp(value, 0.0f, 1.0f);
            else if (event == 8) weather.thunder = std::clamp(value, 0.0f, 1.0f);
            break;
        }
        case in::POST_EFFECTS: {
            postEffects.clear();
            for (int n = r.varint(); n-- > 0;) postEffects.push_back(fullId(r.utf()));
            break;
        }
        case in::PLAYER_INFO_UPDATE: {
            auto p = packet::PlayerInfoUpdate::read(r, registries);
            using P = packet::PlayerInfoUpdate;
            playersChanges++;
            if (p.actions & (P::AddPlayer | P::UpdateGameMode)) playersRevision++;  // 핑만 바뀌었을 때는 보이는 사람 전원의 이름표를 다시 만들지 않는다
            for (auto& i : p.players) {
                if (p.actions & P::AddPlayer) {
                    const auto [at, added] = players.try_emplace(i.id);
                    if (added) at->second.id = i.id, at->second.profile = std::move(i.profile);
                }
                const auto it = players.find(i.id);
                if (it == players.end()) continue;
                packet::PlayerInfo& to = it->second;
                if (p.actions & P::UpdateGameMode) {
                    if (to.gameMode != i.gameMode && i.gameMode == 3 && i.id == myUuid)
                        if (Entity* me = entities.find(playerId)) me->motion[1] = 0;
                    to.gameMode = i.gameMode;
                }
                if (p.actions & P::UpdateListed) to.listed = i.listed;
                if (p.actions & P::UpdateLatency) to.latency = i.latency;
                if (p.actions & P::UpdateDisplayName) to.displayName = std::move(i.displayName);
                if (p.actions & P::UpdateHat) to.showHat = i.showHat;
                if (p.actions & P::UpdateListOrder) to.listOrder = i.listOrder;
            }
            break;
        }
        case in::PLAYER_INFO_REMOVE:
            playersRevision++, playersChanges++;
            for (const Uuid& id : packet::PlayerInfoRemove::read(r, registries).ids) {
                auto gone = players.extract(id);
                if (!gone) continue;
                const auto kept = std::make_shared<const packet::PlayerInfo>(std::move(gone.mapped()));
                entities.eachActor([&](const Entity& e) { if (e.uuid == id && !e.info) entities.find(e.id)->info = kept; });
            }
            break;
        case in::UPDATE_TAGS: registries.readTags(r); break;
        default: break;
    }
    if (!entities.find(cameraId)) cameraId = playerId;  // 보던 엔티티가 사라졌다
}

void Game::refreshCrack(std::int64_t pos) {
    int stage = -1;
    for (const auto& entry : mining)
        if (entry.second.pos == pos) stage = std::max(stage, entry.second.stage);
    if (stage < 0) cracks.erase(pos);
    else cracks[pos] = stage;
}

void Game::destroyProgress(int id, BlockPos pos, int stage) {
    const auto key = World::packed(pos);
    if (stage < 0 || stage >= 10) {
        const auto it = mining.find(id);
        if (it == mining.end()) return;
        const auto old = it->second.pos;
        mining.erase(it);
        refreshCrack(old);
        return;
    }
    auto [it, fresh] = mining.try_emplace(id);
    const auto old = it->second;
    it->second = {key, stage, clocks.gameTime};
    if (!fresh && old.pos != key) refreshCrack(old.pos);
    if (!fresh && old.pos == key && old.stage > stage) refreshCrack(key);
    else if (fresh || old.pos != key || old.stage != stage) {
        auto& visible = cracks[key];
        visible = std::max(visible, stage);
    }
}

float Game::targetFov() const {  // AbstractClientPlayer.getFieldOfViewModifier
    const Entity* e = cameraEntity();
    const bool local = cameraId == playerId;
    if (!e || (!local && entityType(e->type).name != "minecraft:player")) return 1;
    float target = local && flying ? 1.1f : 1.0f;
    const float walk = local ? walkSpeed : 0.1f;
    if (walk != 0) {
        static const int kFlags = entityField("Entity.DATA_SHARED_FLAGS_ID");
        static const std::string speed = "minecraft:movement_speed";
        const double sprint = local && (motion::value<int>(*e, kFlags) & 8) ? 1.0 + 0.3F : 1.0;  // 내 속성에만 달리기 보정이 빠져 있다
        target *= (float(e->attribute(speed, 0.1f) * sprint) / walk + 1) / 2;
    }
    int bow = local ? drawingBow : 0;
    bool scope = local && scoping;
    if (!local) {
        static const int use = entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS");
        const int flags = motion::value<int>(*e, use);
        if (flags & 1) {
            const auto hand = e->equipment.find(flags & 2 ? "offhand" : "mainhand");
            if (hand != e->equipment.end()) {
                if (hand->second.item == "minecraft:bow") bow = e->useTicks;
                scope = hand->second.item == "minecraft:spyglass";
            }
        }
    }
    if (bow > 0) {
        const float pull = std::min(float(bow) / 20, 1.0f);
        target *= 1 - pull * pull * 0.15f;
    }
    return firstPerson && scope ? 0.1f : mth::lerp(fovEffectScale, 1.0f, target);
}

void Game::cameraDeath(bool& dead, float& duration, float partial) const {
    static const int hp = entityField("LivingEntity.DATA_HEALTH_ID");
    const Entity* e = cameraEntity();
    if (cameraId == playerId) {
        dead = health <= 0;
        duration = float(dying) + partial;
    } else {
        dead = e && motion::value<float>(*e, hp, 1) <= 0;
        duration = float(e ? e->deathTime : 0) + partial;
    }
}

const EntitySize& Game::playerSize(const Entity& me) const {
    if (sizeLife != lives || sizeData != me.revision || sizeLooks != me.looks) {
        sizeLife = lives, sizeData = me.revision, sizeLooks = me.looks;
        localSize = motion::size(me);
    }
    return localSize;
}

#if MC >= 260400
bool Game::belowWorld(float partial) const {
    const Entity* me = entities.find(playerId);
    return me && me->at(partial)[1] + playerSize(*me).eyeHeight < world.dimension().minY;
}
#else
bool Game::darkDisc(float partial) const {
    const Entity* me = entities.find(playerId);
    if (!me || (playerPhysics ? playerPhysics->underWater : me->eyeInWater)) return false;
    return me->at(partial)[1] + playerSize(*me).eyeHeight < (flat ? world.dimension().minY : 63);
}
#endif

float Game::eyeTarget() const {
    const Entity* e = cameraEntity();
    if (!e) return eyeHeight;
    static const int kPose = entityField("Entity.DATA_POSE");
    static const std::string standing = "standing";
    const std::string* pose = e->get<std::string>(kPose);
    return entityType(e->type).size(pose ? *pose : standing).eyeHeight * e->scale();
}

void Game::tick() {
    if (!environment) return;
    blockEvents.swap(nextEvents);
    nextEvents.clear();
    // Camera.tick
    const float target = targetFov();
    oldFov = fov;
    fov = std::clamp(fov + (target - fov) * 0.5f, 0.1f, 1.5f);
    oldEyeHeight = eyeHeight;
    eyeHeight += (eyeTarget() - eyeHeight) * 0.5f;
    const Camera c = camera(1);
    environment->tick(c.position[0], c.position[1], c.position[2], [this](int x, int y, int z) { return world.noiseBiome(x, y, z); },
                      MC >= 260400 ? world.biome(mth::floor(c.position[0]), mth::floor(c.position[1]), mth::floor(c.position[2])) : 0);
    running_ = sight.timing.tick();
    if (ready) {
        dying = health <= 0 ? std::min(dying + 1, 20) : 0;
        if (dying == 20)
            if (Entity* me = entities.find(playerId)) me->removed = true;
    }
    entities.context.gameTime = clocks.gameTime;
    entities.tick(running_, simulationDistance);
    if (!entities.find(cameraId)) cameraId = playerId;  // 보던 TNT 가 터졌다
    sight.tickObserved(entities);
    if (!running_) return;
    if (const auto* me = entities.find(playerId); !ready || !me || me->removed) world.tickPistons();
    border.tick();
    clocks.tick();
    if (!mining.empty() && clocks.gameTime % 20 == 0) {
        for (auto it = mining.begin(); it != mining.end();) {
            if (clocks.gameTime - it->second.since <= 400) { ++it; continue; }
            const auto pos = it->second.pos;
            it = mining.erase(it);
            refreshCrack(pos);
        }
    }
}

void Game::see(Sight::PlayerInput in) {
    const Entity *me = entities.find(playerId), *watching = cameraEntity();
    if (!me || !environment) return;
    static const int kPose = entityField("Entity.DATA_POSE"), kFrozen = entityField("Entity.DATA_TICKS_FROZEN"), kFlags = entityField("Entity.DATA_SHARED_FLAGS_ID");
    in.removed = me->removed;
    in.eyeInWater = me->eyeInWater, in.spectator = spectator();
    if (const std::string* pose = me->get<std::string>(kPose)) in.sleeping = *pose == "sleeping";
    if (const int* v = me->get<int>(kFrozen)) in.frozenTicks = *v;
    if (const int* v = me->get<int>(kFlags)) in.invisible = *v & 0x20;
    if (in.invisible)
        if (const packet::PlayerInfo* info = infoOf(*me))
            if (const Scoreboard::Team* team = scoreboard.teamOf(info->profile.string("name"))) in.seeFriendlyInvisibles = team->seeInvisible;
    const Entity& eye = watching ? *watching : *me;
    const int x = mth::floor(eye.pos[0]), y = mth::floor(eye.pos[1] + double(eyeHeight)), z = mth::floor(eye.pos[2]);
    in.skyLight = world.skyLight(x, y, z), in.blockLight = world.blockLight(x, y, z), in.ambientLight = world.dimension().ambientLight;
    in.skyDarken = int(15.0f - environment->number("gameplay/sky_light_level", 1));
    if (skybox == "end") {
        const Nbt* type = registries.value("minecraft:dimension_type", world.dimension().type);
        const int clock = type ? registries.id("minecraft:world_clock", type->string("default_clock")) : -1;
        in.endFlashes = clock >= 0;
        if (in.endFlashes) in.clock = clocks.total(clock);
    }
    in.lightning = entities.skyFlash;
    sight.tick(in, running_);
}

Camera Game::camera(float partial) const {
    if (eyes) return eyes(partial);
    Camera c;
    const Entity* e = cameraEntity();
    if (!e) return c;
    Double3 eye = e->at(partial);
    eye[1] += mth::lerp(partial, oldEyeHeight, eyeHeight);
    const bool head = e->id != playerId && !e->display;
    c.look(eye, head ? mth::rotLerp(partial, e->oldHeadYRot, e->headYRot) : e->yaw(partial), e->pitch(partial));
    return c;
}

}  // namespace mc
