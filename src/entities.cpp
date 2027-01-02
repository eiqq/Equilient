#include "entities.h"
#include "addons/addon_api.h"
#include "entity_motion.h"
#include "inventory.h"

#include "gen/packet_ids.h"
#include "gen/attribute_ranges.h"

#include <algorithm>
#include <chrono>
#include <unordered_set>

namespace mc {
void tickWitherHeads(Entity&, const Entities&);
namespace motion {
int bedDirection(const Blocks* blocks, int state) {
    if (!blocks || state < 0 || state >= blocks->size()) return 0;
    const auto& type = blocks->type(state);
    const std::string_view id = type.name;
    if (id.size() < 4 || id.substr(id.size()-4) != "_bed") return 0;
    // block_states.tsv에서 facing마다 occupied와 part가 두 가지씩 있다.
    return 2 + (state - type.firstState) / 4;
}
}
namespace {

struct Fields {  // 디스플레이의 메타데이터 자리
    int moveDuration = entityField("Display.DATA_POS_ROT_INTERPOLATION_DURATION_ID");
    int start = entityField("Display.DATA_TRANSFORMATION_INTERPOLATION_START_DELTA_TICKS_ID"), duration = entityField("Display.DATA_TRANSFORMATION_INTERPOLATION_DURATION_ID");
    int translation = entityField("Display.DATA_TRANSLATION_ID"), scale = entityField("Display.DATA_SCALE_ID");
    int left = entityField("Display.DATA_LEFT_ROTATION_ID"), right = entityField("Display.DATA_RIGHT_ROTATION_ID");
    int billboard = entityField("Display.DATA_BILLBOARD_RENDER_CONSTRAINTS_ID"), brightness = entityField("Display.DATA_BRIGHTNESS_OVERRIDE_ID");
    int shadowRadius = entityField("Display.DATA_SHADOW_RADIUS_ID"), shadowStrength = entityField("Display.DATA_SHADOW_STRENGTH_ID");
    int background = entityField("TextDisplay.DATA_BACKGROUND_COLOR_ID"), opacity = entityField("TextDisplay.DATA_TEXT_OPACITY_ID");
    int range = entityField("Display.DATA_VIEW_RANGE_ID"), cullWidth = entityField("Display.DATA_WIDTH_ID"), cullHeight = entityField("Display.DATA_HEIGHT_ID");
    int glow = entityField("Display.DATA_GLOW_COLOR_OVERRIDE_ID"), item = entityField("ItemDisplay.DATA_ITEM_STACK_ID"), where = entityField("ItemDisplay.DATA_ITEM_DISPLAY_ID");
    int text = entityField("TextDisplay.DATA_TEXT_ID"), width = entityField("TextDisplay.DATA_LINE_WIDTH_ID"), style = entityField("TextDisplay.DATA_STYLE_FLAGS_ID");
    int firstOfKind = entityField("BlockDisplay.DATA_BLOCK_STATE_ID");  // 이 자리부터는 종류마다 다른 칸이고 모두 모양을 바꾼다
};
const Fields& fields() {
    static const Fields f;
    return f;
}

template <class T> T value(const Entity& e, int field, T otherwise = {}) {
    const T* v = e.get<T>(field);
    return v ? *v : otherwise;
}

int mixColor(float t, int a, int b) {  // ARGB.srgbLerp
    std::uint32_t o = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const int from = int(std::uint32_t(a) >> shift & 255), to = int(std::uint32_t(b) >> shift & 255);
        o |= std::uint32_t(from + mth::floor(t * float(to - from))) << shift;
    }
    return int(o);
}

bool living(int type) {
    static const int kHealth = entityField("LivingEntity.DATA_HEALTH_ID");
    const auto& f = entityType(type).fields;
    return int(f.size()) > kHealth && f[std::size_t(kHealth)].name == "LivingEntity.DATA_HEALTH_ID";
}

float pitch(float x) { return std::clamp(std::fmod(x, 360.0f), -90.0f, 90.0f); }

// 붙인 칸과 실제 중심은 다르다. 크기·방향이 바뀌어도 처음 붙인 칸을 기준으로 삼는다.
void hang(Entity& e, const Registries& reg, bool moved, bool spawning = false) {
    static const int picture = reg.id("minecraft:entity_type", "painting"), lead = reg.id("minecraft:entity_type", "leash_knot"),
                     frame = reg.id("minecraft:entity_type", "item_frame"), glow = reg.id("minecraft:entity_type", "glow_item_frame");
    const bool painting = e.type == picture, knot = e.type == lead;
    if (!painting && !knot && e.type != frame && e.type != glow) return;
    if (moved) for (int i = 0; i < 3; ++i) e.attachment[i] = mth::floor(e.pos[i]);
    for (int i = 0; i < 3; ++i) e.pos[i] = e.attachment[i] + 0.5;
    if (knot) {
        e.pos[1] -= 0.125;
        return;
    }
    static const int direction = entityField("HangingEntity.DATA_DIRECTION");
    if (spawning) e.data[std::size_t(direction)] = std::abs(e.spawnData % 6);
    const int dir = std::clamp(value<int>(e, direction), 0, 5);
    const auto& step = kSteps[dir];
    for (int i = 0; i < 3; ++i) e.pos[i] -= step[i] * 0.46875;
    if (spawning || dir != e.spawnData) {
        e.spawnData = dir;
        e.yRot = e.oldYRot = float(step[2] < 0 ? 180 : step[0] > 0 ? 270 : step[0] < 0 ? 90 : 0);
        if (!painting || spawning) e.xRot = e.oldXRot = float(-90 * step[1]);
    }
    if (painting) {
        static const int key = entityField("Painting.DATA_PAINTING_VARIANT_ID");
        const Nbt* variant = e.get<Nbt>(key);
        if (const auto* id = e.get<std::string>(key)) variant = reg.value("minecraft:painting_variant", reg.id("minecraft:painting_variant", *id));
        if (variant && variant->i32("width", 1) % 2 == 0) e.pos[0] += step[2] * 0.5, e.pos[2] -= step[0] * 0.5;
        if (variant && variant->i32("height", 1) % 2 == 0) e.pos[1] += 0.5;
#if MC >= 260400  // HangingEntity.recreateFromPacket: 이전 자리도 함께 옮기고, 액자도 상대 이동의 기준은 그대로 둔다
    }
    if (spawning) e.old = e.pos;
#else
        if (spawning) e.old = {};
    } else e.base = e.pos;  // 액자는 방향을 정할 때 상대 이동의 기준도 옮긴다.
#endif
}

std::int64_t boltSeed(LegacyRandom& random) {
    const auto high = std::uint64_t(random.nextInt()) << 32;
    return std::int64_t(high + std::uint64_t(random.nextInt()));
}

void setPosition(Entity& e, Double3 pos) {
    if (entityType(e.type).name == "minecraft:shulker" && !e.rides()) {
        pos = {std::floor(pos[0]) + 0.5, std::floor(pos[1] + 0.5), std::floor(pos[2]) + 0.5};
        if (e.age && (std::floor(e.pos[0]) != std::floor(pos[0]) || std::floor(e.pos[1]) != pos[1] || std::floor(e.pos[2]) != std::floor(pos[2]))) {
            e.data[std::size_t(entityField("Shulker.DATA_PEEK_ID"))] = 0;
            e.old = pos;
        }
    }
    e.pos = pos;
}

