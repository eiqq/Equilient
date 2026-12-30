#include "entity_scene.h"
#include "entity_extract.h"
#include "entity_motion.h"
#include "scene_look.h"

#include <algorithm>
#include <cctype>

namespace mc {
namespace {

std::string text(const Uuid& id) {
    std::string s;
    for (std::size_t i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) s += '-';
        s += "0123456789abcdef"[id[i] >> 4], s += "0123456789abcdef"[id[i] & 15];
    }
    return s;
}

Nbt string(std::string s) {
    Nbt n;
    n.type = Nbt::String, n.text = std::move(s);
    return n;
}

int sharedFlags(const Entity& e) {
    static const int kFlags = entityField("Entity.DATA_SHARED_FLAGS_ID");
    const int* v = e.get<int>(kFlags);
    return v ? *v : 0;
}

bool seesSpan(const Camera& c, const Double3& from, const Double3& to, float width = 0, float height = 0) {
    Float3 low, high;
    for (int i = 0; i < 3; ++i) {
        low[i] = float(std::min(from[i], to[i]) - c.position[i]);
        high[i] = float(std::max(from[i], to[i]) - c.position[i]);
    }
    return c.sees(low[0]-width, low[1], low[2]-width, high[0]+width, high[1]+height, high[2]+width);
}

// Item.getUseDuration
int useDuration(const ItemStack& s) {
    if (const Nbt* eat = s.component("minecraft:consumable")) return int(eat->number("consume_seconds", 1.6) * 20);
    if (s.component("minecraft:blocks_attacks") || s.item == "minecraft:bow" || s.item == "minecraft:crossbow" || s.item == "minecraft:trident") return 72000;
    return s.item == "minecraft:spyglass" ? 1200 : s.item == "minecraft:brush" ? 200 : 0;
}

}  // namespace

EntityScene::EntityScene(Assets assets) : a(assets), callbacks(assets.drawer.callbacks) {
    callbacks.item = [this](const ItemStack& s, ItemDisplayContext where, const EntityPose& p, int light, int overlay) { drawItem(s, where, p, light, overlay); };
    callbacks.movingBlock = [this](int state, Int3 at, Int3 seed, const EntityPose& p) { a.drawer.moving.submit(*out, a.drawer, state, {at[0], at[1], at[2]}, {seed[0], seed[1], seed[2]}, p.pose); };
    callbacks.block = [this](int state, const EntityPose& p, int light, int overlay) {
        const bool golem = entityType(current->type).name == "minecraft:copper_golem";
        a.drawer.block(*out, state, p, light, overlay, golem ? BlockDisplayContext::CopperGolem : BlockDisplayContext::Display);
    };
    callbacks.nameTag = [this](const std::string& which, const EntityPose& p, int light, bool through, int offset) { drawTag(which == "아래" ? dressed->below : dressed->name, p, light, through, offset); };
    callbacks.paletted = [this](const std::string& base, const std::string& palette) { return std::pair<std::string, Float4>(a.textures.paletted(base, palette), {0, 0, 1, 1}); };
}

void EntityScene::tick() {
    for (auto it = views.begin(); it != views.end();) {
        const Entity* e = a.game.entities.find(it->first);
        // 같은 번호로 새로 나타난 것은 나이가 되돌아간다
        it = e && !e->display && e->age >= it->second.view.tickCount ? std::next(it) : views.erase(it);
    }
    a.game.entities.eachActor([&](const Entity& e) {
        Shown& s = views[e.id];
        EntityView& v = s.view;
        if (eyes && e.id == a.game.playerId) {
            if (a.game.ready) eyes->tickBody(v, a.game, *play);
            return;
        }
        if (v.revision < 0 || s.data != e.revision || !frozen(e)) mc::tick(v, e);  // 멈춘 동안에도 서버가 바꾼 모습은 옮긴다
    });
}

EntityScene::Tag EntityScene::tagOf(const Component& c) const {
    Tag t;
    t.text = visualOrder(flatten(c, a.language));
    t.width = a.font.width(t.text);
    return t;
}

