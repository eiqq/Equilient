#include "entity_render.h"
#include "maps.h"

#include <algorithm>
#include <cstring>

namespace mc::entity {
namespace {

template<class T> void append(Bytes& bytes, const T& value) {
    const auto* ptr = reinterpret_cast<const std::uint8_t*>(&value);
    bytes.insert(bytes.end(), ptr, ptr + sizeof(T));
}

// 실게임은 Features가 보관한 정점 버퍼를 재사용한다. 검사는 완성된 바이트를 받는다.
struct CustomBuffer {
    RenderType type;
    Features::Phase phase;
    Bytes local;

    Bytes& begin(const Render& r, const char* pipeline, const std::string& texture, int size, bool blend = false) {
        type.pipeline = pipeline;
        type.vertexSize = size;
        type.sort = blend;
        phase = blend ? Features::TranslucentCustom : Features::Solid;
        if (!r.direct()) return local;
        if (r.cb.texture && !texture.empty()) type.texture = r.cb.texture(texture);
        return r.features->submit(phase, Features::Custom, distanceSqOf(r.pose.pose)).vertices(type);
    }
    void finish(const Render& r, const std::string& texture) {
        if (!r.direct()) r.submit(phase, Features::Custom, type, texture, std::move(local));
    }
};

// 아이템 흩어짐과 번개 가지 모두 자바의 48비트 난수열을 쓴다.
struct ObjectRandom {
    std::uint64_t seed;
    explicit ObjectRandom(std::uint64_t value) : seed(value ^ 0x5deece66dull) {}
    unsigned next(int bits) {
        seed = (seed * 0x5deece66dull + 11) & ((1ull << 48) - 1);
        return unsigned(seed >> (48 - bits));
    }
    float spread() { return (float(next(24)) * 5.9604645e-8f * 2 - 1) * 0.15f; }
    float bolt(unsigned radius) {
        const unsigned range = 2 * radius + 1;
        unsigned i;
        do { i = next(31); } while (i - i % range + range - 1 >= 0x80000000u);
        return float(i % range) - float(radius);
    }
};

std::uint64_t seedOf(const EntityView& v, const char* field, std::uint64_t fallback) {
    const auto it = v.data.find(field);
    return it == v.data.end() ? fallback : std::uint64_t(it->second.integer);
}

// 패킷에서는 클래스 이름까지 붙여 보낼 수 있다.
template<class V> auto lookup(V& v, std::string_view name) {
    return v.data.lookup(name);
}

const ItemStack& objectItem(const EntityView& v, ItemStack& temp) {
    const auto& item = v.item("item");
    if (!item.empty()) return item;
    for (const auto* name : {"DATA_ITEM", "DATA_ITEM_STACK", "DATA_ID_FIREWORKS_ITEM"}) {
        const auto it = lookup(v, name);
        if (it == v.data.end()) continue;
        const auto& n = it->second;
        temp.item = n.string("id");
        temp.count = n.i32("count", 1);
        if (const auto* c = n.find("components")) temp.components.insert(c->fields.begin(), c->fields.end());
        break;
    }
    return temp;
}

void itemCluster(const Render& r) {
    const auto& v = r.v;
    ItemStack temp;
    const auto& item = objectItem(v, temp);
    if (!r.cb.item || item.empty()) return;
    EntityPose p = r.pose;
    int light = v.light;
    if (v.type == "ominous_item_spawner") {
        if (r.age <= 50) {
            const float scale = r.age / 50;
            p.scale(scale, scale, scale);
        }
        p.rotateY(mth::wrapDegrees(r.age * 40) * kDegToRad);
        light = kFullBright;
    } else {
        const float offset = v.f("bobOffset"), bob = mth::sin(r.age / 10 + offset) * 0.1f + 0.1f;
        p.translate(0, bob + (0.0625f - v.f("minY")), 0).rotateY(r.age / 20 + offset);
    }
    const auto* damage = item.component("minecraft:damage");
    const auto seed = std::uint32_t(v.i("itemId")) + std::uint32_t(damage ? damage->i32() : 0);
    ObjectRandom rng(seedOf(v, "seed", std::uint64_t(std::int32_t(seed))));
    const int amount = 1 + (item.count > 1) + (item.count > 16) + (item.count > 32) + (item.count > 48);
    const float depth = v.f("modelDepth", 0.0625f), step = depth * 1.5f;
    const bool flat = depth <= 0.0625f;
    if (flat) p.translate(0, 0, -(step * float(amount - 1) / 2));
    for (int i = 0; i < amount; ++i) {
        EntityPose copy = p;
        if (i) {
            const float x = rng.spread(), y = rng.spread();
            if (flat) copy.translate(x * 0.5f, y * 0.5f, 0);
            else copy.translate(x, y, rng.spread());
        }
        r.cb.item(item, ItemDisplayContext::Ground, copy, light, kNoOverlay);
        if (flat) p.translate(0, 0, step);
    }
}

void billboard(const Render& r) {
    const auto& v = r.v;
    const bool orb = v.type == "experience_orb", hook = v.type == "fishing_bobber";
    EntityPose p = r.pose;
    std::uint32_t color = 0xffffffff;
    float left = 0, top = 0, extent = 1;
    static const std::string orbTexture = "textures/entity/experience/experience_orb.png", hookTexture = "textures/entity/fishing/fishing_hook.png",
                             fireTexture = "textures/entity/enderdragon/dragon_fireball.png";
    const auto& texture = orb ? orbTexture : hook ? hookTexture : fireTexture;
    if (orb) {
        int index = 0;
        const int value = v.i("DATA_VALUE");
        for (int minValue : {3, 7, 17, 37, 73, 149, 307, 617, 1237, 2477}) index += value >= minValue;
        index = v.i("icon", index);
        left = float(index % 4) / 4;
        top = float(index / 4) / 4;
        extent = 0.25f;
        const float angle = r.age / 2;
        const auto red = unsigned((mth::sin(angle + 0.0f) + 1) * 0.5f * 255);
        const auto blue = unsigned((mth::sin(angle + 4.1887903f) + 1) * 0.1f * 255);
        color = 0x8000ff00u | red << 16 | blue;
        p.translate(0, 0.1f, 0).rotate(v.cameraRotation).scale(0.3f, 0.3f, 0.3f);
    } else {
        const float s = hook ? 0.5f : 2.0f;
        p.scale(s, s, s).rotate(v.cameraRotation);
    }
    RenderType type;
    type.pipeline = orb ? "entity_translucent" : hook ? "entity_cutout_cull" : "entity_cutout";
    type.sort = orb;
    const bool direct = r.direct() && (orb || hook || !r.outlineColor());
    if (direct && r.cb.texture) type.texture = r.cb.texture(texture);
    const auto phase = orb ? Features::TranslucentCustom : Features::Solid;
    const float distance = distanceSqOf(p.pose);
    Bytes local;
    auto& bytes = direct ? r.features->submit(phase, Features::Custom, distance).vertices(type) : local;
    bytes.reserve(4 * 36);
    const QuadWriter writer(p.pose);
    const Float3 normal = p.transformNormal({0, 1, 0});
    for (int i = 0; i < 4; ++i) {
        const float x = float(i == 1 || i == 2), y = float(i >= 2);
        writer.vertex(bytes, p.point({x - 0.5f, y - (hook ? 0.5f : 0.25f), 0}), color,
                      left + x * extent, top + (1 - y) * extent, kNoOverlay, v.light, normal);
    }
    if (!direct) r.submitOutlined(phase, Features::Custom, type, texture, std::move(local), distance, 0, !orb && !hook);
}

int direction2d(int dir) {
    switch (Direction(dir)) {
    case Direction::West: return 1;
    case Direction::North: return 2;
    case Direction::East: return 3;
    default: return 0;
    }
}

void framedMap(const Render& r, const EntityPose& p, const EntityMap& map, int light) {
    auto quad = [&](const EntityPose& pose, const std::string& texture, float a, float b, float z, const Float4& uv) {
        struct Vertex { Float3 pos; float u, v; int light; std::uint32_t color; };
        static_assert(sizeof(Vertex) == 28);
        Bytes bytes;
        bytes.reserve(4 * sizeof(Vertex));
        for (int i = 0; i < 4; ++i) {
            const bool right = i == 1 || i == 2, bottom = i < 2;
            append(bytes, Vertex{pose.point({right ? b : a, bottom ? b : a, z}),
                                 uv[right ? 2 : 0], uv[bottom ? 3 : 1], light, 0xffffffff});
        }
        RenderType type;
        type.pipeline = "text";
        type.vertexSize = sizeof(Vertex);
        r.submit(Features::TranslucentCustom, Features::Custom, type, texture, std::move(bytes), distanceSqOf(pose.pose));
    };
    if (map.texture.empty()) return;
    quad(p, map.texture, 0, 128, -.01f, {0,0,1,1});
    int count = 0;
    for (const auto& marker : map.decorations) {
        if (!marker.renderOnFrame) continue;
        const float x = float(marker.x)/2 + 64, y = float(marker.y)/2 + 64;
        if (!marker.atlas.empty()) {
            auto icon = p;
            icon.translate(x, y, -.02f).rotateZ(float(marker.rotation*360)/16*kDegToRad).scale(4,4,3).translate(-.125f,.125f,0);
            // 장식의 +Y 모서리는 지도와 반대로 스프라이트의 위쪽이다.
            const auto& uv = marker.uv;
            quad(icon, marker.atlas, -1, 1, float(count)*-.001f, {uv[0],uv[3],uv[2],uv[1]});
        }
        // 이름은 지도와 아이콘을 모두 제출한 다음 번호에서 그린다.
        if (!marker.label.empty() && r.cb.mapLabel) {
            const float scale = marker.labelWidth > 0 ? std::min(25/marker.labelWidth, 6.f/9) : 6.f/9;
            auto label = p;
            label.translate(x - marker.labelWidth*scale/2, y + 4, -.025f).scale(scale,scale,-1).translate(0,0,.1f);
            r.cb.mapLabel(marker.label, label, light, 1);
        }
        ++count;
    }
}

void itemFrame(const Render& r) {
    const auto& v = r.v;
    const int dir = std::clamp(v.i("direction", v.i("spawnData", int(Direction::South))), 0, 5);
    static constexpr Float3 steps[] = {{0,-1,0}, {0,1,0}, {0,0,-1}, {0,0,1}, {-1,0,0}, {1,0,0}};
    const auto& d = steps[dir];
    EntityPose p;
    // 디스패처에서 더한 오프셋을 다시 빼는 사이에 float 반올림이 있다.
    auto relative = [&](int i) { return mth::lerp(double(v.partialTick), v.prevPos[i], v.pos[i]) - v.camera[i]; };
    const float dx = d[0] * 0.3f, dz = d[2] * 0.3f;
    p.translate(float(relative(0) + dx), float(relative(1) - 0.25), float(relative(2) + dz)).translate(-dx, 0.25f, -dz);
    p.translate(d[0] * 0.46875f, d[1] * 0.46875f, d[2] * 0.46875f);
    p.rotateX(-d[1] * 90 * kDegToRad).rotateY(float(180 - direction2d(dir) * 90) * kDegToRad);
    const bool glow = v.type == "glow_item_frame";
    const int frame = v.i("frameModel", -1);
    if (!v.invisible && frame >= 0 && r.cb.block) {
        EntityPose block = p;
        r.cb.block(frame, block.translate(-0.5f, -0.5f, -0.5f), v.light, kNoOverlay);
    }
    p.translate(0, 0, v.invisible ? 0.5f : 0.4375f);
    ItemStack temp;
    const auto& item = objectItem(v, temp);
    const int rotation = v.i("DATA_ROTATION", v.i("rotation"));
    int mapId = v.i("mapId", kAskMap);
    if (mapId == kAskMap) {
        const auto* map = r.cb.map ? item.component("minecraft:map_id") : nullptr;
        mapId = map ? map->i32() : kNoMap;
    }
    if (mapId != kNoMap) {
        p.rotateZ(float(rotation % 4 * 2) * 360 / 8 * kDegToRad).rotateZ(kPi);
        p.scale(1.0f / 128, 1.0f / 128, 1.0f / 128).translate(-64, -64, 0).translate(0, 0, -1);
        const int lit = glow ? 15728850 : v.light;
        if (r.cb.map && !Maps::submitFrame(r.features, r.cb, mapId, p, lit)) framedMap(r, p, r.cb.map(mapId), glow ? 15728850 : v.light);
    } else if (!item.empty() && r.cb.item) {
        p.rotateZ(float(rotation) * 360 / 8 * kDegToRad).scale(0.5f, 0.5f, 0.5f);
        r.cb.item(item, ItemDisplayContext::Fixed, p, glow ? kFullBright : v.light, kNoOverlay);
    }
}

void painting(const Render& r) {
    const auto& v = r.v;
    int width = v.i("width", 1), height = v.i("height", 1);
    const auto found = lookup(v, "assetId");
    const std::string* asset = found != v.data.end() ? &found->second.text : &v.variant;
    if (const auto variant = lookup(v, "DATA_PAINTING_VARIANT_ID"); variant != v.data.end()) {
        const auto& n = variant->second;
        width = n.i32("width", width);
        height = n.i32("height", height);
        if (asset->empty()) {
            if (n.type == Nbt::String) asset = &n.text;
            else if (const auto* id = n.find("asset_id")) asset = &id->text;
        }
    }
    if (!r.cb.sprite || width <= 0 || height <= 0 || width > 256 || height > 256) return;
    EntityPose p = r.pose;
    const int dir = v.i("direction", v.i("spawnData", int(Direction::South)));
    p.rotateY(float(180 - direction2d(dir) * 90) * kDegToRad);
    const Float4 front = r.cb.sprite(*asset), back = r.cb.sprite("back");
    const auto lighting = v.data.find("lightCoordsPerBlock");
    const float edgeU = mth::lerp(0.0625f, back[0], back[2]), edgeV = mth::lerp(0.0625f, back[1], back[3]);
    const double du = 1.0 / width, dv = 1.0 / height;
    const QuadWriter writer(p.pose);
    static const std::string atlas = "textures/atlas/paintings.png";
    CustomBuffer buffer;
    auto& bytes = buffer.begin(r,"entity_solid_offset_forward",atlas,36);
    bytes.reserve(std::size_t(width*height + width + height) * 8 * 36);
    for (int x = 0; x < width; ++x) for (int y = 0; y < height; ++y) {
        int light = v.light;
        const auto i = std::size_t(x + y * width);
        if (lighting != v.data.end()) {
            const auto& n = lighting->second;
            if (i < n.numbers.size()) light = int(n.numbers[i]);
            else if (i < n.list.size()) light = n.list[i].i32();
        }
        auto quad = [&](Float3 a, Float3 b, Float3 c, Float3 d, Float3 normal, float u0, float v0, float u1, float v1) {
            const Float3 n = p.transformNormal(normal);
            auto vertex = [&](Float3 pos, float u, float t) { writer.vertex(bytes, p.point(pos), 0xffffffff, u, t, kNoOverlay, light, n); };
            vertex(a, u0, v0); vertex(b, u1, v0); vertex(c, u1, v1); vertex(d, u0, v1);
        };
        const float a = -float(width) / 2 + float(x + 1), b = a - 1, c = -float(height) / 2 + float(y + 1), d = c - 1;
        const float u0 = mth::lerp(float(du * (width - x)), front[0], front[2]), u1 = mth::lerp(float(du * (width - x - 1)), front[0], front[2]);
        const float v0 = mth::lerp(float(dv * (height - y)), front[1], front[3]), v1 = mth::lerp(float(dv * (height - y - 1)), front[1], front[3]);
        constexpr float z = 0.03125f;
        quad({a,d,-z}, {b,d,-z}, {b,c,-z}, {a,c,-z}, {0,0,-1}, u1,v0,u0,v1);
        quad({a,c,z}, {b,c,z}, {b,d,z}, {a,d,z}, {0,0,1}, back[2],back[1],back[0],back[3]);
        if (y == height - 1) quad({a,c,-z}, {b,c,-z}, {b,c,z}, {a,c,z}, {0,1,0}, back[0],back[1],back[2],edgeV);
        if (y == 0) quad({a,d,z}, {b,d,z}, {b,d,-z}, {a,d,-z}, {0,-1,0}, back[0],back[1],back[2],edgeV);
        // 양 옆면은 같은 U가 세로 방향으로 이어진다.
        if (x == width - 1 || x == 0) {
            auto side = [&](float px, float pz, float nx) {
                const auto n = p.transformNormal({nx,0,0});
                auto vertex = [&](float py, float depth, float u, float t) {
                    writer.vertex(bytes, p.point({px,py,depth}), 0xffffffff, u, t, kNoOverlay, light, n);
                };
                vertex(c,pz,edgeU,back[1]); vertex(d,pz,edgeU,back[3]); vertex(d,-pz,back[0],back[3]); vertex(c,-pz,back[0],back[1]);
            };
            if (x == width - 1) side(a,z,-1);
            if (x == 0) side(b,-z,1);
        }
    }
    buffer.finish(r,atlas);
}

bool projectile(const Render& r) {
    const auto& v = r.v;
    const auto& t = v.type;
    EntityPose p = r.pose;
    if (t == "arrow" || t == "spectral_arrow") {
        p.rotateY((r.yaw - 90) * kDegToRad).rotateZ(r.pitch * kDegToRad);
        auto m = r.models.bake("arrow");
        const float shake = v.f("shake", v.f("shakeTime") - v.partialTick);
        if (shake > 0) m.parts.front().zRot += -mth::sin(shake * 3) * shake * kDegToRad;
        const bool tipped = v.i("ID_EFFECT_COLOR") > 0 || v.i("isTipped");
        static const std::string plain = "textures/entity/projectiles/arrow.png", spectral = "textures/entity/projectiles/arrow_spectral.png",
                                 potion = "textures/entity/projectiles/arrow_tipped.png";
        r.draw(m, p, t == "spectral_arrow" ? spectral : tipped ? potion : plain, "entity_cutout_cull", v.light);
    } else if (t == "trident") {
        p.rotateY((r.yaw - 90) * kDegToRad).rotateZ((r.pitch + 90) * kDegToRad);
        const bool foil = v.i("ID_FOIL", v.i("isFoil")) != 0;
        static const std::string texture = "textures/entity/trident/trident.png";
        r.draw(r.models.bake(t), p, texture, foil ? "entity_solid_glint" : "entity_solid", v.light);
    } else if (t == "llama_spit") {
        p.translate(0, 0.15f, 0).rotateY((r.yaw - 90) * kDegToRad).rotateZ(r.pitch * kDegToRad);
        static const std::string texture = "textures/entity/llama/llama_spit.png";
        r.draw(r.models.bake(t), p, texture, "entity_cutout", v.light);
    } else if (t == "wither_skull") {
        p.scale(-1, -1, 1);
        auto m = r.models.bake(t);
        m["head"].yRot = r.yaw * kDegToRad;
        m["head"].xRot = r.pitch * kDegToRad;
        const bool danger = v.i("DATA_DANGEROUS", v.i("isDangerous")) != 0;
        static const std::string blue = "textures/entity/wither/wither_invulnerable.png", black = "textures/entity/wither/wither.png";
        r.draw(m, p, danger ? blue : black, "entity_translucent", v.light);
    } else if (t == "shulker_bullet") {
        static const std::string texture = "textures/entity/shulker/spark.png";
        p.translate(0, 0.15f, 0).rotateY(mth::sin(r.age * 0.1f) * 180 * kDegToRad).rotateX(mth::cos(r.age * 0.1f) * 180 * kDegToRad);
        p.rotateZ(mth::sin(r.age * 0.15f) * 360 * kDegToRad).scale(-0.5f, -0.5f, 0.5f);
        auto m = r.models.bake(t);
        m["main"].xRot = r.pitch * kDegToRad;
        m["main"].yRot = r.yaw * kDegToRad;
        r.draw(m, p, texture, "entity_cutout", v.light);
        r.draw(m, p.scale(1.5f, 1.5f, 1.5f), texture, "entity_translucent", v.light, kNoOverlay, 0x26ffffff, nullptr, {}, 1);
    } else if (t == "wind_charge" || t == "breeze_wind_charge") {
        auto m = r.models.bake("wind_charge");
        m["wind_charge"].yRot = -r.age * 16 * kDegToRad;
        m["wind"].yRot = r.age * 16 * kDegToRad;
        Mat4 uv;
        uv.translate(std::fmod(r.age * 0.03f, 1.0f), 0, 0);
        static const std::string texture = "textures/entity/projectiles/wind_charge.png";
        r.draw(m, p, texture, "breeze_wind", v.light, kNoOverlay, 0xffffffff, nullptr, uv);
    } else if (t == "egg" || t == "snowball" || t == "ice_ball" || t == "ender_pearl" || t == "experience_bottle" || t == "eye_of_ender" ||
               t == "fireball" || t == "small_fireball" || t == "splash_potion" || t == "lingering_potion" || t == "firework_rocket") {
        const float s = t == "fireball" ? 3.0f : t == "small_fireball" ? 0.75f : 1.0f;
        p.scale(s, s, s).rotate(v.cameraRotation);
        if (t == "firework_rocket" && v.i("DATA_SHOT_AT_ANGLE", v.i("isShotAtAngle"))) p.rotateZ(kPi).rotateY(kPi).rotateX(kPi / 2);
        ItemStack temp;
        const auto& item = objectItem(v, temp);
        if (r.cb.item && !item.empty()) r.cb.item(item, ItemDisplayContext::Ground, p, v.light, kNoOverlay);
    } else return false;
    return true;
}

float tnt(const EntityView& v, EntityPose& p, bool minecart) {
    const float ticks = v.f("DATA_FUSE_ID", v.f("fuse", minecart ? -1.0f : 80.0f));
    const float fuse = v.f("fuseRemainingInTicks", minecart && ticks <= -1 ? -1.0f : ticks - v.partialTick + 1);
    if (fuse < 10 && (!minecart || fuse > -1)) {
        const float f = std::clamp(1 - fuse / 10, 0.0f, 1.0f);
        const float swell = (f * f) * (f * f) * 0.3f;
        if (minecart) p.translate(-swell * 0.5f, 0, -swell * 0.5f);
        p.scale(1 + swell, 1 + swell, 1 + swell);
    }
    return fuse;
}

int tntOverlay(float fuse) {
    return kNoOverlay | (fuse >= 0 && int(fuse / 5) % 2 == 0 ? 15 : 0);
}

void falling(const Render& r) {
    const auto& v = r.v;
    const int block = v.i("DATA_BLOCK_STATE_ID", v.i("blockState", v.type == "falling_block" ? v.i("spawnData", -1) : -1));
    if (!r.cb.block || block < 0) return;
    auto p = r.pose;
    int overlay = kNoOverlay;
    if (v.type == "tnt") {
        p.translate(0, 0.5f, 0);
        overlay = tntOverlay(tnt(v, p, false));
        p.rotateY(-kPi / 2).translate(-0.5f, -0.5f, 0.5f).rotateY(kPi / 2);
    } else {
        if (v.i("levelBlockState", -1) == block) return;
        p.translate(-0.5f, 0, -0.5f);
        if (r.cb.movingBlock) {
            std::array<int, 3> seed{};
            if (const auto start = v.data.find("DATA_START_POS"); start != v.data.end() && start->second.list.size() == 3)
                for (std::size_t i = 0; i < 3; i++) seed[i] = int(start->second.list[i].number());
            return r.cb.movingBlock(block, {mth::floor(v.pos[0]), mth::floor(v.pos[1] + 0.98f), mth::floor(v.pos[2])}, seed, p);
        }
    }
    r.cb.block(block, p, v.light, overlay);
}

bool ends(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

void vehicleTilt(const EntityView& v, EntityPose& p) {
    const float hurt = v.f("hurtTime", v.f("DATA_ID_HURT", float(v.hurtTime)) - v.partialTick);
    const float damage = v.f("damageTime", std::max(v.f("DATA_ID_DAMAGE") - v.partialTick, 0.0f));
    const float dir = v.f("DATA_ID_HURTDIR", v.f("hurtDir", 1));
    if (hurt > 0) p.rotateX(mth::sin(hurt) * hurt * damage / 10 * dir * kDegToRad);
}

// 물 가림판은 위치 외의 속성을 쓰지 않으므로 정점 버퍼에 곧바로 쓴다.
void waterMask(const EntityModel& m, int i, EntityPose p, Bytes& out) {
    const auto& part = m.parts[i];
    if (!part.visible) return;
    const auto& node = m.layer->nodes[i];
    part.apply(p);
    if (!part.skipDraw) for (const auto& cube : node.cubes) {
        out.reserve(out.size() + cube.faces.size() * 4 * sizeof(Float3));
        for (const auto& face : cube.faces) for (const auto& vertex : face.vertices) append(out,p.point(vertex.pos));
    }
    for (int j = i+1; j < node.end; j = m.layer->nodes[j].end) waterMask(m,j,p,out);
}

bool boat(const Render& r) {
    const auto& v = r.v;
    const bool raft = ends(v.type, "_raft"), chest = ends(v.type, "_chest_boat") || ends(v.type, "_chest_raft");
    const auto cached = v.data.find("hullTexture");
    std::string fallback;
    if (cached == v.data.end()) fallback = (chest ? "chest_boat/" : "boat/") + v.type.substr(0, v.type.size() - (chest ? 11 : 5));
    const auto& layer = cached == v.data.end() ? fallback : v.variant;
    if (!r.models.has(layer)) return false;
    const bool underwater = v.i("isUnderWater") != 0;
    EntityPose p = r.pose;
    p.translate(0, 0.375f, 0).rotateY((180 - r.yaw) * kDegToRad);
    vehicleTilt(v, p);
    const float angle = v.f("bubbleAngle", mth::lerp(v.partialTick, v.f("bubbleAngleO"), v.f("currentBubbleAngle")));
    if (!underwater && std::fabs(angle) >= 1.0e-5f) {
        // setAngleAxis는 (1,0,1)을 단위 벡터로 바꾸지 않는다.
        const float half = angle * kDegToRad * 0.5f, s = float(std::sin(double(half)));
        p.rotate({s, 0, s, std::copysign(std::sqrt(1 - s * s), float(std::cos(double(half))))});
    }
    p.scale(-1,-1,1).rotateY(kPi / 2);
    auto m = r.models.bake(layer);
    for (bool right : {false, true}) {
        auto& paddle = m[right ? "right_paddle" : "left_paddle"];
        const float a = v.f(right ? "rightPaddle" : "leftPaddle");
        const bool rowing = v.i(right ? "DATA_ID_PADDLE_RIGHT" : "DATA_ID_PADDLE_LEFT") && v.i("hasControllingPassenger", 1);
        const float time = v.f(right ? "rowingTimeRight" : "rowingTimeLeft", rowing ? mth::clampedLerp(v.partialTick, a - kPi / 8, a) : 0.0f);
        paddle.xRot = mth::clampedLerp((mth::sin(-time) + 1) / 2, -kPi / 3, -kPi / 12);
        paddle.yRot = mth::clampedLerp((mth::sin(-time + 1) + 1) / 2, -kPi / 4, kPi / 4);
        if (right) paddle.yRot = kPi - paddle.yRot;
    }
    if (cached == v.data.end()) fallback = "textures/entity/" + layer + ".png";
    r.draw(m, p, cached == v.data.end() ? fallback : cached->second.text, "entity_cutout", v.light);
    if (!raft && !underwater) {
        RenderType mask;
        mask.pipeline = "water_mask";
        mask.vertexSize = 12;
        const float d = distanceSqOf(p.pose);
        Bytes local;
        auto& out = r.direct() ? r.features->submit(Features::WaterMask,Features::Model,d).vertices(mask) : local;
        waterMask(r.models.bake("boat#water_patch"),0,p,out);
        if (!r.direct()) r.submit(Features::WaterMask, Features::Model, mask, "", std::move(local), d);
    }
    return true;
}

}  // namespace

bool readVec(const EntityView& v, const char* key, std::array<double, 3>& dst) {
    const auto it = lookup(v, key);
    if (it == v.data.end()) return false;
    const auto& n = it->second;
    if (n.list.size() == 3) for (int i = 0; i < 3; ++i) dst[i] = n.list[i].number();
    else if (n.numbers.size() == 3) for (int i = 0; i < 3; ++i) dst[i] = double(n.numbers[i]);
    else if (n.type == Nbt::Compound) dst = {n.number("x"), n.number("y"), n.number("z")};
    else return false;
    return true;
}

namespace {
void minecart(const Render& r) {
    const auto& v = r.v;
    const std::uint64_t id = std::uint64_t(v.id) * 493286711ull;
    const auto seed = seedOf(v, "offsetSeed", id * id * 4392167121ull + id * 98761ull);
    auto jitter = [&](int shift) { return ((float((seed >> shift) & 7) + 0.5f) / 8 - 0.5f) * 0.004f; };
    EntityPose p = r.pose;
    std::array<double, 3> pos{}, front{}, back{};
    const bool modern = v.i("isNewRender") != 0;
    const bool lerp = modern && readVec(v, "renderPos", pos);
    if (lerp) {
        p = {};
        p.translate(float(pos[0] - v.camera[0]), float(pos[1] - v.camera[1]), float(pos[2] - v.camera[2]));
    }
    p.translate(jitter(16), jitter(20), jitter(24));
    if (modern) {
        const float yaw = lerp ? v.f("cartLerpYRot", r.yaw) : v.yaw, pitch = lerp ? v.f("cartLerpXRot", r.pitch) : v.pitch;
        p.rotateY(yaw * kDegToRad).rotateZ(-pitch * kDegToRad).translate(0, 0.375f, 0);
    } else {
        float yaw = r.yaw, pitch = r.pitch;
        if (readVec(v, "posOnRail", pos)) {
            if (!readVec(v, "frontPos", front)) front = pos;
            if (!readVec(v, "backPos", back)) back = pos;
            auto entityPos = [&](int i) { return mth::lerp(double(v.partialTick), v.prevPos[i], v.pos[i]); };
            p.translate(float(pos[0] - entityPos(0)), float((front[1] + back[1]) / 2 - entityPos(1)), float(pos[2] - entityPos(2)));
            const double x = back[0] - front[0], y = back[1] - front[1], z = back[2] - front[2], length = std::sqrt(x * x + y * y + z * z);
            if (length != 0) {
                yaw = length < 1e-5f ? 0.0f : float(std::atan2(z / length, x / length) * 180 / 3.141592653589793);
                pitch = length < 1e-5f ? 0.0f : float(std::atan(y / length) * 73);
            }
        }
        p.translate(0, 0.375f, 0).rotateY((180 - yaw) * kDegToRad).rotateZ(-pitch * kDegToRad);
    }
    vehicleTilt(v, p);
    const int block = v.i("DATA_ID_CUSTOM_DISPLAY_BLOCK", v.i("blockState", -1));
    if (block >= 0 && r.cb.block) {
        const int offset = v.i("DATA_ID_DISPLAY_OFFSET", v.i("displayOffset", v.type == "chest_minecart" ? 8 : v.type == "hopper_minecart" ? 1 : 6));
        EntityPose display = p;
        display.scale(0.75f, 0.75f, 0.75f).translate(-0.5f, (float(offset) - 8) / 16, 0.5f).rotateY(kPi / 2);
        const int overlay = v.type == "tnt_minecart" ? tntOverlay(tnt(v, display, true)) : kNoOverlay;
        r.cb.block(block, display, v.light, overlay);
    }
    static const std::string texture = "textures/entity/minecart/minecart.png";
    r.draw(r.models.bake(v.type), p.scale(-1,-1,1), texture, "entity_cutout", v.light);
}

void fishing(const Render& r) {
    const auto& v = r.v;
    std::array<double, 3> line{};
    if (!readVec(v, "lineOriginOffset", line)) {
        if (!readVec(v, "ownerEye", line)) return;
        const int sign = v.i("leftRod") ? -1 : 1;
        std::array<double, 3> view{};
        if (readVec(v, "nearPlanePoint", view)) {
            const float swing = mth::sin(std::sqrt(v.f("ownerSwing")) * kPi);
            const double scale = 960 / double(v.f("fov", 70));
            for (auto& x : view) x *= scale;
            const float a = swing * 0.5f, b = -swing * 0.7f;
            const double z = view[2] * mth::cos(a) - view[0] * mth::sin(a);
            line[0] += view[0] * mth::cos(a) + view[2] * mth::sin(a);
            line[1] += view[1] * mth::cos(b) + z * mth::sin(b);
            line[2] += z * mth::cos(b) - view[1] * mth::sin(b);
        } else {
            const float yaw = mth::lerp(v.partialTick, v.f("ownerBodyYawO"), v.f("ownerBodyYaw")) * kDegToRad;
            const double scale = v.f("ownerScale", 1), side = sign * 0.35 * scale, front = 0.8 * scale;
            line[0] += -mth::cos(yaw) * side - mth::sin(yaw) * front;
            line[1] += (v.i("ownerCrouching") ? -0.1875 : 0.0) - 0.45 * scale;
            line[2] += -mth::sin(yaw) * side + mth::cos(yaw) * front;
        }
        for (int i = 0; i < 3; ++i) line[i] -= mth::lerp(double(v.partialTick), v.prevPos[i], v.pos[i]) + (i == 1 ? 0.25 : 0);
    }
    billboard(r);
    const float width = v.f("appropriateLineWidth", 1);
    auto pos = [&](int i) -> Float3 {
        const float t = float(i) / 16;
        return {float(line[0]) * t, float(line[1]) * (t * t + t) * 0.5f + 0.25f, float(line[2]) * t};
    };
    CustomBuffer buffer;
    auto& bytes = buffer.begin(r,"lines","",24);
    bytes.reserve(64 * 24);
    auto vertex = [&](Float3 a, Float3 b) {
        const auto p = r.pose.point(a);
        const float x = b[0] - a[0], y = b[1] - a[1], z = b[2] - a[2];
        const float length = std::sqrt(x*x + y*y + z*z);
        const auto n = length == 0 ? Float3{} : r.pose.transformNormal({x / length, y / length, z / length});
        auto pack = [](float f) { return std::int8_t(int(std::clamp(f, -1.0f, 1.0f) * 127)); };
        const std::int8_t normal[] = {pack(n[0]), pack(n[1]), pack(n[2]), 0};
        // BufferBuilder가 선 끝을 두 번씩 저장한다.
        for (int j = 0; j < 2; ++j) {
            append(bytes, p);
            append(bytes, 0xff000000u);
            append(bytes, normal);
            append(bytes, width);
        }
    };
    for (int i = 0; i < 16; ++i) {
        vertex(pos(i), pos(i + 1));
        vertex(pos(i + 1), pos(i));
    }
    buffer.finish(r,"");
}

void lightning(const Render& r) {
    const auto seed = seedOf(r.v, "seed", 0);
    ObjectRandom rng(seed);
    float x[8], z[8], dx = 0, dz = 0;
    for (int i = 7; i >= 0; --i) {
        x[i] = dx;
        z[i] = dz;
        dx += rng.bolt(5);
        dz += rng.bolt(5);
    }
    CustomBuffer buffer;
    auto& vertices = buffer.begin(r,"lightning","",16,true);
    struct Point { Float3 position; std::uint32_t color; };
    static_assert(sizeof(Point) == 16);
    const auto start = vertices.size();
    vertices.resize(start + 4 * (8 + 3 + 3) * 16 * sizeof(Point));
    auto* next = vertices.data() + start;
    for (int layer = 0; layer < 4; ++layer) {
        rng = ObjectRandom(seed);
        for (int branch = 0; branch < 3; ++branch) {
            const int first = 7 - branch, last = branch ? first - 2 : 0;
            float x0 = x[first] - dx, z0 = z[first] - dz;
            for (int i = first; i >= last; --i) {
                const float x1 = x0, z1 = z0;
                x0 += rng.bolt(branch ? 15u : 5u);
                z0 += rng.bolt(branch ? 15u : 5u);
                const float radius = 0.1f + float(layer) * 0.2f;
                const float top = branch ? radius : radius * (float(i) * 0.1f + 1);
                const float bottom = branch ? radius : radius * (float(i - 1) * 0.1f + 1);
                auto vertex = [&](int corner, bool upper) {
                    const float s = upper ? top : bottom;
                    const float px = (upper ? x1 : x0) + (corner == 1 || corner == 2 ? s : -s);
                    const float pz = (upper ? z1 : z0) + (corner >= 2 ? s : -s);
                    return Point{r.pose.point({px, float((i + upper) * 16), pz}), 0x4c7f7272u};
                };
                // 이웃한 두 면이 같은 모서리를 쓴다.
                Point edge[4][2];
                for (int k = 0; k < 4; ++k) edge[k][0] = vertex(k,false), edge[k][1] = vertex(k,true);
                for (int k = 0; k < 4; ++k) {
                    const auto& other = edge[(k+1)%4];
                    const Point face[] = {edge[k][0],edge[k][1],other[1],other[0]};
                    std::memcpy(next, face, sizeof(face));
                    next += sizeof(face);
                }
            }
        }
    }
    buffer.finish(r,"");
}

void fangs(const Render& r) {
    const auto& v = r.v;
    const float life = v.f("lifeTicks", 22) - 2;
    const float bite = v.f("biteProgress", !v.i("clientSideAttackStarted") ? 0.0f : life <= 0 ? 1.0f : 1 - (life - v.partialTick) / 20);
    if (bite == 0) return;
    auto p = r.pose;
    p.rotateY((90 - v.yaw) * kDegToRad).scale(-1,-1,1).translate(0, -1.501f, 0);
    auto m = r.models.bake(v.type);
    const float amount = std::min(bite * 2, 1.0f), angle = (1 - amount * amount * amount) * 0.35f * kPi;
    m["upper_jaw"].zRot = kPi - angle;
    m["lower_jaw"].zRot = kPi + angle;
    m["base"].y -= (bite + mth::sin(bite * 2.7f)) * 7.2f;
    auto& root = m.parts.front();
    root.xScale = root.yScale = root.zScale = bite > 0.9f ? (1 - bite) / 0.1f : 1.0f;
    root.y = 24 - 20 * root.yScale;
    static const std::string texture = "textures/entity/illager/evoker_fangs.png";
    r.draw(m, p, texture, "entity_cutout", v.light);
}

}  // namespace

void dragon(const Render& r);
void tickDragon(EntityView& v);
void tickOther(EntityView& v, float random);

void dragonRays(const Render& r, EntityPose p, float progress) {
    ObjectRandom random(432);
    const float drive = progress <= 0.8f ? 0.0f : std::min((progress - 0.8f) / 0.2f, 1.0f);
    const auto inner = (unsigned(mth::floor((1 - drive) * 255)) << 24) | 0xffffffu;
    const int count = mth::floor((progress + progress * progress) / 2 * 60);
    auto next = [&] { return float(random.next(24)) * 5.9604645e-8f; };
    auto rotation = [&](float offset) {
        float sin[3], cos[3];
        for (int j = 0; j < 3; ++j) {
            const float angle = (next() * (2 * kPi) + (j == 2 ? offset : 0.0f)) * 0.5f;
            sin[j] = float(std::sin(double(angle)));
            const float c = std::sqrt(1 - sin[j] * sin[j]);
            cos[j] = angle + kPi / 2 >= kPi ? -c : c;
        }
        const float cc = cos[1] * cos[2], ss = sin[1] * sin[2], sc = sin[1] * cos[2], cs = cos[1] * sin[2];
        return Quat{sin[0]*cc + cos[0]*ss, cos[0]*sc - sin[0]*cs, cos[0]*cs + sin[0]*sc, cos[0]*cc - sin[0]*ss};
    };
    Bytes bytes;
    for (int i = 0; i < count; ++i) {
        const auto first = rotation(0);
        p.rotate(first * rotation(progress * (kPi / 2)));
        const float length = next() * 20 + 5 + drive * 10, width = next() * 2 + 1 + drive * 2;
        const float side = 0.8660254f * width;
        const Float3 endsOfRay[] = {{-side,length,-0.5f*width}, {side,length,-0.5f*width}, {0,length,width}};
        for (int face = 0; face < 3; ++face) {
            append(bytes, p.point({0,0,0})); append(bytes, inner);
            append(bytes, p.point(endsOfRay[face])); append(bytes, 0x00ff00ffu);
            append(bytes, p.point(endsOfRay[(face+1)%3])); append(bytes, 0x00ff00ffu);
        }
    }
    RenderType type;
    type.pipeline = "dragon_rays";
    type.vertexSize = 16;
    r.submit(Features::TranslucentCustom, Features::Custom, type, "", std::move(bytes));
}

bool objects(Render& r) {
    const auto& t = r.v.type;
    if (t == "item" || t == "ominous_item_spawner") itemCluster(r);
    else if (t == "item_frame" || t == "glow_item_frame") itemFrame(r);
    else if (t == "painting") painting(r);
    else if (t == "experience_orb" || t == "dragon_fireball") billboard(r);
    else if (t == "falling_block" || t == "tnt") falling(r);
    else if (ends(t, "_boat") || ends(t, "_raft")) return boat(r);
    else if (ends(t, "minecart") && r.models.has(t)) minecart(r);
    else if (t == "fishing_bobber") fishing(r);
    else if (t == "lightning_bolt") lightning(r);
    else if (t == "evoker_fangs") fangs(r);
    else if (t == "marker" || t == "interaction" || t == "area_effect_cloud") return true;
    else if (t == "end_crystal" || t == "ender_dragon") dragon(r);
    else if (t == "cushion") {
        auto p = r.pose;
        const int direction = r.v.i("direction", -1);
        const int index = direction < 0 ? (mth::floor(double(r.v.yaw) / 90 + 0.5) & 3) : direction2d(direction);
        p.rotateY(float(180 - 90 * index) * kDegToRad).rotateX(kPi).translate(0,-0.25f,0);
        if (r.v.revision >= 0 && !r.v.variant.empty()) r.draw(r.models.bake(t), p, r.v.variant, "entity_cutout", r.v.light);
        else {
            const auto color = r.v.str("DATA_COLOR", r.v.variant.empty() ? "white" : r.v.variant);
            r.draw(r.models.bake(t), p, "textures/entity/cushion/" + color + "_cushion.png", "entity_cutout", r.v.light);
        }
    } else if (t == "leash_knot") {
        auto p = r.pose;
        static const std::string texture = "textures/entity/lead_knot/lead_knot.png";
        r.draw(r.models.bake(t), p.scale(-1,-1,1), texture, "entity_cutout", r.v.light);
    } else return projectile(r);
    return true;
}

void tickObjects(EntityView& v) {
    auto field = [&](const char* name) -> Nbt& {
        const auto it = lookup(v, name);
        return it == v.data.end() ? v.data[name] : it->second;
    };
    auto setFloat = [&](const char* name, float value) {
        auto& n = field(name);
        n.type = Nbt::Float;
        n.real = value;
    };
    auto setInt = [&](const char* name, int value) {
        auto& n = field(name);
        n.type = Nbt::Int;
        n.integer = value;
    };
    std::string_view t = v.type;
    if (t.substr(0, 10) == "minecraft:") t.remove_prefix(10);
    if (t == "squid" || t == "glow_squid" || t == "guardian" || t == "elder_guardian" || t == "frog" || t == "axolotl") {
        ObjectRandom rng(seedOf(v, "randomSeed", std::uint64_t(v.id)) + std::uint64_t(v.tickCount));
        tickOther(v, v.f("randomFloat", float(rng.next(24)) * 5.9604645e-8f));
    }
    if (t == "ender_dragon") tickDragon(v);
    if (t == "arrow" || t == "spectral_arrow") {
        int shake = v.i("shakeTime");
        if (v.i("IN_GROUND") && !v.i("wasInGround") && v.tickCount > 1 && shake <= 0) shake = 7;
        if (shake > 0) setInt("shakeTime", shake - 1);
        setInt("wasInGround", v.i("IN_GROUND"));
    }
    // 월드 틱에서 이미 바뀐 값은 syncObjects에서 가져온다.
    if (v.revision >= 0) return;
    if (t == "end_crystal" && v.data.count("time")) setInt("time", int(unsigned(v.i("time")) + 1));
    if (t == "tnt") {
        const char* name = v.data.count("fuse") ? "fuse" : "DATA_FUSE_ID";
        if (v.i(name, 80) > 0) setInt(name, v.i(name, 80) - 1);
    }
    if (t == "tnt_minecart" && v.i("fuse") > 0) setInt("fuse", v.i("fuse") - 1);
    if (t == "evoker_fangs" && v.i("clientSideAttackStarted")) setInt("lifeTicks", v.i("lifeTicks", 22) - 1);
    const bool isBoat = ends(t, "_boat") || ends(t, "_raft");
    if (isBoat || ends(t, "minecart")) {
        if (v.i("DATA_ID_HURT") > 0) setInt("DATA_ID_HURT", v.i("DATA_ID_HURT") - 1);
        if (v.f("DATA_ID_DAMAGE") > 0) setFloat("DATA_ID_DAMAGE", v.f("DATA_ID_DAMAGE") - 1);
    }
    if (!isBoat) return;
    const float amount = std::clamp(v.f("bubbleMultiplier") + (v.i("DATA_ID_BUBBLE_TIME") > 0 ? 0.05f : -0.1f), 0.0f, 1.0f);
    setFloat("bubbleMultiplier", amount);
    setFloat("bubbleAngleO", v.f("currentBubbleAngle"));
    setFloat("currentBubbleAngle", 10 * float(std::sin(0.5 * v.tickCount)) * amount);
    const bool driver = v.i("hasControllingPassenger", 1) != 0;
    setFloat("leftPaddle", driver && v.i("DATA_ID_PADDLE_LEFT") ? v.f("leftPaddle") + kPi / 8 : 0.0f);
    setFloat("rightPaddle", driver && v.i("DATA_ID_PADDLE_RIGHT") ? v.f("rightPaddle") + kPi / 8 : 0.0f);
}

}  // namespace mc::entity