bool setPosToBed(Entity& e, const MotionContext& c, const Int3& bed) {
    int state = c.block(bed[0], bed[1], bed[2]);
    const int dir = motion::bedDirection(c.blocks, state);
    if (!dir || !c.blocks) return false;
    const auto& type = c.blocks->type(state);
    // 짚 침대의 베개는 몸을 받치지 않는다. 머리맡이어도 발치의 높이를 쓴다.
    if (type.name == "minecraft:straw_bed" && !((state - type.firstState) & 1)) {
        const auto& step = kSteps[dir];
        state = c.block(bed[0] - step[0], bed[1], bed[2] - step[2]);
        if (&c.blocks->type(state) != &type || !((state - type.firstState) & 1)) return false;
    }
    double height = 0;
    for (const auto& box : c.blocks->shape((*c.blocks)[state].outline)) height = std::max(height, box.max[1]);
    if (!height) return false;
    setPosition(e, {bed[0] + .5, bed[1] + height + .125, bed[2] + .5});
    return true;
}

void adjustTarget(Entity& e, const MotionContext& context) {
    Glide& g = e.glide;
    Double3 delta{}, adjusted{};
    double length = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        delta[i] = e.pos[i] - g.previous.pos[i];
        length += delta[i] * delta[i];
        adjusted[i] = g.target.pos[i] + delta[i];
    }
    const bool moved = length > 1e-5f && motion::noCollision(e, context, adjusted);
    const float y = e.yRot - g.previous.yRot, x = e.xRot - g.previous.xRot;
    auto shift = [&](Glide::Point& p) {
        if (moved) for (std::size_t i = 0; i < 3; ++i) p.pos[i] += delta[i];
        p.yRot += y, p.xRot += x;
    };
    shift(g.target);
    if (g.kind == Glide::Stepped) {
        shift(g.last);
        for (auto& s : g.path) shift(s);
    }
}

}  // namespace

Mat4 Transform::matrix() const {
    Mat4 m = Mat4::rotation(left);
    m.m[12] = translation[0], m.m[13] = translation[1], m.m[14] = translation[2];
    m.scale(scale[0], scale[1], scale[2]).rotate(right);
    // JOML의 아핀 회전은 마지막 행에 음의 0을 남기지 않는다.
    m.m[3] = m.m[7] = m.m[11] = 0;
    return m;
}

Transform Transform::mix(const Transform& to, float t, const Quat::Arc& leftArc, const Quat::Arc& rightArc) const {
    Transform o;
    for (std::size_t i = 0; i < 3; i++) {
        o.translation[i] = mth::lerp(t, translation[i], to.translation[i]);
        o.scale[i] = mth::lerp(t, scale[i], to.scale[i]);
    }
    o.left = left.slerp(to.left, t, leftArc);
    o.right = right.slerp(to.right, t, rightArc);
    return o;
}

float DisplayState::progress(int age, float partial) const {
    if (duration <= 0) return 1;
    return lastProgress = std::clamp((float(age - startTick) + partial) / float(duration), 0.0f, 1.0f);
}

int DisplayState::textOpacity(float t) const {
    return opacity[0] + mth::floor(t * float(opacity[1] - opacity[0]));
}

int DisplayState::backgroundColor(float t) const { return mixColor(t, background[0], background[1]); }

void Entity::startSwing(bool offhand, const std::string& typeName, int duration) {
    if (swingTicks > 0 && swingTicks <= swing.duration / 2) return;
    swing = {swing.serial + 1, offhand, typeName, duration + swingModifier};
    swingTicks = 0;
}

Double3 Entity::at(float t) const {
    return {mth::lerp(double(t), old[0], pos[0]), mth::lerp(double(t), old[1], pos[1]), mth::lerp(double(t), old[2], pos[2])};
}

Entities::Entities(const Registries& r) : registries(r) {}

void Entities::findCrystal(Entity& e) {  // EnderDragon.checkCrystals
    static const int kHealth = entityField("LivingEntity.DATA_HEALTH_ID"), kCrystal = registries.id("minecraft:entity_type", "end_crystal");
    auto& d = *e.dragon;
    if (value<float>(e, kHealth) <= 0) return;
    if (const Entity* now = find(d.crystal); !now || now->life != d.crystalLife) d.crystal = Entity::kNobody;
    if (e.random.nextInt(10)) return;
    d.crystal = Entity::kNobody;
    const EntitySize body = motion::size(e);
    double best = std::numeric_limits<double>::max();
    eachActor([&](const Entity& c) {
        if (c.type != kCrystal) return;
        const EntitySize size = motion::size(c);
        const double x = c.pos[0] - e.pos[0], y = c.pos[1] - e.pos[1], z = c.pos[2] - e.pos[2], wide = (double(body.width) + double(size.width)) / 2 + 32;
        if (std::abs(x) >= wide || std::abs(z) >= wide || y >= double(body.height) + 32 || y + double(size.height) <= -32) return;
        if (const double far = x * x + y * y + z * z; far < best) best = far, d.crystal = c.id, d.crystalLife = c.life;
    });
}

void Entity::Dragon::tick(const Entity& e) {
    static const int flags = entityField("Mob.DATA_MOB_FLAGS_ID"), health = entityField("LivingEntity.DATA_HEALTH_ID"),
                     phaseId = entityField("EnderDragon.DATA_PHASE");
    if ((value<int>(e, flags) & 1) || value<float>(e, health) <= 0) return;
    const int phase = value<int>(e, phaseId);
    const Sample now{e.pos[1], mth::wrapDegrees(e.yRot)};
    if (head < 0) history.fill(now);
    head = (head + 1) & 63;
    history[head] = now;
    auto sample = [&](int offset) { return history[(head - offset) & 63]; };
    const auto middle = sample(5);
    const float tilt = float(middle.y - sample(10).y) * 10 * kDegToRad;
    const float ct = mth::cos(tilt), st = mth::sin(tilt);
    const float angle = now.yaw * kDegToRad, s = mth::sin(angle), c = mth::cos(angle);
    old = pos;
    auto part = [&](int i, double x, double y, double z) { pos[i] = {e.pos[0]+x, e.pos[1]+y, e.pos[2]+z}; };
    const float y = phase == 10 || (phase >= 5 && phase <= 7) ? -1.0f : float(middle.y - now.y);
    for (int i = 0; i < 2; ++i) {
        const float d = i ? 5.5f : 6.5f;
        part(i, s*d*ct, y + st*d, -c*d*ct);
    }
    part(2, s*0.5f, 0, -c*0.5f);
    for (int i = 0; i < 3; ++i) {
        const auto tail = sample(12 + i * 2);
        const float rot = angle + mth::wrapDegrees(tail.yaw - middle.yaw) * kDegToRad;
        const float d = float((i+1) * 2);
        part(3+i, -(s*1.5f + mth::sin(rot)*d)*ct, tail.y - middle.y - (d+1.5f)*st + 1.5, (c*1.5f + mth::cos(rot)*d)*ct);
    }
    part(6, c*4.5f, 2, s*4.5f);
    part(7, c*-4.5f, 2, s*-4.5f);
}