bool EntityScene::visible(const Entity& e, const Double3& at, const Camera& camera, const Terrain& terrain, float partial, double scale) const {
    const auto section = [&] {
        const Dimension& dim = a.game.world.dimension();
        const int bx = mth::floor(e.pos[0]), by = mth::floor(e.pos[1]), bz = mth::floor(e.pos[2]);
        return by < dim.minY || by >= dim.minY + dim.height || terrain.shown(bx, by, bz);
    };
    if (!e.passengers.empty()) {
        const auto& entities = a.game.entities;
        const auto* rider = entities.find(a.game.playerId);
        for (auto left = entities.size(); left && rider && rider->vehicle >= 0; --left) {
            if (rider->vehicle == e.id) return section();
            rider = entities.find(rider->vehicle);
        }
    }
    const double dx = e.pos[0] - camera.position[0], dy = e.pos[1] - camera.position[1], dz = e.pos[2] - camera.position[2], distance = dx * dx + dy * dy + dz * dz;
    const float x = float(at[0] - camera.position[0]), y = float(at[1] - camera.position[1]), z = float(at[2] - camera.position[2]);
    if (e.display) {
        const DisplayState& d = *e.display;
        const double reach = double(d.viewRange) * 64 * scale;
        if (distance >= reach * reach) return false;
        const float w = d.width / 2 + 0.5f, h = d.height;
        if (d.width != 0 && h != 0 && !camera.sees(x - w, y - 0.5f, z - w, x + w, y + h + 0.5f, z + w)) return false;
    } else {
        const EntityType& type = entityType(e.type);
        enum Sight : std::uint8_t { Unknown, BySize, Arrow, Frame, Bolt, Near, Knot, Hook, Dragon, Guardian, Crystal, Shulker, Trident, Sniffer, HappyGhast, Cart, LoadedCart };
        static std::vector<Sight> sights;
        if (sights.size() <= std::size_t(e.type)) sights.resize(std::size_t(e.type) + 1, Unknown);
        Sight& sight = sights[std::size_t(e.type)];
        if (sight == Unknown) {
            const std::string& n = type.name;
            sight = n == "minecraft:arrow" || n == "minecraft:spectral_arrow" ? Arrow : n == "minecraft:trident" ? Trident :
                    n == "minecraft:item_frame" || n == "minecraft:glow_item_frame" ? Frame : n == "minecraft:lightning_bolt" ? Bolt :
                    n == "minecraft:fishing_bobber" ? Hook : n == "minecraft:firework_rocket" ? Near : n == "minecraft:leash_knot" ? Knot :
                    n == "minecraft:ender_dragon" ? Dragon : n == "minecraft:guardian" || n == "minecraft:elder_guardian" ? Guardian :
                    n == "minecraft:end_crystal" ? Crystal : n == "minecraft:shulker" ? Shulker : n == "minecraft:sniffer" ? Sniffer :
                    n == "minecraft:happy_ghast" ? HappyGhast : n == "minecraft:minecart" ? Cart : n.find("_minecart") != n.npos ? LoadedCart : BySize;
        }
        const auto dimensions = sight == Sniffer || sight == HappyGhast ? motion::size(e) : EntitySize{};
        const double grown = dimensions.width > 0 ? 1.0 : e.scale();
        const double w = dimensions.width > 0 ? dimensions.width : type.width * grown, h = dimensions.width > 0 ? dimensions.height : type.height * grown;
        double size = (w * 2 + h) / 3;  // AABB.getSize
        if (sight == Arrow || sight == Trident) size *= 10;
        else if (sight == Frame) size = 16;
        else if (sight == Bolt) size = 1;
        const double reach = sight == Near || sight == Hook ? 64 : sight == Knot ? 32 : size * 64 * scale;
        bool seen = distance < reach * reach;
        if (seen && sight == Hook) {
            const auto* owner = a.game.entities.find(e.spawnData);
            if (!owner || entityType(owner->type).name != "minecraft:player") return false;
        } else if (seen && sight != Bolt && sight != Dragon) {
            const float pad = sight == Trident ? 2.0f : sight == Sniffer ? 1.1f : 0.5f;
            const float half = float(w) / 2 + pad;
            float low = -pad, high = float(h) + pad;
            if (sight == HappyGhast) low -= float(h) / 2;
            if (sight == Cart || sight == LoadedCart) {
                static const int block = entityField("AbstractMinecart.DATA_ID_CUSTOM_DISPLAY_BLOCK"), offset = entityField("AbstractMinecart.DATA_ID_DISPLAY_OFFSET");
                const auto* state = e.get<int>(block);
                if (state ? !a.game.blocks[*state].is(BlockFacts::Air) : sight == LoadedCart) {
                    const float extend = float(motion::value<int>(e, offset)) * 0.75f / 16;
                    low += std::min(0.0f, extend), high += std::max(0.0f, extend);
                }
            }
            const auto body = [&](float extra) {
                return camera.sees(x-half-extra, y+low-extra, z-half-extra, x+half+extra, y+high+extra, z+half+extra);
            };
            seen = body(0) || a.game.leashes.visible(e, a.game.entities, camera, partial);
            if (!seen && !e.equipment.empty() && body(0.5f)) {  // 화면 끝에 걸릴 때만 장비 확인
                const auto head = e.equipment.find("head");
                seen = head != e.equipment.end() && head->second.item == "minecraft:dragon_head";
            }
        }
        // 광선과 셜커 이동은 본체가 거리 검사에서 빠져도 별도로 보일 수 있다.
        if (!seen && sight == Crystal) {
            static const int beam = entityField("EndCrystal.DATA_BEAM_TARGET");
            seen = e.get<Int3>(beam) != nullptr;
        } else if (!seen && sight == Guardian) {
            static const int attack = entityField("Guardian.DATA_ID_ATTACK_TARGET"), health = entityField("LivingEntity.DATA_HEALTH_ID");
            const int id = motion::value<int>(e, attack);
            if (const auto* target = id ? a.game.entities.find(id) : nullptr; target && target->get<float>(health)) {
                Double3 start = e.pos, end = target->pos;
                start[1] += motion::size(e).eyeHeight, end[1] += motion::size(*target).height * 0.5;
                seen = seesSpan(camera, start, end);
            }
        } else if (!seen && sight == Shulker) {
            const auto* v = viewOf(e.id);
            const int ticks = v ? v->i("oldAttachUntil") - v->tickCount : 0;
            if (ticks > 0) {
                const int bx = mth::floor(e.pos[0]), by = mth::floor(e.pos[1]), bz = mth::floor(e.pos[2]);
                const double t = ticks / 6.0, factor = t * t * grown;
                const Double3 offset{(v->i("oldAttachX")-bx)*factor, (v->i("oldAttachY")-by)*factor, (v->i("oldAttachZ")-bz)*factor};
                seen = seesSpan(camera, offset, {bx + 0.5, double(by), bz + 0.5}, type.width / 2, type.height);
            }
        }
        if (!seen) return false;
    }
    return section();
}

