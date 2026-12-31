#include "entity_render.h"
#include "dressing.h"
#include "entity_look.h"
#include "json.h"
#include "pack.h"
#include <algorithm>
#include <emmintrin.h>

namespace mc {
namespace {
const Nbt* field(const EntityView& v, std::string_view key) {
    const auto it = v.data.lookup(key);
    return it == v.data.end() ? nullptr : &it->second;
}

std::string_view tail(std::string_view name) { return name.substr(name.rfind('.') + 1); }

void normalize(EntityView& v) {
    if (v.type.compare(0, 10, "minecraft:") == 0) v.type.erase(0, 10);
    v.pose = v.str("DATA_POSE", v.pose);
    for (char& c : v.pose) if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
    const int flags = v.i("DATA_SHARED_FLAGS_ID");
    v.crouching = v.crouching || v.pose == "crouching";
    v.invisible = v.invisible || (flags & 32);
    v.glowing = v.glowing || (flags & 64) || v.i("outlineColor");
    v.frozen = v.frozen || v.i("DATA_TICKS_FROZEN") >= v.i("ticksRequiredToFreeze", 140);
    v.spin = v.spin || (v.i("DATA_LIVING_ENTITY_FLAGS") & 4);
    v.baby = v.baby || v.i("DATA_BABY_ID") || v.i("DATA_BABY");
    v.scale = v.f("minecraft:scale", v.scale);
    if (v.name.empty()) v.name = v.str("DATA_CUSTOM_NAME");
}
}  // namespace

const Json& EntityCallbacks::file(const std::string& id, bool meta) const {
    const auto [it, fresh] = files->try_emplace(meta ? id + ".mcmeta" : id);
    if (!fresh || !resources) return it->second;
    try {
        if (meta) {
            if (const auto text = resources->readMeta(id)) it->second = Json::first(*text);
        } else if (const auto raw = resources->read(id)) {
            Json read = Json::parse(*raw);
            if (id.find(":equipment/") != id.npos)  // 층 하나가 틀리면 그 장비 정의가 통째로 없는 것이다 (EquipmentClientInfo.CODEC)
                for (const auto& kind : read.at("layers").fields())
                    for (const Json& layer : kind.second.items()) layer.at("texture").string();
            it->second = std::move(read);
        }
    } catch (const JsonError&) {}
    return it->second;
}

std::size_t EntityData::index(std::string_view key, bool loose) const {
    if (items.empty()) return 0;
    std::size_t found = items.size();
    const __m128i want = _mm_set1_epi32(int(quickHash(dotted ? tail(key) : key)));
    for (std::size_t at = 0; at < items.size(); at += 4) {  // hashes 는 넷씩 채워져 있다
        const int hits = _mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(&hashes[at])), want)));
        if (!hits) continue;
        for (std::size_t i = at; i < std::min(at + 4, items.size()); i++) {
            if (!(hits >> (i - at) & 1)) continue;
            if (items[i].first == key) return i;
            if (loose && found == items.size() && tail(items[i].first) == key) found = i;
        }
    }
    return found;
}

std::size_t EntityData::erase(std::string_view key) {
    const std::size_t i = index(key, false);
    if (i == items.size()) return 0;
    items.erase(items.begin() + std::ptrdiff_t(i)), hashes.erase(hashes.begin() + std::ptrdiff_t(i));
    hashes.resize((items.size() + 3) / 4 * 4);
    revision++;
    return 1;
}

Nbt& EntityData::operator[](std::string_view key) {
    const std::size_t i = index(key, false);
    if (i == items.size()) {
        items.emplace_back(std::string(key), Nbt());
        hashes.resize((items.size() + 3) / 4 * 4);
        hashes[i] = quickHash(tail(key));
        dotted = dotted || key.find('.') != key.npos;
    }
    revision++;
    return items[i].second;
}

void EntityData::set(std::string_view key, std::int64_t value) {
    if (const std::size_t i = index(key, false); i != items.size() && items[i].second.type == Nbt::Long && items[i].second.integer == value) return;
    Nbt& n = (*this)[key];
    n.type = Nbt::Long, n.integer = value;
}

