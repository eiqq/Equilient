#include "screen_effects.h"
#include "block_models.h"
#include "world.h"

#include <algorithm>

namespace mc {
namespace {

#if MC >= 260400
// Frustum.getNearPlaneBounds: 카메라 앞 0.05칸에 놓인 화면을 감싸는 상자
Box nearBounds(const ScreenEffects::Head& head, float aspect) {
    const float up = std::tan(head.cullFov * kDegToRad / 2) * 0.05f, side = up * aspect;
    Box box{};
    for (int i = 0; i < 4; ++i) {
        const Float3 p{i & 1 ? side : -side, i & 2 ? up : -up, -0.05f};
        for (int k = 0; k < 3; ++k) {
            const double q = head.camera[k] + (head.view.m[k*4]*p[0] + head.view.m[k*4+1]*p[1] + head.view.m[k*4+2]*p[2]);  // 회전의 역은 전치다
            box.min[k] = i ? std::min(box.min[k], q) : q;
            box.max[k] = i ? std::max(box.max[k], q) : q;
        }
    }
    return box;
}
#else
// 시야 판정용 투영은 깊이를 뒤집지 않는다. Frustum처럼 역행렬로 클립 z=-1인 네 점을 옮긴다.
Box nearBounds(const ScreenEffects::Head& head, float aspect) {
    const Mat4 clip = Mat4::perspective(head.cullFov, aspect, head.depthFar, 0.05f) * head.view;
    const auto* m = clip.m;
    // 회전만 있는 뷰라 마지막 열에서 m[14]만 남는다.
    const float a = m[0]*m[5] - m[1]*m[4], b = m[0]*m[6] - m[2]*m[4], c = m[0]*m[7] - m[3]*m[4];
    const float d = m[1]*m[6] - m[2]*m[5], e = m[1]*m[7] - m[3]*m[5], f = m[2]*m[7] - m[3]*m[6];
    const float h = m[8]*m[14], j = m[9]*m[14], l = -m[11]*m[14], s = 1 / (a*l + c*j - e*h);
    const Mat4 inv{{
        (m[5]*l + m[7]*j)*s, (-m[1]*l - m[3]*j)*s, -m[14]*e*s, (-m[9]*f + m[10]*e - m[11]*d)*s,
        (-m[4]*l - m[7]*h)*s, (m[0]*l + m[3]*h)*s, m[14]*c*s, (m[8]*f - m[10]*c + m[11]*b)*s,
        0, 0, 0, (-m[8]*e + m[9]*c - m[11]*a)*s,
        (-m[4]*j + m[5]*h)*s, (m[0]*j - m[1]*h)*s, -m[14]*a*s, (m[8]*d - m[9]*b + m[10]*a)*s
    }};
    Box box{};
    for (int i = 0; i < 4; ++i) {
        const float x = i & 1 ? 1.f : -1.f, y = i & 2 ? 1.f : -1.f;
        const float w = 1 / (inv.m[3]*x + (inv.m[7]*y + (-inv.m[11] + inv.m[15])));
        const Float3 p = inv.point({x, y, -1});
        for (int k = 0; k < 3; ++k) {
            const double q = head.eye[k] + p[k] * w;
            box.min[k] = i ? std::min(box.min[k], q) : q;
            box.max[k] = i ? std::max(box.max[k], q) : q;
        }
    }
    return box;
}
#endif

}  // namespace

int ScreenEffects::Head::blockingState(const Blocks& blocks, float aspect, const std::function<int(int,int,int)>& blockAt) const {
    if (noPhysics) return -1;
#if MC >= 260400
    // LevelExtractor.getViewBlockingState: 카메라 앞의 화면이 닿는 칸들 가운데 처음 막는 것. 차례는 BlockScanUtils (구역 x, z, y, 그 안에서 y, z, x)
    const Box plane = nearBounds(*this, aspect);
    int found = -1;
    std::array<int, 6> first{};
    for (int y = mth::floor(plane.min[1]); y <= mth::floor(plane.max[1]); ++y)
        for (int z = mth::floor(plane.min[2]); z <= mth::floor(plane.max[2]); ++z)
            for (int x = mth::floor(plane.min[0]); x <= mth::floor(plane.max[0]); ++x) {
                const std::array<int, 6> order{x >> 4, z >> 4, y >> 4, y, z, x};
                if (found >= 0 && first < order) continue;
                const int state = blockAt(x, y, z);
                const BlockFacts& facts = blocks[state];
                if (!facts.is(BlockFacts::HasModel) || !facts.is(BlockFacts::ViewBlocking)) continue;
                const auto& type = blocks.type(state);
                if (type.hasBlockEntity && shulkerOpen && type.name.find("shulker_box") != std::string::npos && shulkerOpen(x, y, z)) continue;
                // 기본 상태가 질식 없이 시야만 가리는 블록은 모양이 화면에 닿을 때만 막는다. 계단은 조각마다, 나머지(반 블록, 눈, 마법 부여대 ...)는 모양을 감싸는 상자로 본다
                if (const auto& base = blocks[type.defaultState]; base.is(BlockFacts::ViewBlocking) && !base.is(BlockFacts::Suffocating)) {
                    const auto& shape = blocks.shape(facts.outline);
                    const auto touches = [&](const Box& b) {
                        return b.max[0] + x > plane.min[0] && b.min[0] + x < plane.max[0] && b.max[1] + y > plane.min[1] &&
                               b.min[1] + y < plane.max[1] && b.max[2] + z > plane.min[2] && b.min[2] + z < plane.max[2];
                    };
                    static constexpr std::string_view kStairs = "_stairs";
                    const bool pieces = type.name.size() > kStairs.size() && type.name.compare(type.name.size() - kStairs.size(), kStairs.size(), kStairs) == 0;
                    Box whole = shape.empty() ? Box{} : shape[0];
                    for (const Box& b : shape)
                        for (int k = 0; k < 3; ++k) whole.min[k] = std::min(whole.min[k], b.min[k]), whole.max[k] = std::max(whole.max[k], b.max[k]);
                    if (pieces ? std::none_of(shape.begin(), shape.end(), touches) : !touches(whole)) continue;
                }
                found = state, first = order;
            }
    return found;
#else
    std::optional<Box> plane;
    for (int i = 0; i < 8; ++i) {
        const int x = mth::floor(eye[0] + (i & 1 ? 0.5f : -0.5f) * width * 0.8f);
        const int y = mth::floor(eye[1] + (i & 2 ? 0.5f : -0.5f) * 0.1f * scale);
        const int z = mth::floor(eye[2] + (i & 4 ? 0.5f : -0.5f) * width * 0.8f);
        const int state = blockAt(x, y, z);
        const BlockFacts& facts = blocks[state];
        if (!facts.is(BlockFacts::HasModel) || !facts.is(BlockFacts::ViewBlocking)) continue;
        const auto& type = blocks.type(state);
        if (type.hasBlockEntity && shulkerOpen && type.name.find("shulker_box") != std::string::npos && shulkerOpen(x, y, z)) continue;
        // 26.3에서 기본 상태가 질식 없이 시야만 가리는 블록은 근평면을 검사하는 계단과 반 블록이다.
        const auto& base = blocks[type.defaultState];
        if (!base.is(BlockFacts::ViewBlocking) || base.is(BlockFacts::Suffocating)) return state;
        if (!plane) plane = nearBounds(*this, aspect);
        for (const Box& b : blocks.shape(facts.outline))
            if (b.max[0] + x > plane->min[0] && b.min[0] + x < plane->max[0] && b.max[1] + y > plane->min[1] &&
                b.min[1] + y < plane->max[1] && b.max[2] + z > plane->min[2] && b.min[2] + z < plane->max[2]) return state;
    }
    return -1;
#endif
}

namespace {
void quad(Bytes& bytes, const Mat4& pose, float size, const Float4& uv, std::uint32_t color) {
    struct Vertex { Float3 pos; float u, v; std::uint32_t rgba; };
    static_assert(sizeof(Vertex) == 24);
    // 세 효과 모두 무채색이므로 ARGB 값의 메모리 순서가 그대로 RGBA다.
    for (int i = 0; i < 4; ++i) {
        const bool right = i == 1 || i == 2, top = i > 1;
        const Vertex v{pose.point({right ? size : -size, top ? size : -size, -0.5f}), uv[right ? 0 : 2], uv[top ? 1 : 3], color};
        const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
        bytes.insert(bytes.end(), p, p + sizeof v);
    }
}

}  // namespace

void ScreenEffects::Input::extract(const Head& head, const World& world, const Blocks& blocks, const BlockModels& models, const Atlas& atlas) {
    block = false;
    if (!hasPlayer || sleeping) return;
    auto uv = [](const Sprite& s) { return Float4{s.u0, s.v0, s.u1, s.v1}; };
    const int state = head.blockingState(blocks,aspect,[&](int x, int y, int z) { return world.block(x,y,z); });
    if (state >= 0) {
        block = true;
        blockUv = uv(*models.particle(state));
    }
    if (!firstPerson || spectator) return;
    if (eyeInWater) {
        const int x = mth::floor(head.eye[0]), y = mth::floor(head.eye[1]), z = mth::floor(head.eye[2]);
        const int level = x >= -30000000 && z >= -30000000 && x < 30000000 && z < 30000000
            ? std::max(world.blockLight(x, y, z), world.skyLight(x, y, z) - head.skyDarken) : 15;
        const float v = float(level) / 15;
        brightness = mth::lerp(world.dimension().ambientLight, v / (4 - 3 * v), 1.f);
    }
    if (onFire) fireUv = uv(atlas.find("minecraft:block/fire_1"));
}

void ScreenEffects::activate(const ItemStack& stack, LegacyRandom& random) {
    item = stack;
    ticks = 40;
    offX = random.nextFloat() * 2 - 1;
    offY = random.nextFloat() * 2 - 1;
}

void ScreenEffects::tick() {
    if (ticks > 0 && --ticks == 0) item = {};
}

void ScreenEffects::reset() {
    ticks = 0;
    item = {};
}

gpu::Slice ScreenEffects::activationLight(RenderContext& gfx) {
    Mat4 m;
    m.scale(1, -1, 1).rotateY(1.0821041f).rotateX(3.2375858f).rotateY(-kPi / 8).rotateX(3 * kPi / 4);
    const float k = 1 / std::sqrt(0.2f * 0.2f + (1.f + 0.7f * 0.7f));
    return gfx.uniform(Std140().vec3(m.direction({0.2f * k, k, -0.7f * k})).vec3(m.direction({-0.2f * k, k, 0.7f * k})));
}

void ScreenEffects::submit(const Input& in, Features* out, const Callbacks& cb) const {
    if (!in.sleeping && in.hasPlayer) {
        constexpr const char* atlas = "minecraft:textures/atlas/blocks.png";
        Bytes bytes;
        auto emit = [&](const char* pipeline, const std::string& texture) {
            RenderType type;
            type.pipeline = pipeline;
            type.vertexSize = 24;
            if (cb.texture) type.texture = cb.texture(texture);
            if (cb.observe) cb.observe(Features::TranslucentCustom, Features::Custom, type, texture, bytes, 0);
            if (out) out->submit(Features::TranslucentCustom, Features::Custom).vertices(type) = std::move(bytes);
            bytes.clear();
        };
        if (in.block) {
            quad(bytes, {}, 1, in.blockUv, 0xff191919u);
            emit("block_screen_effect", atlas);
        }
        if (in.firstPerson && !in.spectator) {
            if (in.eyeInWater) {
                const float u = -in.yaw / 64, v = in.pitch / 64;
                const auto gray = std::uint32_t(mth::floor(in.brightness * 255));
                quad(bytes, {}, 1, {u, v, u + 4, v + 4}, 0x19000000u | gray * 0x010101u);
                emit("block_screen_effect", "minecraft:textures/misc/underwater.png");
            }
            if (in.onFire) {
                for (float sign : {1.f, -1.f}) {
                    Mat4 pose;
                    pose.translate(0.24f * sign, -0.3f, 0).rotateY(-sign * float(3.14159265358979323846 / 18));
                    quad(bytes, pose, 0.5f, in.fireUv, 0xe5ffffffu);
                }
                emit("fire_screen_effect", atlas);
            }
        }
    }
    if (ticks <= 0 || in.hideGui || !cb.item) return;
    const float t = (float(40 - ticks) + in.partialTick) / 40, t2 = t * t, t3 = t * t2;
    const float phase = (10.25f * t3 * t2 - 24.95f * t2 * t2 + 25.5f * t3 - 13.8f * t2 + 4 * t) * kPi;
    const float lateral = std::abs(mth::sin(phase * 2)), depth = mth::sin(phase), tilt = 6 * mth::cos(t * 8) * kDegToRad;
    EntityPose pose;
    pose.translate(offX * 0.3f * in.aspect * lateral, offY * 0.3f * lateral, -10 + 9 * depth)
        .scale(0.8f, 0.8f, 0.8f).rotateY(900 * std::abs(depth) * kDegToRad).rotateX(tilt).rotateZ(tilt);
    cb.item(item, ItemDisplayContext::Fixed, pose, kFullBright, kNoOverlay);
}

}  // namespace mc