Entity* Entities::find(int id) {
    const auto it = all.find(id);
    return it == all.end() ? nullptr : it->second.get();
}

bool Entities::spectates(const Entity& e) const {
    if (e.info) return e.info->gameMode == 3;
    const auto it = profiles ? profiles->find(e.uuid) : decltype(profiles->end()){};
    return profiles && it != profiles->end() && it->second.gameMode == 3;
}

Entity& Entities::add(int id, int type) {
    remove(id);
    auto e = std::make_unique<Entity>();
    static std::uint64_t lives = 0;
    e->id = id, e->type = type, e->life = ++lives;
    e->data = newEntityData(type, registries);
    const std::string& name = entityType(type).name;
    e->local = playerId == id;
    if (name == "minecraft:ender_dragon") e->dragon = std::make_unique<Entity::Dragon>();
    if (living(type) || name == "minecraft:end_crystal" || name == "minecraft:experience_orb" || name == "minecraft:fishing_bobber" ||
        name == "minecraft:item" || name == "minecraft:lightning_bolt") {
        const auto seed = context.randomSeed ? *context.randomSeed : std::chrono::steady_clock::now().time_since_epoch().count() ^ std::int64_t(id);
        e->random.setSeed(seed);
        if constexpr (MC < 260400) e->hookRandom.setSeed(seed);  // 26.4 는 0 에서 시작한다 (FishingHook.synchronizedRandom)
        if (name == "minecraft:end_crystal") e->crystalTime = e->random.nextInt(100000);
        if (name == "minecraft:item") e->bobOffset = e->random.nextFloat() * kPi * 2;
        if (name == "minecraft:lightning_bolt") {
            auto& bolt = e->bolt.emplace();
            bolt.seed = boltSeed(e->random);
            bolt.flashes = e->random.nextInt(3) + 1;
        }
    }
    if (name.find("wind_charge") != std::string::npos) e->accelerationPower = 0;
    if (name.find("minecart") != std::string::npos) e->cart = std::make_unique<CartMotion>();
    if (name == "minecraft:item_display" || name == "minecraft:block_display" || name == "minecraft:text_display") e->display = std::make_unique<DisplayState>();
#if MC >= 260400
    else if (living(type) && name != "minecraft:shulker") e->glide.kind = Glide::Stepped, e->glide.steps = name == "minecraft:player" ? 3 : entityType(type).updateInterval;
#else
    else if (living(type) && name != "minecraft:shulker") e->glide.kind = Glide::Stepped, e->glide.steps = entityType(type).updateInterval;
#endif
    else if (name.find("_boat") != std::string::npos || name.find("_raft") != std::string::npos || e->cart || name == "minecraft:experience_orb" || name == "minecraft:fishing_bobber")
        e->glide.kind = Glide::Linear, e->glide.steps = 3;
    if (e->display) e->glide.kind = Glide::Linear;  // 틱 수는 메타데이터가 정한다
    if (e->cart && context.newMinecarts) e->glide.kind = Glide::Direct;
    order.push_back(e.get());
    if (!e->display) actors.push_back(e.get());
    if (auto change = addons::Controls::entity) change(*this, *e, true);
    return *(all[id] = std::move(e));
}

void Entities::snap(Entity& e, const Double3& pos, float yRot, float xRot) {
    e.pos = e.old = pos;
    setPosition(e, pos);
    e.yRot = e.oldYRot = yRot;
    e.xRot = e.oldXRot = pitch(xRot);
}

void Entities::moveTo(Entity& e, const packet::PositionPath* path, const float* yRot, const float* xRot) {
    Glide& g = e.glide;
    if (g.kind == Glide::Direct) {  // 지난 자리는 그대로 두므로 이번 틱 안에서 이어져 보인다
        if (path) setPosition(e, path->end), hang(e, registries, true);
        if (yRot) e.yRot = std::fmod(*yRot, 360.0f), e.xRot = pitch(*xRot);
        return;
    }
    const Glide::Point now = g.active() ? g.target : Glide::Point{e.pos, e.yRot, e.xRot};
    const packet::PositionPath stay{now.pos, {}};
    if (!path) path = &stay;
    const Glide::Point to{path->end, yRot ? *yRot : now.yRot, xRot ? *xRot : now.xRot};
    if (g.steps == 0) {
        snap(e, to.pos, to.yRot, to.xRot);
        return g.cancel();
    }
    if (g.active() && g.target.pos == to.pos && g.target.yRot == to.yRot && g.target.xRot == to.xRot) return;
    if (g.kind == Glide::Linear) {
        g.remaining = g.steps;
    } else {
#if MC >= 260400  // SteppedInterpolationHandler: 몇 틱에 나눌지와 상관없이 무게는 서버가 알리는 간격이다
        if (path->immediate) g.cancel();
        const int weight = entityType(e.type).updateInterval;
#else
        const int weight = g.steps;
#endif
        if (!g.active()) g.last = {e.pos, e.yRot, e.xRot}, g.inStep = 1;
        auto add = [&](const Double3& pos, float y, float x, int ticks) {
            Glide::Step s;
            s.pos = pos, s.yRot = y, s.xRot = x, s.ticks = decltype(s.ticks)(ticks);
            g.path.push_back(s);
            g.left += float(ticks);
        };
        if (path->steps.empty() || to.pos == g.target.pos) {
            add(to.pos, to.yRot, to.xRot, weight);
        } else {
            int total = 0, passed = 0;
            for (const auto& s : path->steps) total += s.ticks;
            const bool turning = to.yRot != g.target.yRot || to.xRot != g.target.xRot;
            for (const auto& s : path->steps) {
                passed += s.ticks;
                const float a = float(passed) / float(total);
                add(s.position, turning ? mth::rotLerp(a, g.target.yRot, to.yRot) : to.yRot, turning ? mth::lerp(a, g.target.xRot, to.xRot) : to.xRot, s.ticks);
            }
        }
    }
    g.target = to;
#if MC >= 260400
    g.ticksLeft = float(g.steps);
#endif
    g.previous = {e.pos, e.yRot, e.xRot};
    if (e.cart) e.motion = e.cart->targetMotion;
}

void Entities::seatPlayer(const Entity& vehicle) {
    Entity* p = find(playerId);
    if (!p) return;
    const Entity* v = p;
    while (v && v->rides() && v->vehicle != vehicle.id) v = find(v->vehicle);
    if (!v || v->vehicle != vehicle.id) return;
    if (v == p) place(*p, vehicle, std::size_t(std::find(vehicle.passengers.begin(), vehicle.passengers.end(), playerId) - vehicle.passengers.begin()));
    p->old = p->pos, p->oldYRot = p->yRot, p->oldXRot = p->xRot;
}