int EntityView::i(std::string_view key, int fallback) const {
    auto n = field(*this, key);
    return n && n->isNumber() ? n->i32() : fallback;
}
float EntityView::f(std::string_view key, float fallback) const {
    auto n = field(*this, key);
    return n && n->isNumber() ? float(n->number()) : fallback;
}
std::string EntityView::str(std::string_view key, std::string fallback) const {
    auto n = field(*this, key);
    return n && n->type == Nbt::String ? n->text : fallback;
}
const ItemStack& EntityView::item(std::string_view slot) const {
    static const ItemStack empty;
    auto it = equipment.find(slot);
    if (it == equipment.end()) return empty;
    if (look) {  // 애드온이 떼어 낸 것은 들거나 입지 않은 것과 같다. 가슴은 겉날개일 수도 있어 humanoidLayers 가 고른다
        const bool hand = slot == "mainhand" || slot == "offhand", clothes = slot == "head" || slot == "legs" || slot == "feet" || (slot == "body" && type != "sulfur_cube");
        if ((hand && look->has(EntityLook::NoItems)) || (clothes && look->has(EntityLook::NoArmor))) return empty;
    }
    return it->second;
}

bool EntityView::startSwing(bool offhand, std::string typeName, int duration) {
    if (swingTicks > 0 && swingTicks <= swingDuration / 2) return false;
    for (char& c : typeName) if (c >= 'a' && c <= 'z') c = char(c - ('a' - 'A'));
    if (swingTicks < 0 || (i("offhandSwing") != 0) != offhand || str("swingType", "WHACK") != typeName || duration != swingDuration)
        attack = prevAttack = 0;
    auto& hand = data["offhandSwing"];
    hand.type = Nbt::Byte;
    hand.integer = offhand;
    auto& kind = data["swingType"];
    kind.type = Nbt::String;
    kind.text = std::move(typeName);
    swingDuration = duration;
    swingTicks = 0;
    return true;
}

bool EntityView::flying() const { return i("isFallFlying", i("DATA_SHARED_FLAGS_ID") & 128) != 0; }
bool EntityView::visuallySwimming() const {
    // 활공이 끝나고도 자세가 남은 동안은 수영으로 보간한다.
    const auto p = str("DATA_POSE", pose);
    return i("isVisuallySwimming", p == "swimming" || p == "SWIMMING" || (!flying() && (p == "fall_flying" || p == "FALL_FLYING"))) != 0;
}

void tick(EntityView& v) {
    ++v.tickCount;
    if (v.hurtTime > 0) --v.hurtTime;
    if (v.deathTime > 0) ++v.deathTime;
    v.prevAttack = v.attack;
    if (v.swingTicks >= 0 && v.swingTicks <= v.swingDuration) {
        if (v.swingDuration > 0) v.attack = float(v.swingTicks) / float(v.swingDuration);
        ++v.swingTicks;
    } else {
        v.swingTicks = -1;
        v.attack = 0;
    }
    v.prevSwim = v.swim;
    v.swim = std::clamp(v.swim + (v.visuallySwimming() ? 0.09f : -0.09f), 0.f, 1.f);
    v.prevWalkSpeed = v.walkSpeed;
    if (v.riding || v.deathTime > 0) v.walkSpeed = v.walkPos = 0;
    else {
        const double x = v.pos[0] - v.prevPos[0], y = v.i("walkUseY") ? v.pos[1] - v.prevPos[1] : 0, z = v.pos[2] - v.prevPos[2];
        const float distance = float(std::sqrt(x*x + y*y + z*z));
        float speed = std::min(distance * 4, 1.f), rate = 0.4f;
        if (v.type == "frog") speed = v.pose == "long_jumping" ? 0.f : std::min(distance * 25, 1.f);
        if (v.type == "creaking") speed = std::min(distance * 25, 3.f);
        if (v.type == "camel" || v.type == "camel_husk") {
            speed = v.pose == "standing" && !v.animations.count("dashAnimationState") ? std::min(distance * 6, 1.f) : 0.f;
            rate = .2f;
        }
        v.walkSpeed = mth::lerp(rate, v.walkSpeed, speed);
        v.walkPos += v.walkSpeed;
    }
    if (v.type.compare(0, 10, "minecraft:") == 0) v.type.erase(0, 10);
    entity::tickAvatar(v);
    entity::tickObjects(v);
    entity::tickMobs(v);
}