bool EntityScene::frozen(const Entity& e) const {  // 플레이어와 플레이어가 탄 것은 멈춘 동안에도 움직인다
    if (a.game.running() || entityType(e.type).name == "minecraft:player") return false;
    for (const int id : e.passengers)
        if (const Entity* p = a.game.entities.find(id); p && !frozen(*p)) return false;
    return true;
}

int EntityScene::lightAt(const Entity& e, const Double3& at) const {  // EntityRenderer.getPackedLightCoords
    if (e.display && e.display->brightness != -1) return e.display->brightness;
    const int x = mth::floor(at[0]), y = mth::floor(at[1] + entityType(e.type).eyeHeight * e.scale()), z = mth::floor(at[2]);
    const bool burning = sharedFlags(e) & 1;
    return (burning ? 15 : a.game.world.blockLight(x, y, z)) << 4 | a.game.world.skyLight(x, y, z) << 20;
}

EntityShadowBlock EntityScene::shadowUnder(int x, int y, int z) const {  // EntityRenderer.extractShadowPiece. (x, y, z) 는 그림자가 앉는 블록
    const World& w = a.game.world;
    const int state = w.block(x, y, z);
    const BlockFacts& f = a.game.blocks[state];
    if (f.is(BlockFacts::Air) || !f.is(BlockFacts::FullCollision)) return {};
    const auto& shape = a.game.blocks.shape(f.outline);
    if (shape.empty()) return {};
    EntityShadowBlock b;
    const int sky = w.skyLight(x, y + 1, z);
    if (look) b.opacity = look->shadowOpacity(sky);
    b.brightness = std::max(w.blockLight(x, y + 1, z), sky - skyDarken);
    for (std::size_t i = 0; i < 3; i++) {
        double lo = 1, hi = 0;
        for (const Box& box : shape) lo = std::min(lo, box.min[i]), hi = std::max(hi, box.max[i]);
        b.min[i] = float(lo), b.max[i] = float(hi);
    }
    return b;
}