void Entities::setData(Entity& e, std::vector<EntityDatum> values) {
    std::vector<int> indices;
    for (const EntityDatum& v : values) indices.push_back(v.index);
    applyEntityData(e.data, e.type, std::move(values));
    e.revision++;
    if (!e.display) {
        const auto& name = entityType(e.type).name;
        static const int sleeping = entityField("LivingEntity.SLEEPING_POS_ID");
        if (name == "minecraft:painting" || name == "minecraft:item_frame" || name == "minecraft:glow_item_frame") hang(e, registries, false);
        for (int i : indices) {
            if (i == sleeping && living(e.type))
                if (const auto* bed = e.get<Int3>(sleeping)) setPosToBed(e, context, *bed);
            if (name == "minecraft:fishing_bobber") motion::projectileData(e, i);
            if ((name == "minecraft:pig" && i == entityField("Pig.DATA_BOOST_TIME")) ||
                (name == "minecraft:strider" && i == entityField("Strider.DATA_BOOST_TIME"))) e.boostTicks = MC >= 260400 && value<int>(e, i) <= 0 ? -1 : 0;  // 26.4 는 0 이 오면 멈춘다 (ItemBasedSteering.onSynced)
#if MC >= 260400
            if (name == "minecraft:painting" && i == entityField("Painting.DATA_PAINTING_VARIANT_ID")) e.old = e.pos;
#endif
            if ((name == "minecraft:slime" || name == "minecraft:magma_cube" || name == "minecraft:sulfur_cube") && i == entityField("AbstractCubeMob.ID_SIZE"))
                e.yRot = e.bodyYRot = e.headYRot;
            if ((name == "minecraft:camel" || name == "minecraft:camel_husk") && i == entityField("Camel.DASH") && e.age > 0 && !e.dashCooldown) e.dashCooldown = 55;
            if ((name == "minecraft:nautilus" || name == "minecraft:zombie_nautilus") && i == entityField("AbstractNautilus.DASH") && e.age > 0 && !e.dashCooldown) e.dashCooldown = 40;
        }
        return;
    }
    const Fields& f = fields();
    for (const int i : indices) {  // 값이 그대로여도 받은 것만으로 보간이 다시 시작된다
        if (i >= f.firstOfKind && i != f.background && i != f.opacity) e.display->contentChanged = true;  // 글자판의 바탕색과 투명도는 따로 옮긴다. 글을 다시 나눌 일이 아니다
        if (i == f.start) e.display->startChanged = true;
        else if (i == f.duration) e.display->durationChanged = true;
        else if (i == f.moveDuration) e.glide.steps = value<int>(e, i);
        else if (i == f.range) e.display->viewRange = value<float>(e, i, 1);
        else if (i == f.cullWidth) e.display->width = value<float>(e, i);
        else if (i == f.cullHeight) e.display->height = value<float>(e, i);
        else if (i == f.translation || i == f.scale || i == f.left || i == f.right || i == f.billboard || i == f.brightness || i == f.shadowRadius || i == f.shadowStrength || i >= f.firstOfKind)
            e.display->changed = true;
    }
}

void Entities::updateDisplay(Entity& e) {
    const Fields& f = fields();
    DisplayState& d = *e.display;
    if (d.startChanged) {
        d.startChanged = false;
        d.startTick = std::int32_t(std::uint32_t(e.age) + std::uint32_t(value<int>(e, f.start)));
    }
    if (d.durationChanged) {
        d.durationChanged = false;
        d.duration = value<int>(e, f.duration);
    }
    if (!d.changed) return;
    d.changed = false;
    const bool smooth = d.duration != 0 && d.ready;
    const float t = d.lastProgress;
    const Transform now{value<Float3>(e, f.translation), value<Float3>(e, f.scale, {1, 1, 1}), value<Quat>(e, f.left), value<Quat>(e, f.right)};
    d.from = smooth ? d.transformation(t) : now;
    d.interpolating = smooth;
    d.to = now;
    if (smooth) d.leftArc = d.from.left.arc(now.left), d.rightArc = d.from.right.arc(now.right);
    auto step = [&](float (&pair)[2], float to) { pair[0] = smooth ? mth::lerp(t, pair[0], pair[1]) : to, pair[1] = to; };
    step(d.shadowRadius, value<float>(e, f.shadowRadius));
    step(d.shadowStrength, value<float>(e, f.shadowStrength, 1));
    d.billboard = value<int>(e, f.billboard);
    if (d.billboard < 0 || d.billboard > 3) d.billboard = 0;
    d.brightness = value<int>(e, f.brightness, -1);
    d.glowColor = value<int>(e, f.glow, -1);
    const auto& name = entityType(e.type).name;
    if (d.contentChanged) {  // 패킷 직후에도 다음 틱 전까지는 지난 그림을 쓴다
        d.contentChanged = false;
        static int last = 0;  // 모든 디스플레이가 함께 센다. 플러그인은 글을 바꾸려고 같은 번호와 UUID 로 다시 소환하기도 한다
        d.contents = ++last;
        if (name == "minecraft:text_display") {
            d.text = value<Nbt>(e, f.text);
            d.lineWidth = value<int>(e, f.width);
            d.style = value<int>(e, f.style);
        } else if (name == "minecraft:item_display") {
            d.item = value<ItemStack>(e, f.item);
            d.itemContext = value<int>(e, f.where);
            if (d.itemContext < 0 || d.itemContext > 9) d.itemContext = 0;
        } else d.blockState = value<int>(e, f.firstOfKind);
    }
    if (name == "minecraft:text_display") {
        const int background = value<int>(e, f.background), opacity = value<int>(e, f.opacity, -1);
        d.background[0] = smooth ? d.backgroundColor(t) : background;
        d.background[1] = background;
        d.opacity[0] = smooth ? d.textOpacity(t) : opacity;
        d.opacity[1] = opacity;
    }
    d.ready = true;
}