namespace entity {
void Render::livingStart() {
    if (v.pose == "sleeping") {
        const int dir = v.i("bedOrientation", -1);
        const float d = v.eyeHeight - 0.1f;
        pose.translate(dir == 4 ? d : dir == 5 ? -d : 0, 0, dir == 2 ? d : dir == 3 ? -d : 0);
    }
    pose.scale(v.scale, v.scale, v.scale);
}

void Render::rotations(float flip, bool shake) {
    float y = bodyRot;
    if (shake || v.frozen) y += float(std::cos(double(std::floor(age) * 3.25f)) * 3.141592653589793 * 0.4f);
    if (v.pose != "sleeping") pose.rotateY((180 - y) * kDegToRad);
    if (death > 0) {
        const float fall = std::min(std::sqrt((death - 1) / 20 * 1.6f), 1.f);
        pose.rotateZ(fall * flip * kDegToRad);
    } else if (v.spin) {
        pose.rotateX((-90 - xRot) * kDegToRad).rotateY(age * -75 * kDegToRad);
    } else if (v.pose == "sleeping") {
        const int dir = v.i("bedOrientation", -1);
        const float angle = dir == 2 ? 270 : dir == 3 ? 90 : dir == 4 ? 0 : dir == 5 ? 180 : y;
        pose.rotateY(angle * kDegToRad).rotateZ(flip * kDegToRad).rotateY(270 * kDegToRad);
    } else if (upsideDown) {
        pose.translate(0, (v.height + 0.1f) / v.scale, 0).rotateZ(180 * kDegToRad);
    }
}

void Render::livingEnd(float x, float y, float z) {
    pose.scale(-1,-1,1).scale(x,y,z).translate(0,-1.501f,0);
}

void Render::submit(Features::Phase phase, Features::Kind kind, RenderType type, const std::string& texture, Bytes bytes, float distanceSq, int order) const {
    if (!type.texture && cb.texture && !texture.empty()) type.texture = cb.texture(texture);
    if (cb.observe) cb.observe(phase, kind, type, texture, bytes, order);
    if (features && !bytes.empty()) {
        if (distanceSq < 0) distanceSq = distanceSqOf(pose.pose);
        features->submit(phase, kind, distanceSq, order).vertices(type) = std::move(bytes);
    }
}

void Render::submitOutlined(Features::Phase phase, Features::Kind kind, RenderType type, const std::string& texture, Bytes bytes,
                            float distanceSq, int order, bool affectsOutline) const {
    const std::string& pipeline = type.pipeline;
    const bool only = pipeline == "outline";
    const std::uint32_t color = affectsOutline ? outlineColor() : 0;
    const bool glow = color && (only || pipeline.compare(0,7,"entity_") == 0 || pipeline.compare(0,6,"armor_") == 0);
    Bytes edges;
    if (glow) {
        if (!type.texture && cb.texture) type.texture = cb.texture(texture);
        // 최종 UV를 써야 트림과 외곽선이 같은 아틀라스 영역을 가리킨다.
        edges.reserve(bytes.size() / 36 * 24);
        for (std::size_t i = 0; i < bytes.size(); i += 36) {
            edges.insert(edges.end(), &bytes[i], &bytes[i+12]);
            edges.insert(edges.end(), &bytes[i+16], &bytes[i+24]);
            edges.insert(edges.end(), {std::uint8_t(color>>16), std::uint8_t(color>>8), std::uint8_t(color), std::uint8_t(color>>24)});
        }
    }
    if (!only) submit(phase, kind, type, texture, std::move(bytes), distanceSq, order);
    if (glow) {
        submit(Features::Outline, kind, outlineOf(type), texture, std::move(edges), distanceSq, order);
    }
}

// 이름에서 바로 나오는 성질. 이름마다 한 번만 본다
struct PipelineTraits {
    bool sort, dissolve, outlined, culled, only;
    const char* glint;
    int vertexSize;
    explicit PipelineTraits(const std::string& p) {
        sort = p.find("translucent") != p.npos || p == "eyes" || p == "energy_swirl" || p == "breeze_wind";
        dissolve = p == "entity_cutout_dissolve";
        only = p == "outline";
        outlined = only || p.compare(0, 7, "entity_") == 0 || p.compare(0, 6, "armor_") == 0 || p.compare(0, 5, "item_") == 0;
        culled = p == "entity_cutout_cull" || p == "entity_solid" || p == "entity_solid_glint" || p == "entity_translucent_cull";
        glint = p.find("_glint") == p.npos ? nullptr : p == "entity_solid_glint" ? "textures/misc/enchanted_glint_item.png" : "textures/misc/enchanted_glint_armor.png";
        vertexSize = p == "glint" ? 20 : 36;
    }
};

static const PipelineTraits& traitsOf(const PipelineName& name) {
    static std::unordered_map<const std::string*, PipelineTraits> known;
    const auto it = known.find(&name.str());
    return it != known.end() ? it->second : known.emplace(&name.str(), PipelineTraits(name.str())).first->second;
}

RenderType outlineOf(const RenderType& type) {
    static const PipelineName kCulled = "outline_cull", kBoth = "outline_no_cull";
    RenderType outline;
    outline.pipeline = traitsOf(type.pipeline).culled ? kCulled : kBoth;
    outline.texture = type.texture;
    outline.vertexSize = 24;
    return outline;
}

const ModelPlacement& Render::placed(const EntityModel& body) const {
    static ModelPlacement at;
    static const Render* owner = nullptr;
    if (owner != this || stood != &body) owner = this, stood = &body, at.place(body, pose);
    return at;
}

void Render::draw(const EntityModel& model, const EntityPose& p, const std::string& texture, PipelineName pipeline, int light,
                  int overlayCoords, std::uint32_t color, const gpu::Texture* handle, const Mat4& textureMatrix, int order, bool affectsOutline, const Float4* uv) const {
    if (const EntityLook* l = v.look; l && (l->color != 0xffffffff || l->opacity < 1)) {  // 비치게 할 때는 바닐라가 투명한 동료를 그리는 파이프라인으로
        static const PipelineName kThin = "entity_translucent", kThinCulled = "entity_translucent_cull", kThinGlint = "item_translucent_glint";  // 비치면서 반짝이는 것은 아이템의 파이프라인뿐이다
        if (const PipelineTraits& was = traitsOf(pipeline); l->opacity < 1 && was.outlined && !was.sort && !was.only && !was.dissolve) pipeline = was.glint ? kThinGlint : was.culled ? kThinCulled : kThin;
        color = multiply(color, (l->color & 0xffffff) | (traitsOf(pipeline).sort ? std::uint32_t(l->opacity * 255) : 255u) << 24);
    }
    const PipelineTraits& is = traitsOf(pipeline);
    RenderType type;
    type.pipeline = pipeline;
    type.texture = handle;
    type.textureMatrix = textureMatrix;
    type.sort = is.sort;
    type.vertexSize = is.vertexSize;
    static const PipelineName kGlint = "glint";
    type.pulled = pipeline == kGlint && texture == "textures/misc/enchanted_glint_armor.png";
    if (cb.texture && is.glint) type.glint = cb.texture(is.glint);
    if (cb.texture && is.dissolve) type.mask = cb.texture("textures/entity/enderdragon/dragon_exploding.png");
    // 늑대 갑옷의 균열은 면을 정렬해도 불투명 단계에 속한다.
    static const PipelineName kCracks = "armor_translucent";
    const auto phase = type.sort && !(pipeline == kCracks) ? Features::TranslucentModels : Features::Solid;
    if (direct()) {
        if (!type.texture && cb.texture && !texture.empty()) type.texture = cb.texture(texture);
        const bool outlined = affectsOutline && is.outlined;
        if (recording) recording->add(models, model, type, phase, order, overlayCoords, color, outlined, uv);
        static ModelPlacement scratch;
        const ModelPlacement* at = &p == &pose && stood == &model ? &placed(model) : nullptr;
        if (!at) scratch.place(model, p), at = &scratch;
        const float distance = distanceSqOf(p.pose);
        if (!is.only) model.submit(features->submit(phase, Features::Model, distance, order), type, *at, light, overlayCoords, color, uv ? &models : nullptr, uv);
        if (const std::uint32_t edge = outlined ? outlineColor() : 0) model.submit(features->submit(Features::Outline, Features::Model, distance, order), outlineOf(type), *at, light, overlayCoords, edge, uv ? &models : nullptr, uv);
        return;
    }
    Bytes bytes;
    model.render(bytes, p, light, overlayCoords, color);
    submitOutlined(phase, Features::Model, type, texture, std::move(bytes), distanceSqOf(p.pose), order, affectsOutline);
}

void Render::body(const EntityModel& model, const std::string& texture, PipelineName pipeline, std::uint32_t color, const gpu::Texture* handle, int order) const {
    if (v.invisible) {
        if (v.seeInvisible) {
            pipeline = "entity_translucent_cull";
            color = (color & 0xffffff) | (((color >> 24) * 38 / 255) << 24);
        } else if (v.glowing) pipeline = "outline";
        else return;
    }
    if (direct()) placed(model);
    draw(model, pose, texture, pipeline, v.light, overlay, color, handle, {}, order);
}
}  // namespace entity

