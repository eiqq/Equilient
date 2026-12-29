#ifdef MC_PARTICLE_ENGINE
// particles.cpp 에서 포함한다. 한 종류 안에서도 엔진, 월드, 입자 난수를 섞어 쓴다.
namespace {
std::string_view particleFamily(std::string_view provider) {
    return provider.substr(0, provider.find('$'));
}

float fireflyFade(float progress, float end, float start) {
    progress = std::clamp(progress, 0.0f, 1.0f);
    if (progress >= 1 - end) return (1 - progress) / end;
    return progress <= start ? progress / start : 1;
}

int dripLife(LegacyRandom& random, double ticks) {
    return int(ticks / (random.nextFloat() * 0.8 + 0.2));
}
}  // namespace

bool ParticleEngine::Impl::nature(P& p, const Particle& o, Double3 v) {
    const auto& t = p.type;
    const auto family = particleFamily(p.provider);
    auto& rng = p.random;
    auto& er = engineRandom;
    const auto randomSprite = [&] { p.pick(er); p.base(); };
    if (family == "DripParticle") {
        randomSprite();
        p.resize(0.01f, 0.01f);
        p.gravity = 0.06f;
        const bool hangs = t[0] == 'd', lands = t[0] == 'l';
        if (hangs) {
            p.gravity *= 0.02f;
            p.life = 40;
        } else if (lands) p.life = dripLife(rng, 16);
        else if (t != "falling_nectar" && t != "falling_spore_blossom") p.life = dripLife(rng, 64);
        if (t.find("water") != std::string::npos) p.color = {0.2f, 0.3f, 1};
        else if (t.find("lava") != std::string::npos) {
            if (!hangs) p.color = {1, 0.2857143f, 0.083333336f};
        } else if (t == "falling_nectar") {
            p.life = dripLife(er, 16);
            p.gravity = 0.007f;
            p.color = {0.92f, 0.782f, 0.72f};
        } else if (t == "falling_spore_blossom") {
            p.life = int(64 / (rng.nextFloat() * (0.9f - 0.1f) + 0.1f));
            p.gravity = 0.005f;
            p.color = {0.32f, 0.5f, 0.22f};
        } else {
            const bool honey = t.find("honey") != std::string::npos;
            if (hangs) p.gravity *= 0.01f, p.life = 100;
            else if (!lands) p.gravity = 0.01f;
            else p.life = dripLife(er, honey ? 128 : 28);
            if (!honey) p.color = {0.51171875f, 0.03125f, 0.890625f};
            else if (hangs) p.color = {0.622f, 0.508f, 0.082f};
            else if (lands) p.color = {0.522f, 0.408f, 0.082f};
            else p.color = {0.582f, 0.448f, 0.082f};
        }
    } else if (family == "SuspendedParticle") {
        p.pos[1] -= 0.125;
        p.prev = p.pos;
        if (t == "underwater") randomSprite();
        else {
            if (t == "crimson_spore") v = {er.nextGaussian() * 1e-6f, er.nextGaussian() * 1e-4f, er.nextGaussian() * 1e-6f};
            else if (t == "warped_spore") {
                const double factor = er.nextFloat() * -1.9;
                v = {0, factor * er.nextFloat() * 0.1, 0};
            } else v = {0, -0.8f, 0};
            p.pick(er);
            p.base(v);
        }
        p.resize(0.01f, 0.01f);
        p.size *= rng.nextFloat() * 0.6f + (t == "underwater" ? 0.2f : 0.6f);
        p.life = dripLife(rng, 16);
        p.physics = false;
        p.friction = 1;
        if (t == "underwater") p.color = {0.4f, 0.4f, 0.7f};
        else if (t == "crimson_spore") p.color = {0.9f, 0.4f, 0.5f};
        else if (t == "warped_spore") {
            p.color = {0.1f, 0.1f, 0.3f};
            p.resize(0.001f, 0.001f);
        } else {
            p.life = 500 + er.nextInt(501);
            p.gravity = 0.01f;
            p.color = {0.32f, 0.5f, 0.22f};
        }
    } else if (family == "SuspendedTownParticle") {
        p.pick(er);
        p.base(v);
        const float shade = rng.nextFloat() * 0.1f + 0.2f;
        p.resize(0.02f, 0.02f);
        p.size *= rng.nextFloat() * 0.6f + 0.5f;
        for (double& a : p.vel) a *= 0.02f;
        p.life = dripLife(rng, 20);
        p.directMove = true;
        if (t == "mycelium") p.color.fill(shade);
        if (t == "composter") p.life = 3 + levelRandom.nextInt(5);
        if (t == "dolphin") {
            p.color = {0.3f, 0.5f, 1};
            p.alpha = 1 - er.nextFloat() * 0.7f;
            p.life /= 2;
        }
    } else if (family == "FallingLeavesParticle") {
        randomSprite();
        constexpr double radians = 0.017453292519943295;
        const bool cherry = t == "cherry_leaves";
        p.spin = float((rng.next(1) ? -30 : 30) * radians);
        p.spinAccel = float((rng.next(1) ? -5 : 5) * radians);
        p.life = 300;
        p.gravity = (cherry ? 0.25f : 0.07f) * 1.2f * 0.0025f;
        p.size = (cherry ? 1 : 2) * (rng.next(1) ? 0.05f : 0.075f);
        p.resize(p.size, p.size);
        p.friction = 1;
        p.vel[1] = cherry ? -0.0 : -0.021f;
        const float wind = rng.nextFloat();
        if (cherry) {
            const double angle = wind * 60 * radians;
            const auto sc=particleSinCos(angle);
            p.target = {sc[1] * 2, 0, sc[0] * 2};
        } else p.target[1] = (1000 + wind * 3000) * radians;
        if (t == "tinted_leaves") p.rgb(o.color);
    } else if (t == "falling_dust") {
        if (o.blockState && cb.invisible && cb.invisible(o.blockState)) return p.dead = true;
        p.base();
        if (cb.tint) p.rgb(cb.tint(o.blockState, p.source, true));
        p.size *= 0.67499995f;
        p.life = std::max(1, int(float(dripLife(rng, 32)) * 0.9f));
        p.spin = (rng.nextFloat() - 0.5f) * 0.1f;
        p.roll = rng.nextFloat() * (2 * kPi);
#if MC >= 260400
    } else if (t == "freezing") {  // FreezingParticle
        p.pick(er);
        p.base(v);
        const auto around = [&] { return (rng.nextFloat() * 2 - 1) * 0.01f; };
        p.vel[0] = around();
        p.vel[1] = around() * 0.25f;
        p.vel[2] = around();
        p.gravity = 0.125f, p.friction = 1;  // 틱은 이 둘을 쓰지 않는다
        p.size *= 0.80999994f;
        p.life = int(std::max(float(dripLife(rng, 32)) * 0.9f, 10.f));
        p.spin = (rng.nextFloat() - 0.5f) * 0.1f;
        p.roll = p.spin * 5;
#endif
    } else if (family == "TerrainParticle" || family == "BreakingItemParticle" || t == "block_marker") {
        const bool terrain = family == "TerrainParticle";
        p.bySprite = true;
        if (terrain || t == "block_marker") {
            if (terrain && !p.debris && (!o.blockState || (cb.terrain && !cb.terrain(o.blockState)))) return p.dead = true;
            if (cb.blockSprite) p.sprite = cb.blockSprite(o.blockState);
            if (!terrain) {
                p.base();
                p.life = 80;
                p.physics = false;
                return true;
            }
            if (cb.tint) p.rgb(cb.tint(o.blockState, p.source, false));
            for (float& c : p.color) c *= 0.6f;
        } else if (cb.itemSprite && t != "sulfur_cube_goo") {
            if (t == "item") p.sprite = cb.itemSprite(o.item, er);
            else {
                const char* id = t == "item_slime" ? "minecraft:slime_ball" : t == "item_cobweb" ? "minecraft:cobweb" : "minecraft:snowball";
                p.sprite = cb.itemSprite(newItemStack(id), er);
            }
        }
        p.base(terrain ? v : Double3{});
        p.gravity = 1;
        p.size *= 0.5f;
        const float u = rng.nextFloat() * 3, w = rng.nextFloat() * 3;
        p.u0 = (u + 1) / 4, p.u1 = u / 4;
        p.v0 = w / 4, p.v1 = (w + 1) / 4;
        if (t == "item") {
            for (int i = 0; i < 3; ++i) p.vel[i] = p.vel[i] * 0.1f + v[i];
        } else if (t == "block_crumble") {
            p.vel = {};
            p.life = er.nextInt(10) + 1;
        } else if (t == "dust_pillar") {
            p.vel = {er.nextGaussian() / 30, v[1] + er.nextGaussian() / 2, er.nextGaussian() / 30};
            p.life = er.nextInt(20) + 20;
        }
    } else if (t == "current_down") {
        randomSprite();
        p.life = int(rng.nextFloat() * 60) + 30;
        p.physics = false;
        p.vel[1] = -0.05;
        p.resize(0.02f, 0.02f);
        p.size *= rng.nextFloat() * 0.6f + 0.2f;
        p.gravity = 0.002f;
        p.propulsion = MC >= 260400 ? o.scale : 0.6f;  // 도는 반지름
    } else if (t == "fishing" || t == "rain" || t == "splash") {
        if (t != "fishing") p.pick(er);
        p.base(Double3{});
        p.vel[0] *= 0.3f;
        p.vel[1] = rng.nextFloat() * 0.2f + 0.1f;
        p.vel[2] *= 0.3f;
        p.resize(0.01f, 0.01f);
        p.life = dripLife(rng, 8);
        if (t == "fishing") p.vel = v;
        else if (t == "rain") p.gravity = 0.06f;
        else {
            p.gravity = 0.04f;
            if (v[1] == 0 && (v[0] != 0 || v[2] != 0)) p.vel = {v[0], 0.1, v[2]};
        }
    } else if (t == "bubble" || t == "bubble_column_up" || t == "sulfur_bubbles") {
        randomSprite();
        p.resize(0.02f, 0.02f);
        const bool sulfur = t == "sulfur_bubbles";
        if (sulfur) v[2] = v[1];  // 생성자가 두 번째 값을 수평 z 로 쓴다.
        if (!sulfur) p.size *= rng.nextFloat() * 0.6f + 0.2f;
        for (int i = 0; i < 3; ++i)
            if (!sulfur || i != 1) p.vel[i] = v[i] * 0.2f + (rng.nextFloat() * 2 - 1) * 0.02f;
        if (t != "bubble") p.gravity = sulfur ? -0.04f : -0.125f, p.friction = 0.85f;
        if (sulfur) {
            p.minSize = p.size = 0.02f + 0.02f * rng.nextFloat();
            p.life = 2147483647;
            p.target[1] = p.pos[1] + 4 - 1;
        } else p.life = dripLife(rng, t == "bubble" ? 8 : 40);
        if (t == "bubble_column_up") p.propulsion = o.power;  // 26.4: 물 밖에서 터질 확률
    } else if (t == "bubble_pop") {
        p.base();
        p.life = 4;
        p.gravity = 0.008f;
        p.vel = v;
    } else if (t == "noxious_gas") {
        smoke(p, v, {0.1f, 0.1f, 0.1f}, 3, 0.3f, 5, -0.02f, true);
        p.color.fill(1);
        p.life = int(6 / (rng.nextFloat() * 0.5 + 0.5) * 3);
        p.translucent = true;
    } else if (t == "noxious_gas_cloud" || t == "geyser") {
        p.noRender = true;
        p.base();
        p.life = 20;
        p.target = v;
        p.delay = o.waterBlocks;
    } else if (t == "geyser_base" || t == "geyser_poof") {
        for (double& a : p.pos) a += (er.nextFloat() - 0.5f) * 0.5f;
        p.pos[1] += 0.2f;
        p.prev = p.pos;
        const float f = o.power + 0.25f * float(o.waterBlocks);
        smoke(p, v, {f, f, f}, 3 + 0.125f * float(o.waterBlocks), 0, 0, 0, true);
        p.friction = 0.725f;
        p.color.fill(1);
        p.vel[1] = std::abs(p.vel[1]);
        p.life = int(25 * (0.8f + 0.2f * levelRandom.nextFloat()));
    } else if (t == "geyser_plume") {
        p.pos[0] += (er.nextFloat() - 0.5f) * 0.2f;
        p.pos[1] += er.nextFloat();
        p.pos[2] += (er.nextFloat() - 0.5f) * 0.2f;
        p.prev = p.start = p.pos;
        p.base(v);
        const int height = int(5u * unsigned(std::max(1, o.waterBlocks)));
        p.speedUp = true;
        p.life = int(5u * unsigned(height));
        p.vel[1] = 0;
        p.target = {(levelRandom.nextFloat() - 0.5f) * 0.2f, p.pos[1] + height - 1, (levelRandom.nextFloat() - 0.5f) * 0.2f};
        p.friction = 1;
        p.propulsion = (o.waterBlocks == 1 ? 1.5f : 1.0f) * float(height) * 1.45f;
        p.gravity = -p.propulsion;
        p.minSize = p.size * 0.75f * (2 + float(height) / 8);
        p.maxSize = p.size * 0.75f * (3 + float(height) / 8);
        p.size = p.minSize;
    } else if (family == "CampfireSmokeParticle") {
        const bool signal = t == "campfire_signal_smoke";
        randomSprite();
        p.scale(3);
        p.resize(0.25f, 0.25f);
        p.life = rng.nextInt(50) + (signal ? 280 : 80);
        p.gravity = 3e-6f;
        p.vel = v;
        p.vel[1] += rng.nextFloat() / 500;
        p.alpha = signal ? 0.95f : 0.9f;
        p.translucent = true;
    } else if (t == "lava" || t == "firefly") {
        const bool firefly = t == "firefly";
        if (firefly) v = {0.5 - er.nextDouble(), er.next(1) ? v[1] : -v[1], 0.5 - er.nextDouble()};
        p.pick(er);
        p.base(firefly ? v : Double3{});
        for (double& a : p.vel) a *= 0.8f;
        if (firefly) {
            p.speedUp = p.translucent = true;
            p.friction = 0.96f;
            p.size *= 0.75f;
            p.life = 200 + er.nextInt(101);
            p.scale(1.5f);
            p.alpha = 0;
        } else {
            p.gravity = 0.75f;
            p.friction = 0.999f;
            p.vel[1] = rng.nextFloat() * 0.4f + 0.05f;
            p.size *= rng.nextFloat() * 2 + 0.2f;
            p.life = dripLife(rng, 16);
        }
    } else return false;
    return true;
}

