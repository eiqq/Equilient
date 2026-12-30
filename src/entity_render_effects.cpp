#include "entity_look.h"
#include "entity_render.h"

#include <algorithm>
#include <string_view>
#include <unordered_map>

namespace mc::entity {
namespace {

void leash(const Render& r, EntityPose p, const EntityLeash& line) {
    Float3 d;
    for (int j = 0; j < 3; ++j) {
        const double pos = mth::lerp(double(r.v.partialTick), r.v.prevPos[j], r.v.pos[j]);
        d[j] = float(line.end[j] - (pos + line.offset[j]));
    }
    const float factor = (1.0f / std::sqrt(d[0]*d[0]+d[2]*d[2]))*0.05f/2;
    const float dx = d[2]*factor, dz = d[0]*factor;
    p.translate(float(line.offset[0]), float(line.offset[1]), float(line.offset[2]));
    struct Vertex { Float3 position; std::uint8_t color[4]; int light; };
    static_assert(sizeof(Vertex) == 20);
    Bytes bytes;
    bytes.reserve(100*sizeof(Vertex));
    for (bool backwards : {false, true}) for (int i = 0; i <= 24; ++i) {
        const int k = backwards ? 24-i : i;
        const float t = float(k)/24;
        auto level = [&](int shift) {
            return int(mth::lerp(t, float(line.startLight >> shift & 15), float(line.endLight >> shift & 15))) << shift;
        };
        const float c = k%2 == int(backwards) ? 0.7f : 1.0f;
        const float x = d[0]*t, z = d[2]*t, f = backwards ? 0.0f : 0.05f;
        float y = d[1]*t;
        if (line.slack) y = d[1] > 0 ? y*t : d[1] - d[1]*(1-t)*(1-t);
        auto put = [&](Float3 pos) {
            Vertex vertex{p.point(pos), {std::uint8_t(0.5f*c*255), std::uint8_t(0.4f*c*255), std::uint8_t(0.3f*c*255), 255}, level(4) | level(20)};
            const auto* raw = reinterpret_cast<const std::uint8_t*>(&vertex);
            bytes.insert(bytes.end(), raw, raw + sizeof vertex);
        };
        put({x-dx, y+f, z+dz});
        put({x+dx, y+0.05f-f, z-dz});
    }
    RenderType type;
    type.pipeline = "leash";
    type.vertexSize = sizeof(Vertex);
    r.submit(Features::Solid, Features::Leash, type, "", std::move(bytes));
}

bool framed(const EntityView& v) { return v.type == "item_frame" || v.type == "glow_item_frame"; }

// ItemFrameRenderer.getRenderOffset: 액자의 이름과 불꽃은 벽이 아니라 그 앞에서 시작한다
EntityPose outside(const EntityView& v, EntityPose p) {
    if (!framed(v)) return p;
    static constexpr float stepX[] = {0, 0, 0, 0, -0.3f, 0.3f}, stepZ[] = {0, 0, -0.3f, 0.3f, 0, 0};
    const int dir = std::clamp(v.i("direction", v.i("spawnData", int(Direction::South))), 0, 5);
    const auto at = [&](int i, double by) { return float(mth::lerp(double(v.partialTick), v.prevPos[i], v.pos[i]) - v.camera[i] + by); };
    return p = {}, p.translate(at(0, stepX[dir]), at(1, -0.25), at(2, stepZ[dir]));
}

void flames(const Render& r, EntityPose p) {
    const auto& v = r.v;
    const bool fire = (v.i("DATA_SHARED_FLAGS_ID") & 1) && !v.i("isSpectator") && v.type != "falling_block";
    if (!r.cb.sprite || !v.i("displayFireAnimation", fire) || !(v.width > 0 && v.height > 0) || (v.look && v.look->has(EntityLook::NoFire))) return;
    const float scale = v.width*1.4f;
    float h = v.height/scale;
    if (!std::isfinite(h) || h > 1000000) return;
    p = outside(v, p);
    const auto& q = v.cameraRotation;
    const float inv = 1/std::sqrt(q.y*q.y + q.w*q.w);
    // 시점의 위아래 기울기를 버리고 수직축 회전만 쓴다.
    p.scale(scale, scale, scale).rotate({0, q.y*inv, 0, q.w*inv}).translate(0, 0, 0.3f-float(int(h))*0.02f);
    const Float4 fireUv[] = {r.cb.sprite("block/fire_0"), r.cb.sprite("block/fire_1")};
    const int light = (v.light & 0xff0000) | 0xf0;
    const QuadWriter writer(p.pose);
    const auto normal = p.transformNormal({0, 1, 0});
    Bytes bytes;
    float radius = 0.5f, y = 0, z = 0;
    for (int i = 0; h > 0; ++i) {
        auto uv = fireUv[i%2];
        if ((i/2)%2 == 0) std::swap(uv[0], uv[2]);
        auto put = [&](float x, float dy, float u, float t) {
            writer.vertex(bytes, p.point({x, dy-y, z}), 0xffffffff, u, t, kNoOverlay, light, normal);
        };
        put(-radius, 0, uv[2], uv[3]);
        put(radius, 0, uv[0], uv[3]);
        put(radius, 1.4f, uv[0], uv[1]);
        put(-radius, 1.4f, uv[2], uv[1]);
        h -= 0.45f;
        y -= 0.45f;
        radius *= 0.9f;
        z -= 0.03f;
    }
    RenderType type;
    type.pipeline = "entity_cutout_cull";
    r.submit(Features::Solid, Features::Flame, type, "textures/atlas/blocks.png", std::move(bytes));
}

float defaultShadow(const EntityView& v) {
    const auto& t = v.type;
    if (t == "item" || t == "experience_orb") return 0.15f;
    if (t == "falling_block" || t == "tnt" || t == "end_crystal" || t == "ender_dragon") return 0.5f;
    if (t.find("_boat") != std::string::npos || t.find("_raft") != std::string::npos) return 0.8f;
    if (t.find("minecart") != std::string::npos) return 0.7f;
    if (t == "slime" || t == "magma_cube" || t == "sulfur_cube") return v.f("size", v.f("ID_SIZE", 1))*0.25f;
    if (t == "pufferfish") return 0.1f + v.f("puffState", v.f("PUFF_STATE"))*0.1f;
    if (t == "player" || t == "mannequin") return 0.5f*v.scale;
    static const std::pair<float, const char*> groups[] = {
        {0.14f, " tadpole "},
        {0.15f, " tropical_fish "},
        {0.25f, " bat "},
        {0.3f, " chicken vex frog parrot rabbit cod endermite silverfish "},
        {0.4f, " cat allay ocelot fox bee salmon armadillo "},
        {0.5f, " zombie zombie_villager drowned husk frostbite skeleton wither_skeleton bogged stray parched creeper enderman villager wandering_trader "
               "wolf piglin piglin_brute zombified_piglin blaze pillager witch vindicator evoker illusioner strider axolotl copper_golem snow_golem guardian breeze "},
        {0.56f, " cave_spider "},
        {0.6f, " creaking "},
        {0.7f, " sheep cow mooshroom iron_golem pig turtle squid glow_squid dolphin llama trader_llama camel camel_husk nautilus zombie_nautilus hoglin zoglin goat "},
        {0.75f, " horse skeleton_horse zombie_horse donkey mule phantom "},
        {0.8f, " spider "},
        {0.9f, " warden panda polar_bear "},
        {1.0f, " wither "},
        {1.1f, " sniffer ravager "},
        {1.2f, " elder_guardian "},
        {1.5f, " ghast "},
        {2.0f, " happy_ghast "}
    };
    static const auto radii = [] {  // 이름마다의 반지름
        std::unordered_map<std::string_view, float> out;
        for (const auto& [radius, names] : groups)
            for (std::string_view rest = names; !rest.empty();) {
                const std::size_t end = std::min(rest.find(' '), rest.size());
                if (end) out.emplace(rest.substr(0, end), radius);
                rest.remove_prefix(std::min(end + 1, rest.size()));
            }
        return out;
    }();
    if (const auto group = radii.find(t); group != radii.end()) {
        const float baby = t == "goat" ? 0.55f : t == "turtle" ? 0.3f : t == "camel" || t == "armadillo" ? 0.6f :
                           t == "dolphin" ? 0.65f : t == "happy_ghast" ? 0.2375f : 0.5f;
        float radius = group->second*v.scale*v.f("ageScale", v.baby ? baby : 1.0f);
        if (v.baby && (t == "villager" || t == "strider")) radius *= 0.5f;
        if (v.baby && t == "turtle") radius *= 0.83f;
        return radius;
    }
    return 0;
}

}  // namespace

void shadow(Features* features, const EntityCallbacks& cb, const EntityPose& pose, const std::array<double,3>& pos,
            double distSq, float radius, float strength, float ambient) {
    radius = std::min(32.0f, radius);
    const float power = float((1 - distSq/256)*strength);
    if (!(radius > 0 && power > 0)) return;
    const float depth = std::min(power/0.5f - 1, radius);
    const auto& [cx, cy, cz] = pos;
    const QuadWriter writer(pose.pose);
    static const std::string texture = "textures/misc/shadow.png";
    RenderType type;
    Bytes observed;
    Bytes* bytes = nullptr;
    for (int z = mth::floor(cz-radius); z <= mth::floor(cz+radius); ++z)
    for (int x = mth::floor(cx-radius); x <= mth::floor(cx+radius); ++x)
    for (int y = mth::floor(cy-depth); y <= mth::floor(cy); ++y) {
        // 충돌이 꽉 찬 아래 블록의 윤곽과 바로 위의 밝기가 필요하다.
        const auto b = cb.shadowBlock(x, y-1, z);
        if (b.brightness <= 3 || b.opacity <= 0) continue;
        if (!bytes) {
            static const PipelineName pipeline = "entity_shadow";
            type.pipeline = pipeline;
            if (cb.texture) type.texture = cb.texture(texture);
            bytes = features ? &features->submit(Features::Shadows, Features::Shadow, distanceSqOf(pose.pose)).vertices(type) : &observed;
        }
        const float level = float(b.brightness)/15;
        const float brightness = mth::lerp(ambient, level/(4-3*level), 1.0f);
        const float alpha = std::clamp((power - float(cy-y)*0.5f)*0.5f*brightness, 0.0f, 1.0f);
        const auto color = (std::uint32_t(alpha*b.opacity*255) << 24) | 0xffffff;
        const float x0 = float(x-cx)+b.min[0], x1 = float(x-cx)+b.max[0], y0 = float(y-cy)+b.min[1];
        const float z0 = float(z-cz)+b.min[2], z1 = float(z-cz)+b.max[2];
        auto put = [&](float a, float c) {
            writer.vertex(*bytes, pose.point({a, y0, c}), color, -a/2/radius+0.5f, -c/2/radius+0.5f, kNoOverlay, kFullBright, {0,1,0});
        };
        put(x0, z0);
        put(x0, z1);
        put(x1, z1);
        put(x1, z0);
    }
    if (bytes && cb.observe) cb.observe(Features::Shadows, Features::Shadow, type, texture, *bytes, 0);
}

namespace {
// 이름과 팀 규칙은 dress에서 이미 보관한다.
const std::string& label(const EntityView& v, std::string_view key, const std::string& fallback) {
    const auto it = v.data.lookup(key);
    return it != v.data.end() && it->second.type == Nbt::String ? it->second.text : fallback;
}

bool visibleName(const EntityView& v, bool discrete, double distSq) {
    const bool shown = v.i("DATA_CUSTOM_NAME_VISIBLE") != 0;
    if (v.type == "armor_stand") return shown;
    const bool picked = v.i("crosshairPick") != 0;
    const bool hud = !v.i("hideHud");
    if (framed(v)) return hud && picked;
    if (v.type != "player" && !picked && !shown) return false;
    if (v.type != "player" && !v.data.count("DATA_HEALTH_ID"))  // 살아 있지 않은 것은 F1 도 팀도 보지 않는다 (EntityRenderer.shouldShowName). 아래 둘의 렌더러는 이름표를 부르지 않는다
        return v.type != "lightning_bolt" && v.type != "ominous_item_spawner";
    if (discrete && distSq >= 1024) return false;
    static const std::string empty;
    const auto& team = label(v, "teamVisibility", empty);
    const bool visible = !v.invisible || v.seeInvisible;
    if (team.empty()) return visible && hud && !v.i("cameraEntity") && !v.i("isVehicle");
    if (team == "never") return false;
    if (v.i("hasViewerTeam")) {
        if (team == "hideForOtherTeams") return v.i("allied") && (v.i("friendlyInvisibles") || visible);
        if (team == "hideForOwnTeam") return !v.i("allied") && visible;
    }
    return visible;
}

template <bool Styled> void names(const Render& r, EntityPose p, double distSq, bool isAvatar) {
    const auto& v = r.v;
    const EntityLook* look = Styled ? v.look : nullptr;  // 애드온이 정한 것이 없으면 그것을 보는 일까지 컴파일할 때 빠진다
    if (!r.cb.nameTag || (look && look->has(EntityLook::NoName))) return;
    const bool always = look && look->has(EntityLook::NameAlways) && !v.i("hideHud");  // F1 은 플레이어가 고른 것이라 그대로 따른다
    const double range = v.f("minecraft:name_tag_distance", v.f("nameTagDistance", 64));
    const double below = v.f("minecraft:below_name_distance", v.f("belowNameDistance", 10));
    const bool discrete = v.i("isDiscrete", v.i("DATA_SHARED_FLAGS_ID") & 2) != 0;
    // 26.3 은 점수도 이름표의 부착 위치가 있어야 보이고, 26.4 는 두 거리를 따로 본다. (EntityRenderer.extractNameTags)
    const bool near = always || distSq < range*range;
    if (!near && (MC < 260400 || distSq >= below*below)) return;
    if (!always && !v.i("showName", visibleName(v, discrete, distSq))) return;
    p = outside(v, p);
    const bool through = look && look->knows(EntityLook::NameThrough) ? look->has(EntityLook::NameThrough) : !discrete;
    const float size = look ? look->nameScale : 1;
    const int offset = isAvatar && v.i("showExtraEars", v.type == "player" && v.name == "deadmau5") ? -10 : 0;
    auto tag = [&](const std::string& name) {
        auto q = p;
        const float h = v.f("nameTagY", v.type == "sniffer" ? 2.05f*v.scale : v.height);
        q.translate(v.f("nameTagX"), h+0.5f + 9*0.025f*(size-1), v.f("nameTagZ")).rotate(v.cameraRotation).scale(0.025f*size, -0.025f*size, 0.025f*size);  // 커져도 머리를 덮지 않게 위로 자란다
        r.cb.nameTag(name, q, v.light, through, offset);
    };
    if (distSq < below*below) {
        static const std::string empty;
        const auto& score = label(v, "scoreText", v.type == "mannequin" ? label(v, "DATA_DESCRIPTION", empty) : empty);
        if (!score.empty()) {
            tag(score);
            p.translate(0, 9*1.15f*0.025f*size, 0);
        }
    }
    const auto& text = label(v, "nameTag", v.name);
    if (near && !text.empty()) tag(text);
}
}  // namespace

void effects(const Render& r) {
    const auto& v = r.v;
    const bool isAvatar = v.type == "player" || v.type == "mannequin";
    auto p = r.pose;
    const float offset = isAvatar && v.crouching && v.i("renderOffset", 1) ? -v.scale*2/16 : 0;
    if (offset) p.translate(0, offset, 0);
    const double x = v.pos[0]-v.camera[0], y = v.pos[1]-v.camera[1], z = v.pos[2]-v.camera[2];
    const double distSq = x*x+y*y+z*z;
    for (const auto& line : v.leashes) leash(r, p, line);
    v.look ? names<true>(r, p, distSq, isAvatar) : names<false>(r, p, distSq, isAvatar);
    flames(r, p);
    if (v.invisible || !r.cb.shadowBlock || distSq >= 256 || (v.look && v.look->has(EntityLook::NoShadow))) return;
    if (offset) p.translate(0, -offset, 0);
    const float radius = v.f("shadowRadius", defaultShadow(v));
    const float strength = v.f("shadowStrength", v.type == "item" || v.type == "experience_orb" ? 0.75f : 1.0f);
    const auto pos = [&](int j) { return mth::lerp(double(v.partialTick), v.prevPos[j], v.pos[j]); };
    shadow(r.features, r.cb, p, v.shadowFrom ? v.shadowFrom->first : std::array<double,3>{pos(0),pos(1),pos(2)}, v.shadowFrom ? v.shadowFrom->second : distSq, radius, strength, v.f("ambientLight", r.cb.ambientLight));
}
}  // namespace mc::entity