static bool prepared(const EntityModels& models, const EntityView& v, Features* features, const EntityCallbacks& callbacks) {
    const float t = v.partialTick;
    entity::Render r{models, v, features, callbacks, {}};
    auto coord = [&](int i) { return float(mth::lerp(double(t), v.prevPos[i], v.pos[i]) - v.camera[i]); };
    if (v.parent) r.pose = *v.parent;
    else r.pose.translate(coord(0), coord(1), coord(2));
    r.age = float(v.tickCount) + t;
    r.pitch = t == 1 ? v.pitch : mth::lerp(t, v.prevPitch, v.pitch);
    r.yaw = t == 1 ? v.yaw : mth::rotLerp(t, v.prevYaw, v.yaw);
    r.bodyRot = mth::rotLerp(t, v.prevBodyYaw, v.bodyYaw);
    const float head = mth::rotLerp(t, v.prevHeadYaw, v.headYaw);
    if (v.riding && field(v, "vehicleBodyYaw")) {
        const float body = mth::rotLerp(t, v.f("vehiclePrevBodyYaw"), v.f("vehicleBodyYaw"));
        const float diff = std::clamp(mth::wrapDegrees(head - body), -85.f, 85.f);
        r.bodyRot = head - diff;
        if (std::abs(diff) > 50) r.bodyRot += diff * 0.2f;
    }
    const bool avatar = v.type == "player" || v.type == "mannequin";
    r.upsideDown = (v.name == "Dinnerbone" || v.name == "Grumm") && (!avatar || (v.i("DATA_PLAYER_MODE_CUSTOMISATION", 127) & 1));
    r.yRot = mth::wrapDegrees(head - r.bodyRot);
    r.xRot = r.pitch;
    if (r.upsideDown) r.xRot *= -1, r.yRot *= -1;
    if (!v.riding && v.deathTime <= 0) {
        r.walkPos = (v.walkPos - v.walkSpeed * (1 - t)) * v.f("walkPositionScale", v.baby ? 3.f : 1.f);
        r.walkSpeed = std::min(mth::lerp(t, v.prevWalkSpeed, v.walkSpeed), 1.f);
    }
    r.swim = mth::lerp(t, v.prevSwim, v.swim);
    r.attack = mth::lerp(t, v.prevAttack, v.attack < v.prevAttack ? v.attack + 1 : v.attack);
    r.death = v.deathTime > 0 ? float(v.deathTime) + t : 0;
    r.overlay = v.hurtTime > 0 || v.deathTime > 0 ? 3 << 16 : kNoOverlay;
    const auto origin = r.pose;
    const bool rendered = entity::humanoid(r) || entity::objects(r) || entity::mobs(r) || entity::other(r);
    if (rendered) {
        r.pose = origin;
        entity::effects(r);
    }
    return rendered;
}