namespace {
// 독가스가 떠오르려면 한 칸 아래 물속의 두 점 사이도 트여 있어야 한다.
bool gasReachable(const ParticleEngine::Callbacks& cb, Int3 from, Double3 to) {
    if (cb.gas) return cb.gas(from, to);
    Int3 cell = particleCell(to);
    if (cb.shapes && !cb.air(cell) && !cb.shapes(cb.block(cell), cell).empty()) return false;
    --cell[1];
    if (cb.fluid(cell) != 1) return false;
    const Double3 origin{from[0] + 0.5, from[1] - 0.5, from[2] + 0.5};
    const Double3 d{to[0] - origin[0], -0.25, to[2] - origin[2]};
    if (d[0] * d[0] + 0.0625 + d[2] * d[2] > 9) return false;
    if (!cb.shapes) return true;
    for (int x = std::min(cell[0], from[0]); x <= std::max(cell[0], from[0]); ++x) {
        for (int z = std::min(cell[2], from[2]); z <= std::max(cell[2], from[2]); ++z) {
            const Int3 at{x, cell[1], z};
            for (const auto& box : cb.shapes(cb.block(at), at)) {
                double enter = 0, leave = 1;
                for (int i = 0; i < 3; ++i) {
                    const double low = box.min[i] + at[i] - origin[i], high = box.max[i] + at[i] - origin[i];
                    if (std::abs(d[i]) < 1e-7) {
                        if (low > 0 || high <= 0) leave = -1;
                    } else {
                        enter = std::max(enter, (d[i] > 0 ? low : high) / d[i]);
                        leave = std::min(leave, (d[i] > 0 ? high : low) / d[i]);
                    }
                }
                if (enter < 1 && leave > 0 && enter <= leave) return false;
            }
        }
    }
    return true;
}
}  // namespace