void Entities::tickOne(Entity& e) {
    e.old = e.pos;
    e.oldYRot = e.yRot, e.oldXRot = e.xRot, e.oldHeadYRot = e.headYRot;
    if (!e.age) {
        static const int sleeping = entityField("LivingEntity.SLEEPING_POS_ID");
        if (const auto* bed = e.get<Int3>(sleeping); bed && living(e.type) && !setPosToBed(e, context, *bed)) {
            e.data[std::size_t(entityField("Entity.DATA_POSE"))] = std::string("standing");
            e.data[std::size_t(sleeping)] = std::monostate{};
            ++e.revision;
        }
    }
    Glide& g = e.glide;
    if (g.active()) adjustTarget(e, context);
    auto turn = [&](double yRot, double xRot) { e.yRot = std::fmod(float(yRot), 360.0f), e.xRot = pitch(float(xRot)); };
    if (g.kind == Glide::Linear && g.remaining > 0) {
        const double a = 1.0 / g.remaining--;
        for (std::size_t i = 0; i < 3; i++) e.pos[i] = mth::lerp(a, e.pos[i], g.target.pos[i]);
        double turnBy = std::fmod(double(g.target.yRot) - double(e.yRot), 360.0);
        turnBy = turnBy >= 180 ? turnBy - 360 : turnBy < -180 ? turnBy + 360 : turnBy;
        turn(double(e.yRot) + a * turnBy, mth::lerp(a, double(e.xRot), double(g.target.xRot)));
#if MC >= 260400
    } else if (g.kind == Glide::Stepped && !g.active()) {
        g.cancel();  // 반올림으로 남은 조각을 버린다
    } else if (g.kind == Glide::Stepped) {  // 밀린 자리가 많아도 언제나 steps 틱 안에 다 밟는다
        const float ticks = context.relativeTickSpeed;
        float by = ticks * g.left / g.ticksLeft;
        g.left -= by, g.ticksLeft -= ticks;
        bool more = false;
        while (!more && !g.path.empty()) {
            Glide::Step& s = g.path.front();
            if (by < s.ticks) {
                if (const float a = by / s.ticks; a > 0) {
                    for (std::size_t i = 0; i < 3; i++) g.last.pos[i] = mth::lerp(double(a), g.last.pos[i], s.pos[i]);
                    g.last.yRot = mth::rotLerp(a, g.last.yRot, s.yRot), g.last.xRot = mth::lerp(a, g.last.xRot, s.xRot);
                }
                s.ticks -= by;
                more = true;
            } else {
                by -= s.ticks;
                g.last = s;
                g.path.pop_front();
            }
        }
        if (!more) g.cancel();
        e.pos = g.last.pos;
        turn(g.last.yRot, g.last.xRot);
    }
#else
    } else if (g.kind == Glide::Stepped && !g.path.empty()) {
        Glide::Point at = g.target;
        while (!g.path.empty()) {
            const Glide::Step s = g.path.front();
            if (g.inStep < float(s.ticks)) {
                const float a = g.inStep / float(s.ticks);
                for (std::size_t i = 0; i < 3; i++) at.pos[i] = mth::lerp(double(a), g.last.pos[i], s.pos[i]);
                at.yRot = mth::rotLerp(a, g.last.yRot, s.yRot), at.xRot = mth::lerp(a, g.last.xRot, s.xRot);
                break;
            }
            g.inStep -= float(s.ticks);
            g.last = s;
            g.path.pop_front();
        }
        e.pos = at.pos;
        turn(at.yRot, at.xRot);
        // 밀린 자리가 많으면 조금씩 빨리 따라간다
        const float steps = float(g.steps);
        g.speed = mth::lerp(1 / steps, g.speed, std::max(g.left / steps, 1.0f));
        float ticks = context.relativeTickSpeed;
        if (ticks * g.speed < g.left) ticks *= g.speed;
        else ticks = g.left, g.speed = 1;
        g.inStep += ticks, g.left -= ticks;
    }
#endif
    g.previous = {e.pos, e.yRot, e.xRot};
    e.age++;
    e.gameTime = context.gameTime;
    e.local = e.id == playerId;
    if (e.local) e.tickSwing();
    e.eyeBeforeScale = -1;
    if (e.bolt) {
        auto& bolt = *e.bolt;
        static const int silent = entityField("Entity.DATA_SILENT");
        if (bolt.life == 2 && !value<bool>(e, silent)) {
            bolt.thunder = 0.8f + e.random.nextFloat() * 0.2f;
            bolt.impact = 0.5f + e.random.nextFloat() * 0.2f;
        }
        if (--bolt.life < 0) {
            if (!bolt.flashes) e.removed = true;
            else if (bolt.life < -e.random.nextInt(10)) --bolt.flashes, bolt.life = 1, bolt.seed = boltSeed(e.random);
        }
        if (bolt.life >= 0) skyFlash = true;
        return;
    }
    if (e.jukebox && context.blocks) {
        const auto [x,y,z] = *e.jukebox;
        const double dx = x+0.5-e.pos[0], dy = y+0.5-e.pos[1], dz = z+0.5-e.pos[2];
        static const int jukebox = context.blocks->defaultState("minecraft:jukebox");
        if (dx*dx + dy*dy + dz*dz >= 3.46*3.46 || (*context.blocks)[context.block(x,y,z)].block != (*context.blocks)[jukebox].block)
            e.jukebox.reset();
    }
    if (e.rides()) e.motion = {};
    if (e.display) updateDisplay(e);
    else if (!e.local) {
        simulate(e, context);
        if (e.dragon) e.dragon->tick(e), findCrystal(e);
        static const int wither = registries.id("minecraft:entity_type", "wither");
        if (e.type == wither) tickWitherHeads(e, *this);
    }
}

// 방향을 먼저 돌린 다음 상대 축의 관성만 남긴다.
Double3 packet::PositionMoveRotation::velocity(Double3 v, int flags, float pitchDiff, float yawDiff) const {
    if (flags & kRotateDelta) {
        constexpr double rad = 0.017453292519943295;
        const float rx = float(pitchDiff * rad), ry = float(yawDiff * rad);
        v = {v[0], v[1] * mth::cos(rx) + v[2] * mth::sin(rx), v[2] * mth::cos(rx) - v[1] * mth::sin(rx)};
        v = {v[0] * mth::cos(ry) + v[2] * mth::sin(ry), v[1], v[2] * mth::cos(ry) - v[0] * mth::sin(ry)};
    }
    const int speed[] = {kDeltaX, kDeltaY, kDeltaZ};
    for (std::size_t i = 0; i < 3; i++) v[i] = flags & speed[i] ? v[i] + movement[i] : movement[i];
    return v;
}

// Entity.positionRider. 탑승 지점은 몸 크기와 함께 커진다
void Entities::place(Entity& rider, const Entity& vehicle, std::size_t seat) {
    motion::placeRider(rider, vehicle, seat);
    hang(rider, registries, true);  // 탄 액자와 그림과 매듭도 블록 칸에 맞춰 붙는다 (HangingEntity.setPos)
}

int Entities::root(const Entity& e) const {
    const Entity* p = &e;
    for (std::size_t n = 0; p->rides() && n < all.size(); n++) {
        const Entity* up = find(p->vehicle);
        if (!up) break;
        p = up;
    }
    return p->id;
}

// 우리는 내 몸을 모두의 틱이 끝난 다음에 움직인다 (PlayerControl::tick). 바닐라에서는 내가 움직인 뒤에 나를 탄 것이 따라온다 (ClientLevel.tickPassenger)
void Entities::carry(const Entity& vehicle, int depth) {
    for (std::size_t i = 0; depth < kRiders && i < vehicle.passengers.size(); i++)
        if (Entity* p = find(vehicle.passengers[i]); p && p->vehicle == vehicle.id) place(*p, vehicle, i), carry(*p, depth + 1);
}

void Entities::recordPlaying(Int3 pos, bool playing) {
    static const int parrot = registries.id("minecraft:entity_type", "parrot");
    for (Entity* e : order) {
        if (e->type != parrot) continue;
        const auto s = motion::size(*e);
        const double half = s.width * 0.5;
        if (e->pos[0]+half <= pos[0]-3 || e->pos[0]-half >= pos[0]+4 ||
            e->pos[1]+s.height <= pos[1]-3 || e->pos[1] >= pos[1]+4 ||
            e->pos[2]+half <= pos[2]-3 || e->pos[2]-half >= pos[2]+4) continue;
        if (playing) e->jukebox = pos;
        else e->jukebox.reset();
    }
}