void EntityScene::drawItem(const ItemStack& stack, ItemDisplayContext where, const EntityPose& pose, int light, int overlay) {
    Shown::Held& h = dressed->held[std::size_t(where)];
    const EntityView& v = dressed->view;
    if (h.of != &stack || h.data != v.revision || h.looks != v.looks || !h.fixed) {
        h.of = &stack, h.data = v.revision, h.looks = v.looks;
        holder.usingItem = false;
        if (holder.living) {
            const int flags = v.i("DATA_LIVING_ENTITY_FLAGS");
            const bool offhand = isLeftHand(where) != holder.leftHanded;
            if ((flags & 1) && ((flags & 2) != 0) == offhand) {
                const auto started = v.animations.find("useItem");
                holder.usingItem = true;
                holder.useDuration = useDuration(stack);
                holder.useTicksRemaining = holder.useDuration - (started == v.animations.end() ? 0 : v.tickCount - started->second);
            }
        }
        holder.crossbowChargeDuration = holder.usingItem ? v.i("maxCrossbowChargeDuration", 25) : 25;
        holder.seed = current->id + (holder.living ? int(where) : 0);
        a.itemModels.resolve(stack, where, holder, h.item);
        h.fixed = !h.item.contextual;
    }
    a.drawer.item(*out, stack, h.item, pose, light, overlay);
}

void EntityScene::drawTag(const Tag& tag, const EntityPose& pose, int light, bool through, int offset) {  // SubmitNodeCollection.submitNameTag
    const auto plate = a.drawer.textBackground;
    const float x = -float(tag.width) / 2, y = float(offset);
    Tag::Ready& r = tag.ready;
    if (!r.made || r.through != through || r.offset != offset || r.plate != plate || r.faint != faintText || r.front.obfuscated || r.back.obfuscated) {  // §k 는 프레임마다 바뀐다
        r.made = true, r.through = through, r.offset = offset, r.plate = plate, r.faint = faintText;
        r.front = through ? a.font.prepare(tag.text, x, y, 0xFFFFFFFF, false) : PreparedText{};
        r.back = a.font.prepare(tag.text, x, y, faintText, false, plate, through ? TextMode::SeeThrough : TextMode::Normal);
        groupByPage(through ? r.front : r.back);
    }
    if (through) {
        a.drawer.text(*out, r.front, pose.pose, lightWithEmission(light, 2), TextMode::Normal, Features::Solid);
        a.drawer.text(*out, r.back, pose.pose, light, TextMode::SeeThrough, Features::SeeThrough);
    } else {
        a.drawer.text(*out, r.back, pose.pose, light, TextMode::Normal, Features::NameTags);
    }
}

// 엔티티 밖에서 정해지는 것: 스킨, 이름, 팀
void EntityScene::dress(Shown& s, const Entity& e) {
    EntityView& v = s.view;
    v.gameTime = int(a.game.clocks.gameTime);
    const bool same = s.data == e.revision && s.board == a.game.scoreboard.revision && s.players == a.game.playersRevision && s.skins == a.drawer.skins.revision;
    if (same) {
        v.seeInvisible = a.game.spectator() || s.friend_;
        holder.teamColor = s.teamColor;
        return;
    }
    s.data = e.revision, s.board = a.game.scoreboard.revision, s.players = a.game.playersRevision, s.skins = a.drawer.skins.revision;
    const std::string& type = entityType(e.type).name;
    const auto listed = a.game.players.find(e.uuid);
    const packet::PlayerInfo* info = listed == a.game.players.end() ? nullptr : &listed->second;
    std::string member = text(e.uuid);
    static const int kCustom = entityField("Entity.DATA_CUSTOM_NAME"), kProfile = entityField("Mannequin.DATA_PROFILE");
    const Nbt* custom = e.get<Nbt>(kCustom);
    std::optional<Component> shown;
    if (type == "minecraft:player") {
        const Nbt profile = info ? info->profile : Nbt();
        const PlayerSkin skin = a.drawer.skins.get(profile, e.uuid, true);
        v.skin = skin.body, v.cape = skin.cape, v.elytra = skin.elytra, v.slim = skin.slim;
        if (info) member = profile.string("name"), v.name = member, shown = Component::literal(member);
    } else if (type == "minecraft:mannequin") {
        const Nbt* profile = e.get<Nbt>(kProfile);
        const PlayerSkin skin = a.drawer.skins.get(profile ? *profile : Nbt(), {}, false);
        v.skin = skin.body, v.cape = skin.cape, v.elytra = skin.elytra, v.slim = skin.slim;
    }
    if (custom && *custom) shown = Component::fromNbt(*custom);
    const Scoreboard& board = a.game.scoreboard;
    const Scoreboard::Team *team = board.teamOf(member), *mine = nullptr;
    if (const auto me = a.game.players.find(a.game.myUuid); me != a.game.players.end()) mine = board.teamOf(me->second.profile.string("name"));
    v.data.erase("nameTag"), v.data.erase("scoreText"), v.data.erase("teamVisibility");
    if (shown) {
        s.name = tagOf(Scoreboard::decorate(team, std::move(*shown)));
        v.data["nameTag"] = string("이름");
    }
    if (const auto line = board.belowName(member)) {
        s.below = tagOf(*line);
        v.data["scoreText"] = string("아래");
    }
    static const char* const kVisibility[] = {"always", "never", "hideForOtherTeams", "hideForOwnTeam"};
    if (team) v.data["teamVisibility"] = string(kVisibility[std::clamp(team->nameTags, 0, 3)]);
    v.data.set("hasViewerTeam", mine != nullptr);
    v.data.set("allied", mine != nullptr && mine == team);
    v.data.set("friendlyInvisibles", team && team->seeInvisible);
    v.data.set("outlineColor", int(0xFF000000u | (team && team->color ? Scoreboard::rgb(*team->color) : 0xFFFFFFu)));
    v.data.set("isSpectator", info && info->gameMode == 3);
    s.friend_ = mine && mine == team && team->seeInvisible;
    v.seeInvisible = a.game.spectator() || s.friend_;
    holder.teamColor = s.teamColor = team && team->color ? std::optional<int>(int(Scoreboard::rgb(*team->color))) : std::nullopt;
}