bool renderEntity(const EntityModels& models, const EntityView& input, Features* features, const EntityCallbacks& callbacks) {
    EntityView v = input;
    return renderEntity(models, v, features, callbacks);
}

bool renderEntity(const EntityModels& models, EntityView& v, Features* features, const EntityCallbacks& callbacks) {
    // 그리는 동안만 값을 다듬는다. 통째로 베끼면(지도 두 개) 엔티티가 많을 때 그리는 것보다 비싸다
    if (v.revision >= 0 || (!v.data.size() && v.pose == "standing" && v.type.compare(0,10,"minecraft:") != 0))
        return prepared(models,v,features,callbacks);
    struct Restore {
        EntityView& v;
        std::string type = v.type, pose = v.pose, name = v.name;
        bool flags[6] = {v.crouching, v.invisible, v.glowing, v.frozen, v.spin, v.baby};
        float scale = v.scale;
        ~Restore() {
            v.type.swap(type), v.pose.swap(pose), v.name.swap(name), v.scale = scale;
            v.crouching = flags[0], v.invisible = flags[1], v.glowing = flags[2], v.frozen = flags[3], v.spin = flags[4], v.baby = flags[5];
        }
    } restore{v};
    normalize(v);
    return prepared(models,v,features,callbacks);
}
}  // namespace mc