bool ParticleEngine::Impl::natureTick(P& p) {
    const auto& t = p.type;
    const auto family = particleFamily(p.provider);
    auto& rng = p.random;
    auto& v = p.vel;
    const auto expire = [&] (bool countdown) {
        p.prev = p.pos;
        p.dead = countdown ? p.life-- <= 0 : p.age++ >= p.life;
        return p.dead;
    };
    const auto drag = [&](double f) { for (double& a : v) a *= f; };
    const auto water = [&] {
        const int fluid = cb.fluid(particleCell(p.pos));
        return fluid == 1 || fluid == 3;
    };
    if (family == "DripParticle") {
        const bool hangs = t[0] == 'd', falls = t[0] == 'f';
        const int fluid = t.find("water") != std::string::npos ? 1 : t.find("lava") != std::string::npos ? 2 : 0;
        if (hangs && fluid == 2) p.color = {1, 16.0f / float(56 - p.life), 4.0f / float(48 - p.life)};
        if (expire(true)) {
            if (hangs) owner.add(particleOption("falling_" + t.substr(9)), p.pos, v);
            return true;
        }
        v[1] -= p.gravity;
        p.move(v);
        if (hangs) drag(0.02);
        if (falls && p.ground) {
            p.dead = true;
            if (fluid || t == "falling_honey" || t == "falling_obsidian_tear") {
                const char* land = fluid == 1 ? "splash" : fluid == 2 ? "landing_lava" : t == "falling_honey" ? "landing_honey" : "landing_obsidian_tear";
                owner.add(particleOption(land), p.pos, {});
            }
            if (t == "falling_honey" || t.find("dripstone") != std::string::npos) {
                const char* sound = !fluid ? "minecraft:block.beehive.drip" : fluid == 1 ?
                    "minecraft:block.pointed_dripstone.drip_water" : "minecraft:block.pointed_dripstone.drip_lava";
                const float volume = rng.nextFloat() * (1 - 0.3f) + 0.3f;
                cb.play(sound, p.pos, volume, 1, false);
            }
            return true;
        }
        drag(0.98f);
        const Int3 at = particleCell(p.pos);
        if (fluid && cb.fluid(at) == fluid && p.pos[1] < float(at[1]) + cb.fluidHeight(at)) p.dead = true;
    } else if (family == "SuspendedTownParticle") {
        if (expire(true)) return true;
        p.move(v);
        drag(0.99);
    } else if (family == "FallingLeavesParticle") {
        if (expire(true)) return true;
        const float progress = float(300 - p.life) / 300;
        if (t == "cherry_leaves") {
            const double f = std::pow(double(progress), 1.25);
            v[0] += p.target[0] * f * 0.0025f;
            v[2] += p.target[2] * f * 0.0025f;
        } else {
            const auto sc=particleSinCos(progress*p.target[1]);
            v[0] += progress * sc[1] * 10 * 0.0025f;
            v[2] += progress * sc[0] * 10 * 0.0025f;
        }
        v[1] -= p.gravity;
        p.spin += p.spinAccel / 20;
        p.oldRoll = p.roll;
        p.roll += p.spin / 20;
        p.move(v);
        p.dead = p.ground || (p.life < 299 && (v[0] == 0 || v[2] == 0));
        if constexpr (MC >= 260400) if (!p.dead) ++p.age;
    } else if (t == "falling_dust") {
        if (expire(false)) return true;
        p.spriteAge();
        p.oldRoll = p.roll;
        p.roll += kPi * p.spin * 2;
        if (p.ground) p.oldRoll = p.roll = 0;
        p.move(v);
        v[1] = std::max(v[1] - 0.003f, double(-0.14f));
#if MC >= 260400
    } else if (t == "freezing") {
        if (expire(false)) return true;
        p.oldRoll = p.roll;
        p.roll += kPi * p.spin * 2 * float(std::exp(double(float(p.age) / -8)));
        if (p.ground && !p.hit) p.life = p.age + 20, p.hit = true;  // 땅에 닿으면 1초만 더 남는다
        p.move(v);
        v[1] = std::max(v[1] - 0.003f, double(-0.14f));
#endif
    } else if (t == "current_down") {
        if (expire(false)) return true;
        v[0] = (v[0] + p.propulsion * mth::cos(p.spin)) * 0.07;
        v[2] = (v[2] + p.propulsion * mth::sin(p.spin)) * 0.07;
        p.move(v);
        p.dead = !water() || p.ground;
        p.spin += 0.08f;
    } else if (t == "fishing" || t == "rain" || t == "splash") {
        const int step = 60 - p.life;
        if (expire(true)) return true;
        v[1] -= p.gravity;
        p.move(v);
        drag(0.98f);
        if (t == "fishing") {
            const float size = float(step) * 0.001f;
            p.resize(size, size);
            p.spriteAge(step % 4, 4);
        } else {
            if (p.ground) {
                p.dead = rng.nextFloat() < 0.5f;
                v[0] *= 0.7f, v[2] *= 0.7f;
            }
            const Int3 at = particleCell(p.pos);
            const double top = std::max(cb.surface(p.pos), double(cb.fluidHeight(at)));
            if (top > 0 && p.pos[1] < at[1] + top) p.dead = true;
        }
    } else if (t == "bubble") {
        if (expire(true)) return true;
        v[1] += 0.002;
        p.move(v);
        drag(0.85f);
        p.dead = !water();
    } else if (t == "bubble_pop") {
        if (expire(false)) return true;
        v[1] -= p.gravity;
        p.move(v);
        p.spriteAge();
    } else if (t == "bubble_column_up") {
        p.tickBase();
        if (!p.dead && !water()) {
            p.dead = true;
#if MC >= 260400
            if (levelRandom.nextFloat() < p.propulsion) {
                owner.addAlwaysVisible(particleOption("bubble_pop"), p.pos, {});
                cb.play("minecraft:block.bubble_column.bubble_pop", p.pos, 1, 1, false);
            }
#endif
        }
    } else if (t == "sulfur_bubbles") {
        p.tickBase();
        if (!p.dead && (cb.fluid(particleCell(p.pos)) != 1 || p.pos[1] >= p.target[1] || p.pos[1] <= p.prev[1])) p.dead = true;
        for (int i : {0, 2}) {
            const float amount = rng.nextFloat() * 0.003f;
            v[i] += amount * (rng.next(1) ? 0.5 : -0.5);
        }
        p.move({v[0], 0, v[2]});
        const float progress = float((p.pos[1] - p.start[1]) / (p.target[1] - p.start[1]));
        p.size = p.minSize + progress * (0.15f - p.minSize);
    } else if (t == "noxious_gas") {
        p.tickBase();
        p.spriteAge();
        const float life = float(p.life), elapsed = float(p.age) - life / 2;
        if (elapsed > 0) p.alpha = (life - elapsed) / life;
    } else if (t == "noxious_gas_cloud") {
        p.tickBase();
        if (p.age % 2 == 0) {
            const Int3 at = particleCell(p.pos);
            double dx = levelRandom.nextFloat() - 0.5f, dz = levelRandom.nextFloat() - 0.5f;
            const double len = std::sqrt(dx * dx + dz * dz);
            if (len < 1e-5f) dx = dz = 0;
            else dx /= len, dz /= len;
            const float r = levelRandom.nextFloat() * 3;
            const Double3 to{at[0] + 0.5 + dx * r, at[1] + 0.25, at[2] + 0.5 + dz * r};
            if (gasReachable(cb, at, to)) owner.add(particleOption("noxious_gas"), to, {}, false, true);
        }
    } else if (t == "geyser") {
        p.tickBase();
        const auto emit = [&](const char* type, int count, float power) {
            auto child = particleOption(type);
            child.waterBlocks = p.delay;
            child.power = power;
            for (int i = 0; i < count; ++i) owner.add(child, p.pos, p.target);
        };
        if (p.age % 2 == 0) emit("geyser_base", 2, 1.5f);
        emit("geyser_plume", int(unsigned(p.delay) + 2u), 1);
        if (p.age % 10 == 0) emit("geyser_poof", 20, 2);
    } else if (t == "geyser_plume") {
        p.tickBase();
        if (p.friction != 0 && (v[1] < 0 || p.pos[1] > p.target[1] || p.pos[1] == p.prev[1])) {
            p.life = std::min(p.life, p.age + 5);
            p.friction = 0;
        }
        const double progress = std::clamp((p.pos[1] - p.start[1]) / (p.target[1] - p.start[1]), 0.0, 1.0);
        p.gravity = p.propulsion * float(std::pow(progress, 3.0)) * 0.12f;
        v[0] = progress * p.target[0], v[2] = progress * p.target[2];
        p.spriteAge();
        p.size = p.minSize + float(progress * (p.maxSize - p.minSize));
    } else if (family == "CampfireSmokeParticle") {
        if (expire(false) || p.alpha <= 0) return p.dead = true;
        for (int i : {0, 2}) {
            const float amount = rng.nextFloat() / 5000;
            v[i] += rng.next(1) ? amount : -amount;
        }
        v[1] -= p.gravity;
        p.move(v);
        if (p.age >= p.life - 60 && p.alpha > 0.01f) p.alpha -= 0.015f;
    } else if (t == "lava") {
        p.tickBase();
        if (!p.dead && rng.nextFloat() > float(p.age) / float(p.life)) owner.add(particleOption("smoke"), p.pos, v);
    } else if (t == "firefly") {
        p.tickBase();
        if (!cb.air(particleCell(p.pos))) return p.dead = true;
        p.alpha = fireflyFade(float(p.age) / float(p.life), 0.3f, 0.5f);
        if (rng.nextFloat() > 0.95f || p.age == 1)
            for (double& a : v) a = -0.05f + 0.1f * rng.nextFloat();
    } else return false;
    return true;
}

void ParticleEngine::Impl::natureRender(P& p, float partial, float& size, int& light) {
    if (p.look == Look::Marker) size = 0.5f;
    if (p.look == Look::Lava || p.look == Look::Tear) light = (light & 0xff0000) | 240;
    if (p.look == Look::Lava || p.look == Look::Firefly || p.look == Look::Puff) {
        const float progress = (float(p.age) + partial) / float(p.life);
        if (p.look == Look::Firefly) light = int(255 * fireflyFade(progress, 0.1f, 0.3f));
        else if (p.look == Look::Lava) size *= 1 - progress * progress;
        else size *= std::clamp(progress * 32, 0.0f, 1.0f);
    }
}
#endif