void EntityScene::submit(Features& features, const Camera& camera, const Sight::Timing::Result& time, const Terrain& terrain, const ItemContext& level, int darken) {
    out = &features;
    a.drawer.aim(features);
    skyDarken = darken, drawn = 0;
    const float opacity = a.options.backgroundForChatOnly ? 0.25f : std::clamp(float(a.options.textBackgroundOpacity), 0.0f, 1.0f);
    a.drawer.textBackground = std::uint32_t(opacity * 255) << 24;
    faintText = std::uint32_t(std::max((opacity + 0.75f) * 0.5f, 0.5f) * 255) << 24 | 0xFFFFFF;
    static const int kOutlines = a.options.keys.find("key.spectatorOutlines");
    const bool highlightPlayers = a.game.spectator() && a.options.keys.isDown(kOutlines);
    callbacks.ambientLight = a.game.world.dimension().ambientLight;
    if (!a.options.entityShadows) callbacks.shadowBlock = nullptr;
    else if (!callbacks.shadowBlock) callbacks.shadowBlock = [this](int x, int y, int z) { return shadowUnder(x, y, z); };
    holder = level;
    holder.owner = true;
    const Entity* watching = a.game.cameraEntity();
    const double viewScale = std::clamp(a.game.world.effectiveDistance(a.options.renderDistance) / 8.0, 1.0, 2.5) * a.options.entityDistanceScaling;
    static const int kHealth = entityField("LivingEntity.DATA_HEALTH_ID"), kHand = entityField("Avatar.DATA_PLAYER_MAIN_HAND");
    int typeOfHolder = -1;
    EntityExtract around;  // 엔티티 바깥에서 오는 것 (액자의 모델, 그림이 걸린 칸의 밝기, 낚싯줄의 끝...)
    around.world = &a.game.world, around.blocks = &a.game.blocks, around.entities = &a.game.entities, around.registries = &a.game.registries, around.blockModels = &a.blockModels, around.maps = maps, around.camera = &camera;
    around.lineWidth = lineWidth, around.fov = fov, around.aspect = double(aspect), around.firstPerson = !eyes || eyes->type == CameraType::FirstPerson;
    around.drawer = &a.drawer, around.itemModels = &a.itemModels, around.holder = &holder, around.registryEpoch = a.game.registryEpoch, around.cameraId = watching ? watching->id : -1;
    const Camera* secondary = look ? look->view : nullptr;
    a.game.entities.each([&](const Entity& e) {
        const float partial = a.game.running() || frozen(e) ? time.entity : time.player;
        const Double3 at = e.at(partial);
        if (&e != watching ? eyes && e.id == a.game.playerId : !eyes || !eyes->shouldRender(a.game, e, camera, viewScale)) return;  // 1인칭에서는 보고 있는 몸을 그리지 않는다
        if (!visible(e, at, camera, terrain, partial, viewScale) &&
            (!secondary || !visible(e, at, *secondary, terrain, partial, viewScale))) return;
        if (gizmos) gizmos->entity(a.game, e, partial, viewOf(e.id));
        current = &e, drawn++;
        if (features.scene) features.material = features.scene->material("entity",e.type);
        const int light = lightAt(e, at);
        if (typeOfHolder != e.type) {
            typeOfHolder = e.type;
            holder.entityType = entityType(e.type).name;
            holder.player = holder.entityType == "minecraft:player";
        }
        holder.x = e.pos[0], holder.y = e.pos[1], holder.z = e.pos[2], holder.yaw = e.yRot;
        holder.living = !e.display && e.get<float>(kHealth) != nullptr;
        holder.viewEntity = holder.living && watching == &e;
        holder.localPlayer = e.id == a.game.playerId;
        holder.seed = e.id;
        if (holder.lastDeath) holder.lastDeath.reset();
        if (holder.localPlayer && a.game.lastDeath) holder.lastDeath = ItemContext::Place{a.game.lastDeath->dimension, a.game.lastDeath->pos[0], a.game.lastDeath->pos[1], a.game.lastDeath->pos[2]};
        a.drawer.edge = ModelGlow::color(e, a.game.scoreboard);
        if (e.display) {
            const Float3 origin{float(at[0] - camera.position[0]), float(at[1] - camera.position[1]), float(at[2] - camera.position[2])};
            if (look) {
                const float r = look->foregroundRadius;
                // 눈앞에 붙은 것과, 서버의 셰이더가 알아보라고 터무니없는 곳에 둔 것(화면에 고정한 HUD)
                const auto huge = [](const Float3& v) { return std::abs(v[0]) > 1000 || std::abs(v[1]) > 1000 || std::abs(v[2]) > 1000; };
                features.foreground = origin[0]*origin[0] + origin[1]*origin[1] + origin[2]*origin[2] < r*r || huge(e.display->to.translation) || huge(e.display->to.scale);
            }
            a.drawer.display(features, e, camera, origin, partial, light, holder);
            if (std::exchange(features.foreground, false)) return;
            const auto& d = *e.display;
            if (callbacks.shadowBlock && d.ready && (d.shadowRadius[0] > 0 || d.shadowRadius[1] > 0) && !(sharedFlags(e) & 32)) {
                const double x = e.pos[0]-camera.position[0], y = e.pos[1]-camera.position[1], z = e.pos[2]-camera.position[2];
                const float t = d.duration > 0 ? d.lastProgress : 1;
                EntityPose pose;
                pose.translate(origin[0], origin[1], origin[2]);
                entity::shadow(&features, callbacks, pose, at, x*x+y*y+z*z, mth::lerp(t, d.shadowRadius[0], d.shadowRadius[1]),
                               mth::lerp(t, d.shadowStrength[0], d.shadowStrength[1]), callbacks.ambientLight);
            }
            return;
        }
        Shown& s = views[e.id];
        dressed = &s;
        EntityView& v = s.view;
        if (v.revision < 0) mc::tick(v, e);
        if (s.picked != (e.id == pickId)) v.data.set("crosshairPick", s.picked = e.id == pickId);
        v.partialTick = partial, v.camera = camera.position, v.cameraRotation = camera.rotation, v.light = light;
        if (const std::string* hand = e.get<std::string>(kHand)) holder.leftHanded = *hand == "left" || *hand == "LEFT";
        else holder.leftHanded = false;
        if (holder.living) holder.yaw = v.bodyYaw;
        dress(s, e);
        if (holder.player) {
            if (s.highlighted != highlightPlayers) s.highlighted = highlightPlayers, ++v.data.revision;
            v.glowing = highlightPlayers || (sharedFlags(e) & 64);
        }
        if (eyes && (&e == watching || e.id == a.game.playerId)) {
            eyes->frame(v, a.game, *play, camera, partial, a.options.modelParts, hideHud);
        } else if (s.hideHud != hideHud) {
            v.data.set("hideHud", s.hideHud = hideHud);
        }
        extractEntity(v, e, around);
        a.game.leashes.fill(v, e, a.game.entities, a.game.world, around.firstPerson);
        renderEntity(a.drawer.models, v, &features, callbacks);
    });
    features.material = 0;
    a.drawer.edge = 0;
}

}  // namespace mc