void Entities::tick(bool running, int simulationDistance) {
    skyFlash = false;
    ++tickNumber;
    if (running) ++context.gameTime;
    std::vector<int> removed;
    static const int kPlayer = registries.id("minecraft:entity_type", "player");
    std::function<bool(const Entity&, int)> hasPlayer = [&](const Entity& e, int depth) {
        if (e.type == kPlayer) return true;
        for (const int id : e.passengers)
            if (const Entity* p = find(id); p && depth < kRiders && hasPlayer(*p, depth + 1)) return true;
        return false;
    };
    // 탄 엔티티는 태운 것 다음에
    std::function<void(Entity&, int)> visit = [&](Entity& e, int depth) {
        if (e.removed && e.id == playerId) return;  // 사망 화면의 카메라와 리스폰에 쓸 마지막 상태만 남긴다
        if (e.type != kPlayer && context.loaded && !context.loaded(mth::floor(e.pos[0]), mth::floor(e.pos[2]))) return;
        static const int health = entityField("LivingEntity.DATA_HEALTH_ID");
        if (const auto* h = e.get<float>(health); h && *h <= 0) {
            const Entity* me = find(playerId);
            auto distance = [&](int i) { return std::abs((mth::floor(e.pos[i]) >> 4) - (mth::floor(me->pos[i]) >> 4)); };
            if (!me || simulationDistance < 0 || std::max(distance(0), distance(2)) <= simulationDistance) ++e.deathTime;
        } else e.deathTime = 0;
        e.lastTick = tickNumber;
        if (e.damageCooldown > 0) --e.damageCooldown;
        tickOne(e);
        if (e.removed) removed.push_back(e.id);
        if (Entity* v = e.rides() ? find(e.vehicle) : nullptr) {
            if (e.local && !v->passengers.empty() && v->passengers.front() == e.id) motion::rideInput(*v, context);
            place(e, *v, std::size_t(std::find(v->passengers.begin(), v->passengers.end(), e.id) - v->passengers.begin()));
        }
        for (const int id : e.passengers)
            if (Entity* p = find(id); p && p->vehicle == e.id && depth < kRiders) visit(*p, depth + 1);
    };
    for (std::size_t i = 0; i < order.size(); i++)
        if (Entity& e = *order[i]; !e.rides() && (running || hasPlayer(e, 0))) visit(e, 0);
    for (int id : removed) remove(id);
}

void Entities::unlink(const Entity& e) {
    if (auto change = addons::Controls::entity) change(*this, e, false);
    for (const int p : e.passengers)
        if (Entity* rider = find(p)) rider->vehicle = Entity::kNobody;
    if (Entity* v = e.rides() ? find(e.vehicle) : nullptr) v->passengers.erase(std::remove(v->passengers.begin(), v->passengers.end(), e.id), v->passengers.end());
}

void Entities::remove(int id) {
    Entity* e = find(id);
    if (!e) return;
    unlink(*e);
    for (auto* list : {&order, &actors}) list->erase(std::remove(list->begin(), list->end(), e), list->end());
    all.erase(id);
}

