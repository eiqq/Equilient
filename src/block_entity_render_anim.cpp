#include "block_entity_render.h"

#include <algorithm>
#include <cstring>

namespace mc {
namespace {

std::string_view shortType(std::string_view type) {
    if (type.substr(0, 10) == "minecraft:") type.remove_prefix(10);
    return type;
}

bool chest(std::string_view type) {
    return type == "chest" || type == "trapped_chest" || type == "ender_chest";
}

double distanceSquared(const BlockEntityView& v, bool horizontal, bool fromEntity = false) {
    const auto& c = fromEntity && v.cameraEntity ? *v.cameraEntity : v.camera;
    double x = v.pos.x + 0.5 - c[0], y = v.pos.y + 0.5 - c[1], z = v.pos.z + 0.5 - c[2];
    // 절대 좌표가 있으면 먼 곳에서도 float 반올림 전에 거리를 잰다.
    if ((!fromEntity || !v.cameraEntity) && !(v.pos.x || v.pos.y || v.pos.z) && c == std::array<double, 3>{}) {
        x = v.origin[0] + 0.5;
        y = v.origin[1] + 0.5;
        z = v.origin[2] + 0.5;
    }
    return x*x + (horizontal ? 0.0 : y*y) + z*z;
}

// 책 방향은 Mth.atan2의 1/256 간격 표와 보정항을 쓴다.
float bookAngle(double z, double x) {
    const double d = x*x + z*z;
    std::uint64_t raw;
    std::memcpy(&raw, &d, sizeof(raw));
    raw = 6910469410427058090ull - (raw >> 1);
    double inv;
    std::memcpy(&inv, &raw, sizeof(raw));
    inv *= 1.5 - 0.5 * d * inv * inv;
    const double major = std::max(std::abs(x), std::abs(z)) * inv;
    const double minor = std::min(std::abs(x), std::abs(z)) * inv;
    const double s = std::nearbyint(minor * 256) / 256, phi = std::asin(s);
    const double e = minor * std::cos(phi) - major * s;
    double angle = phi + (6.0 + e*e) * e * (1.0 / 6.0);
    constexpr double pi = 3.141592653589793;
    if (std::abs(z) > std::abs(x)) angle = pi / 2 - angle;
    if (x < 0) angle = pi - angle;
    return float(z < 0 ? -angle : angle);
}

float wrapAngle(float angle) {
    if (angle >= kPi) angle -= 2 * kPi;
    if (angle < -kPi) angle += 2 * kPi;
    return angle;
}

void bookTick(BlockEntityAnimation& a, LegacyRandom& rng) {
    a.prevOpen = a.open;
    a.prevRot = a.rot;
    const auto& p = a.playerDelta;
    if (p && (*p)[0]*(*p)[0] + (*p)[1]*(*p)[1] + (*p)[2]*(*p)[2] < 9) {
        a.targetRot = bookAngle((*p)[2], (*p)[0]);
        a.open += 0.1f;
        if (a.open < 0.5f || rng.nextInt(40) == 0) {
            const float old = a.flipTarget;
            do {
                const int first = rng.nextInt(4);
                a.flipTarget += float(first - rng.nextInt(4));
            } while (old == a.flipTarget);
        }
    } else {
        a.targetRot += 0.02f;
        a.open -= 0.1f;
    }
    a.rot = wrapAngle(a.rot);
    a.targetRot = wrapAngle(a.targetRot);
    a.rot += wrapAngle(a.targetRot - a.rot) * 0.4f;
    a.open = std::clamp(a.open, 0.0f, 1.0f);
    ++a.ticks;
    a.prevFlip = a.flip;
    const float speed = std::clamp((a.flipTarget - a.flip) * 0.4f, -0.2f, 0.2f);
    a.flipSpeed += (speed - a.flipSpeed) * 0.9f;
    a.flip += a.flipSpeed;
}

std::uint32_t darkText(std::uint32_t color) {
    auto dim = [&](int shift) { return std::uint32_t(float(color >> shift & 255u) * 0.4f) << shift; };
    return (color & 0xff000000u) | dim(16) | dim(8) | dim(0);
}

}  // namespace

bool blockEntityOffScreen(std::string_view type) {
    type = shortType(type);
    return type == "beacon" || type == "structure_block" || type == "test_instance_block";
}

int blockEntityViewDistance(std::string_view type, int renderDistance) {
    type = shortType(type);
    if (type == "beacon") return renderDistance * 16;
    if (type == "test_instance_block") return std::max(96, renderDistance * 16);
    if (type == "structure_block") return 96;
    if (type == "end_gateway") return 256;
    if (type == "piston") return 68;
    return 64;
}

bool shouldRenderBlockEntity(const BlockEntityView& v) {
    const auto type = shortType(v.type);
    // 시험 구역은 빛줄기와 경계선 중 하나만 보여도 그린다.
    if (type == "test_instance_block") {
        const double radius = blockEntityViewDistance("beacon", v.renderDistance);
        return distanceSquared(v, true) < radius*radius || distanceSquared(v, false) < 96*96;
    }
    const double radius = blockEntityViewDistance(type, v.renderDistance);
    return distanceSquared(v, type == "beacon") < radius*radius;
}

BlockEntityAnimation& BlockEntityAnimations::at(BlockPos pos, std::string_view type) {
    type = shortType(type);
    auto& a = entries[World::packed(pos)];
    if (a.type != type) {
        a = BlockEntityAnimation{};
        a.type = type;
    }
    return a;
}

void BlockEntityAnimations::load(BlockPos pos, std::string_view type, const Nbt& data) {
    auto& a = at(pos, type);
    if (a.type == "piston") {
        a.prevProgress = a.progress = float(data.number("progress"));
    } else if (a.type == "end_gateway") {
        a.ticks = 0;  // Age는 마지막 패킷을 기준으로 센다.
    } else if (a.type == "mob_spawner") {
        a.delay = data.i32("Delay", 20);
        a.minDelay = data.i32("MinSpawnDelay", 200);
        a.hasDisplayEntity = false;
    } else if (a.type == "trial_spawner") {
        const Nbt* next = data.find("next_mob_spawns_at");
        a.nextMobSpawnsAt = next ? next->integer : 0;
    }
}

void BlockEntityAnimations::event(BlockPos pos, int id, int parameter) {
    auto it = entries.find(World::packed(pos));
    if (it == entries.end() || id != 1) return;
    auto& a = it->second;
    const auto& t = a.type;
    if (chest(t)) a.opening = parameter > 0;
    else if (t == "shulker_box" && (parameter == 0 || parameter == 1)) a.opening = parameter == 1;
    else if (t == "bell") a.direction = std::abs(parameter % 6), a.ticks = 0;
    else if (t == "decorated_pot" && (parameter == 0 || parameter == 1)) a.wobble = parameter, a.ticks = 0;
    else if (t == "end_gateway") a.cooldown = 40;
    else if (t == "mob_spawner") a.delay = a.minDelay;
}

void BlockEntityAnimations::tick() {
    for (auto& entry : entries) {
        auto& a = entry.second;
        const auto& t = a.type;
        if (chest(t) || t == "shulker_box") {
            a.prevOpen = a.open;
            a.open = std::clamp(a.open + (a.opening ? 0.1f : -0.1f), 0.0f, 1.0f);
        } else if (t == "bell") {
            if (a.direction >= 0 && ++a.ticks >= 50) a.direction = -1, a.ticks = 0;
        } else if (t == "enchanting_table") {
            bookTick(a, random);
        } else if (t == "conduit") {
            ++a.ticks;
            if (a.active) ++a.activeRotation;
        } else if (t == "end_gateway") {
            ++a.ticks;
            if (a.cooldown > 0) --a.cooldown;
        } else if ((t == "decorated_pot" && a.wobble >= 0) || (t == "skull" && a.powered)) {
            ++a.ticks;
        } else if (t == "piston") {
            a.prevProgress = a.progress;
            a.progress = std::min(1.0f, a.progress + 0.5f);
        } else if (t == "vault") {
            a.prevSpin = a.spin;
            a.spin = mth::wrapDegrees(float(a.spin) + 10.0f);
        } else if (t == "mob_spawner") {
            if (!a.playerInRange) a.prevSpin = a.spin;
            else if (a.hasDisplayEntity) {
                if (a.delay > 0) --a.delay;
                a.prevSpin = a.spin;
                a.spin = std::fmod(a.spin + 1000.0f / (float(a.delay) + 200.0f), 360.0);
            }
        } else if (t == "trial_spawner") {
            ++a.gameTime;
            if (a.trialSpeed < 0) continue;
            const double delay = double(std::max<std::int64_t>(0, a.nextMobSpawnsAt - a.gameTime));
            a.prevSpin = a.spin;
            a.spin = std::fmod(a.spin + a.trialSpeed / (delay + 200.0), 360.0);
        }
    }
}

bool ber::Render::sign() const {
    if (type != "sign" && type != "hanging_sign") return false;
    if (!cb.font || !cb.language || !cb.text) return true;
    Font& font = *cb.font;
    if (!v.sign || v.sign->obfuscated) {
        auto made = std::make_shared<BlockEntityView::Sign>();
        for (int side = 0; side < 2; ++side) {
            auto& f = made->faces[side];
            const Nbt* face = v.data.find(side ? "back_text" : "front_text");
            const Nbt* messages = face ? face->find("messages") : nullptr;
            if (!messages || messages->list.size() != 4) continue;
            const int index = dye(face->string("color", "black"));
            if (index < 0) continue;
            const auto color = textColor(index);
            f.glowing = face->i32("has_glowing_text") != 0, f.black = color == textColor(dye("black"));
            const auto dark = f.glowing && f.black ? std::uint32_t(-988212) : darkText(color);
            StyledText lines[4];
            try {
                for (int i = 0; i < 4; ++i) {
                    const auto& raw = messages->list[std::size_t(i)];
                    // 종류가 섞인 NBT 목록에서는 빈 키가 안쪽 값을 감싼다.
                    const auto& tag = raw.fields.size() == 1 && raw.fields.front().first.empty() ? raw.fields.front().second : raw;
                    auto split = font.split(flatten(Component::fromNbt(tag), *cb.language), lineWidth());
                    if (!split.empty()) lines[i] = std::move(split.front());
                }
            } catch (const ProtocolError&) {
                continue;  // 한 면의 코덱이 실패하면 빈 표지판이다.
            }
            f.drawn = true;
            for (int i = 0; i < 4; ++i) {
                const float x = float(-font.width(lines[i]) / 2), y = float((i - 2) * lineHeight());
                if (f.glowing) f.edges[i] = font.outline(lines[i], x, y, dark);
                f.lines[i] = font.prepare(lines[i], x, y, f.glowing ? color : dark, false, 0, TextMode::PolygonOffset);
                made->obfuscated |= f.lines[i].obfuscated;
            }
        }
        v.sign = std::move(made);
    }
    const bool close = (v.firstPerson && v.scoping) || distanceSquared(v, false, true) < 16*16;
    for (int side = 0; side < 2; ++side) {
        const auto& f = v.sign->faces[side];
        if (!f.drawn) continue;
        const int packedLight = f.glowing ? kFullBright : light;
        EntityPose p = pose;
        transform(p, side);
        for (int i = 0; i < 4; ++i) {
            if (f.glowing && (f.black || close)) cb.text(f.edges[i], p, packedLight, TextMode::Normal, true);
            cb.text(f.lines[i], p, packedLight, TextMode::PolygonOffset, true);
        }
    }
    return true;
}

}  // namespace mc