bool Entities::handle(int packet, Reader r) {
    namespace in = packets::play_in;
    switch (packet) {
        // Game에서도 같은 패킷을 처리한다.
        case in::SET_TIME: context.gameTime = r.i64(); return false;
        case in::TICKING_STATE: context.relativeTickSpeed = std::max(1.0f, r.f32() / 20.0f); return false;
        case in::ADD_ENTITY: {
            const auto p = packet::AddEntity::read(r, registries);
            if (profiles && entityType(p.type).name == "minecraft:player" && !profiles->count(p.uuid)) return true;
            Entity& e = add(p.id, p.type);
            if (removedVehicle == p.id) removedVehicle = Entity::kNobody;
            e.uuid = p.uuid, e.spawnData = p.data, e.base = p.position;
            motion::vehicleMotion(e, p.movement);
            if (living(e.type)) e.bodyYRot = e.oldBodyYRot = e.headYRot = e.oldHeadYRot = p.yHeadRot;
            snap(e, p.position, p.yRot, p.xRot);
            hang(e, registries, true, true);
            if (living(e.type) && entityType(e.type).name != "minecraft:player") e.old = {};  // absSnapTo는 xOld를 바꾸지 않는다
#if MC >= 260400
            if (entityType(e.type).name == "minecraft:armor_stand") e.bodyYRot = e.oldBodyYRot = e.headYRot = e.oldHeadYRot = e.yRot;  // ArmorStand.snapToYRot
#endif
            if (entityType(e.type).name == "minecraft:shulker") e.oldBodyYRot = e.bodyYRot = 0, e.motion = {};
            if (entityType(e.type).name == "minecraft:falling_block") {  // 무늬를 고르는 씨앗. 서버는 기본값이 아닐 때만 보낸다
                static const int startPos = entityField("FallingBlockEntity.DATA_START_POS");
                e.data[std::size_t(startPos)] = Int3{mth::floor(e.pos[0]), mth::floor(e.pos[1]), mth::floor(e.pos[2])};
            }
            return true;
        }
        case in::REMOVE_ENTITIES: {
            const auto ids = packet::RemoveEntities::read(r, registries).ids;
            std::unordered_set<const Entity*> gone;  // 수천 개가 한꺼번에 사라져도 order 는 한 번만 훑는다
            for (const int id : ids) {
                for (const Entity* v = find(playerId); v && v->rides(); v = find(v->vehicle))
                    if (v->vehicle == id) { removedVehicle = id; break; }
                if (const Entity* e = find(id)) unlink(*e), gone.insert(e);
            }
            for (auto* list : {&order, &actors}) list->erase(std::remove_if(list->begin(), list->end(), [&](const Entity* e) { return gone.count(e) != 0; }), list->end());
            for (const int id : ids) all.erase(id);
            return true;
        }
        case in::SET_ENTITY_DATA: {
            auto p = packet::SetEntityData::read(r, registries);
            if (Entity* e = find(p.id)) setData(*e, std::move(p.values));
            return true;
        }
        case in::MOVE_ENTITY_POS: case in::MOVE_ENTITY_POS_ROT: case in::MOVE_ENTITY_ROT: {
            const auto p = packet == in::MOVE_ENTITY_POS ? packet::MoveEntity::readPos(r, registries)
                         : packet == in::MOVE_ENTITY_ROT ? packet::MoveEntity::readRot(r, registries) : packet::MoveEntity::readPosRot(r, registries);
            Entity* e = find(p.id);
            if (!e) return true;
            packet::PositionPath path;
            if (p.hasPos) path = p.delta.decode(e->base), e->base = path.end;
            if (motion::controlled(*e, *this)) return true;
            moveTo(*e, p.hasPos ? &path : nullptr, p.hasRot ? &p.yRot : nullptr, p.hasRot ? &p.xRot : nullptr);
            e->onGround = p.onGround;
            return true;
        }
        case in::ENTITY_POSITION_SYNC: {
            const auto p = packet::EntityPositionSync::read(r, registries);
            Entity* e = find(p.id);
            if (!e) return true;
            e->base = p.path.end;
            if (motion::controlled(*e, *this)) return true;
#if MC >= 260400
            if (living(e->type)) e->glide.head = p.yHeadRot, e->glide.headSteps = 3;
#endif
            const double dx = e->pos[0] - e->base[0], dy = e->pos[1] - e->base[1], dz = e->pos[2] - e->base[2];
            if (dx * dx + dy * dy + dz * dz > 4096 || (context.loaded && !context.loaded(mth::floor(e->pos[0]), mth::floor(e->pos[2])))) {
                // Painting.snapTo는 이전 좌표와 각도를 그대로 두고 붙인 칸만 바꾼다.
                if (entityType(e->type).name == "minecraft:painting") e->pos = e->base;
                else snap(*e, e->base, p.yRot, p.xRot);
                hang(*e, registries, true);
            }
            else moveTo(*e, &p.path, &p.yRot, &p.xRot);
            if (!e->glide.active()) seatPlayer(*e);
            e->onGround = p.onGround;
            return true;
        }
        case in::TELEPORT_ENTITY: {
            const auto p = packet::TeleportEntity::read(r, registries);
            Entity* e = find(p.id);
            const bool former = !e && p.id == removedVehicle;
            if (former) e = find(playerId);
            if (!e) return true;
            using namespace packet;
            const int axis[] = {kX, kY, kZ};
            auto absolute = [&](const Glide::Point& from) {
                Glide::Point to{p.change.position, p.change.yRot, p.change.xRot};
                for (std::size_t i = 0; i < 3; i++) if (p.relatives & axis[i]) to.pos[i] += from.pos[i];
                if (p.relatives & kYRot) to.yRot += from.yRot;
                to.xRot = std::clamp((p.relatives & kXRot ? from.xRot : 0) + to.xRot, -90.0f, 90.0f);
                return to;
            };
            const Glide::Point current = e->glide.active() ? e->glide.target : Glide::Point{e->pos, e->yRot, e->xRot};
            const Glide::Point to = absolute(current);
            const bool local = motion::controlled(*e, *this);
            Double3 v = e->motion;
            if (local && e->id != playerId) v = find(playerId)->motion;
            v = p.change.velocity(v, p.relatives, current.xRot - to.xRot, current.yRot - to.yRot);
            const double dx = current.pos[0] - to.pos[0], dy = current.pos[1] - to.pos[1], dz = current.pos[2] - to.pos[2];
            const bool far = dx * dx + dy * dy + dz * dz > 4096;
            if (entityType(e->type).name == "minecraft:shulker") v = {};
            if (!former) e->onGround = p.onGround;
            if (former || far || (local && !(p.relatives & (kX | kY | kZ)) && context.loaded && !context.loaded(mth::floor(e->pos[0]), mth::floor(e->pos[2])))) {
                setPosition(*e, to.pos);
                hang(*e, registries, true);
                const Glide::Point before = absolute({e->old, e->oldYRot, e->oldXRot});
                e->yRot = to.yRot, e->xRot = to.xRot;
                e->old = before.pos, e->oldYRot = before.yRot, e->oldXRot = before.xRot;
                e->motion = v;
                seatPlayer(*e);
                if (local && e->id != playerId) motion::sendVehicle(*e, context);
            } else {
                const PositionPath path{to.pos, {}};
                moveTo(*e, &path, &to.yRot, &to.xRot);
                e->motion = v;
            }
            return true;
        }
        case in::ROTATE_HEAD: {
            const auto p = packet::RotateHead::read(r, registries);
            if (Entity* e = find(p.id); e && living(e->type)) e->glide.head = p.yHeadRot, e->glide.headSteps = 3;  // LivingEntity.lerpHeadTo
            return true;
        }
#if MC >= 260400
        case in::ADD_ENTITY_MOTION:
#endif
        case in::SET_ENTITY_MOTION: {
            auto p = packet::SetEntityMotion::read(r, registries);
            if (Entity* e = find(p.id)) {
#if MC >= 260400
                if (packet == in::ADD_ENTITY_MOTION) for (std::size_t i = 0; i < 3; i++) p.movement[i] += e->motion[i];
#endif
                if (entityType(e->type).name == "minecraft:shulker") return true;
                if (p.id != playerId && entityType(e->type).name == "minecraft:player") {  // RemotePlayer.lerpMotion
                    e->targetMotion = p.movement;
#if MC >= 260400
                    e->motionSteps = 3;
#else
                    const int interval = entityType(e->type).updateInterval;
                    e->motionSteps = interval == 2147483647 ? 1 : interval + 1;
#endif
                } else {
                    motion::vehicleMotion(*e, p.movement);
                    motion::projectileVelocity(*e);
                }
            }
            return true;
        }
        case in::MOVE_MINECART_ALONG_TRACK: {
            const auto p = packet::MoveMinecart::read(r, registries);
            if (Entity* e = find(p.id); e && e->cart && context.newMinecarts)
                e->cart->pending.insert(e->cart->pending.end(), p.steps.begin(), p.steps.end());
            return true;
        }
        case in::PROJECTILE_POWER: {
            const auto p = packet::ProjectilePower::read(r, registries);
            if (Entity* e = find(p.id)) e->accelerationPower = p.power;
            return true;
        }
        case in::MOVE_VEHICLE: {
            const auto p = packet::MoveVehicle::read(r, registries);
            Entity* v = find(playerId);
            while (v && v->rides()) v = find(v->vehicle);
            if (v && v->id != playerId && motion::controlled(*v, *this)) {
                const Double3& current = v->glide.active() ? v->glide.target.pos : v->pos;
                double distance = 0;
                for (std::size_t i = 0; i < 3; ++i) {
                    const double d = current[i] - p.position[i];
                    distance += d * d;
                }
                if (std::sqrt(distance) > 1e-5f) {
                    v->glide.cancel();
                    Double3 pos = p.position;
                    for (const auto i : {0,2}) pos[i] = std::clamp(pos[i], -3e7, 3e7);
                    snap(*v, pos, std::fmod(p.yRot, 360.0f), std::clamp(p.xRot, -90.0f, 90.0f));
                }
                motion::sendVehicle(*v, context);
            }
            return true;
        }
        case in::TAKE_ITEM_ENTITY: {
            const auto p = packet::TakeItemEntity::read(r, registries);
            Entity* e = find(p.item);
            if (!e || entityType(e->type).name == "minecraft:experience_orb") return true;
            if (entityType(e->type).name == "minecraft:item") {
                static const int item = entityField("ItemEntity.DATA_ITEM");
                if (auto* stack = std::get_if<ItemStack>(&e->data[item]); stack && !stack->empty()) {
                    stack->count = int(unsigned(stack->count) - unsigned(p.amount));
                    ++e->revision;
                    if (!stack->empty()) return true;
                }
            }
            remove(p.item);
            return true;
        }
        case in::SET_EQUIPMENT: {
            auto p = packet::SetEquipment::read(r, registries);
            if (Entity* e = find(p.id); e && living(e->type)) {
                if (p.id == playerId && context.inventory) for (const auto& s : p.slots)
                    context.inventory->setEquipment(s.slot, s.item);
                for (auto& s : p.slots) e->equipment[s.slot] = std::move(s.item);
                e->looks++;
            }
            return true;
        }
        case in::ANIMATE: {
            const auto p = packet::Animate::read(r, registries);
            if (Entity* e = find(p.id); p.action == 0 && e && entityType(e->type).name == "minecraft:player") {
                e->data[std::size_t(entityField("Entity.DATA_POSE"))] = std::string("standing");
                e->data[std::size_t(entityField("LivingEntity.SLEEPING_POS_ID"))] = std::monostate{};
                ++e->revision;
                return true;
            }
            return false;  // 치명타는 입자 쪽에서도 읽는다.
        }
        case in::SWING_ANIMATION: {
            const auto p = packet::SwingAnimation::read(r, registries);
            if (Entity* e = find(p.id); e && living(e->type)) e->startSwing(p.hand != 0, p.swing.type, p.swing.duration);
            return true;
        }
        case in::HURT_ANIMATION: case in::DAMAGE_EVENT: {
            packet::HurtAnimation hurt;
            if (packet == in::HURT_ANIMATION) hurt = packet::HurtAnimation::read(r, registries);
            else hurt.id = packet::DamageEvent::read(r, registries).id;
            if (Entity* e = find(hurt.id)) {
                e->hurtSerial++;
                if (packet == in::HURT_ANIMATION) e->hurtDir = hurt.yaw;
                else ++e->damageSerial, e->damageCooldown = 20;
                if (packet == in::HURT_ANIMATION && (e->cart || e->boatStatus >= 0 || entityType(e->type).name.find("_boat") != std::string::npos ||
                                                     entityType(e->type).name.find("_raft") != std::string::npos)) {
                    static const int time = entityField("VehicleEntity.DATA_ID_HURT"), direction = entityField("VehicleEntity.DATA_ID_HURTDIR"),
                                     damage = entityField("VehicleEntity.DATA_ID_DAMAGE");
                    const float d = value<float>(*e, damage);
                    e->data[std::size_t(time)] = 10;
                    e->data[std::size_t(direction)] = int(0u - unsigned(value<int>(*e, direction)));
                    e->data[std::size_t(damage)] = e->cart ? d + d * 10 : d * 11;
                    ++e->revision;
                }
            }
            return true;
        }
        case in::ENTITY_EVENT: {
            const auto p = packet::EntityEvent::read(r, registries);
            static const int kHealth = entityField("LivingEntity.DATA_HEALTH_ID"), kPlayer = registries.id("minecraft:entity_type", "player");
            Entity* e = find(p.id);
            if (e) ++e->eventSerial, e->lastEvent = p.event, e->eventAge = e->age;
            if (e && p.event == 55 && living(e->type)) {  // 맞바꾸면 서버가 장비 목록을 생략한다.
                if (p.id == playerId && context.inventory) std::swap(context.inventory->hand(), context.inventory->hand(1));
                std::swap(e->equipment["mainhand"], e->equipment["offhand"]);
                ++e->looks;
            }
            if (e && p.event == 3 && living(e->type) && e->type != kPlayer) e->data[std::size_t(kHealth)] = 0.0f, e->revision++;  // 죽었다
            if (e && (p.event == 71 || p.event == 72) && motion::controlled(*e, *this)) {
                const auto& type = entityType(e->type).name;
                if (type.find("_boat") != std::string::npos || type.find("_raft") != std::string::npos)
                    e->motion[1] = p.event == 71 ? e->motion[1] - 0.7 : 0.6;
            }
            return false;  // 소리와 입자를 내는 쪽도 봐야 한다
        }
        case in::UPDATE_ATTRIBUTES: {
            const auto p = packet::UpdateAttributes::read(r, registries);
            Entity* e = find(p.id);
            if (!e) return true;
            for (auto a : p.attributes) {  // AttributeInstance.calculateValue
                // 내 달리기 보정은 PlayerPhysics 가 붙인다. 서버가 돌려준 같은 것을 또 세면 두 번 빨라진다
                if (p.id == playerId) a.modifiers.erase(std::remove_if(a.modifiers.begin(), a.modifiers.end(), [](const auto& m) { return m.id == "minecraft:sprinting"; }), a.modifiers.end());
                const bool strider = a.name == "minecraft:movement_speed" && entityType(e->type).name == "minecraft:strider"
                                  && !(value<int>(*e, entityField("Mob.DATA_MOB_FLAGS_ID")) & 1);
                if (strider) a.modifiers.erase(std::remove_if(a.modifiers.begin(), a.modifiers.end(), [](const auto& m) { return m.id == "minecraft:suffocating"; }), a.modifiers.end());
                double base = a.base;
                for (const auto& m : a.modifiers) if (m.operation == 0) base += m.amount;
                double value = base;
                for (const auto& m : a.modifiers) if (m.operation == 1) value += base * m.amount;
                // 용암 경계를 건널 때마다 서버의 속성 보정을 다시 풀 필요가 없다.
                double cold = value + base * -0.34f;
                for (const auto& m : a.modifiers) if (m.operation == 2) value *= 1 + m.amount, cold *= 1 + m.amount;
                if (a.name == "minecraft:scale" && e->eyeBeforeScale < 0) e->eyeBeforeScale = motion::size(*e).eyeHeight;
                const int id = registries.id("minecraft:attribute", a.name);
                if (unsigned(id) >= std::size(attributeRanges)) throw ProtocolError("알 수 없는 속성");
                const auto& range = attributeRanges[id];
                auto limit = [&](double x) { return std::isnan(x) ? range[0] : std::clamp(x, range[0], range[1]); };
                e->attributes[a.name] = limit(value);
                if (strider) e->coldSpeed = limit(cold);
                if (e->id == playerId) baseAttributes[a.name] = limit(a.base);
            }
            e->looks++;
            return true;
        }
        case in::SET_PASSENGERS: {
            justBoarded = false;
            const auto p = packet::SetPassengers::read(r, registries);
            Entity* v = find(p.vehicle);
            if (!v) return true;
            const auto& name = entityType(v->type).name;
            const Entity* player = find(playerId);
            while (player && player->rides() && player->vehicle != v->id) player = find(player->vehicle);
            const bool mounted = player && player->vehicle == v->id;
            for (const int id : v->passengers)
                if (Entity* rider = find(id)) {
                    rider->vehicle = Entity::kNobody;
                    if (entityType(rider->type).name == "minecraft:shulker") rider->bodyYRot = rider->oldBodyYRot = 0;
                }
            v->passengers.clear();
            if (name == "minecraft:marker" || name == "minecraft:ominous_item_spawner") return true;
            for (const int id : p.passengers)
                if (Entity* rider = find(id)) {
                    Entity* mount = v;
                    if (name == "minecraft:hoglin" && entityType(rider->type).name == "minecraft:piglin" && value<bool>(*rider, entityField("Piglin.DATA_BABY_ID"))) {
                        for (int j = 0; j < 2 && !mount->passengers.empty(); ++j) mount = find(mount->passengers.front());
                    }
                    if (rider->vehicle == mount->id) continue;
                    const Entity* ancestor = mount;
                    while (ancestor && ancestor != rider) ancestor = ancestor->rides() ? find(ancestor->vehicle) : nullptr;
                    if (ancestor) continue;
                    if (Entity* before = rider->rides() ? find(rider->vehicle) : nullptr)
                        before->passengers.erase(std::remove(before->passengers.begin(), before->passengers.end(), id), before->passengers.end());
                    rider->vehicle = mount->id;
                    mount->passengers.push_back(id);
                    motion::mountRider(*rider, *mount);
                    if (id == playerId) {
                        removedVehicle = Entity::kNobody;
                        justBoarded = !mounted;
                        if (v->cart) v->playerRotation = v->cartRotation;
                        if (!mounted && (name.find("_boat") != std::string::npos || name.find("_raft") != std::string::npos))
                            rider->oldYRot = rider->yRot = rider->headYRot = v->yRot;
                    }
                }
            return true;
        }
        default: return false;
    }
}

}  // namespace mc
