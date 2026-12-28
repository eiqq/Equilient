#ifdef MC_PARTICLE_ENGINE
// particles.cpp 에서 포함한다. 불꽃 하나의 색 추첨도 다음 불꽃의 궤적에 영향을 준다.
void ParticleEngine::firework(Double3 pos, Double3 v, const std::vector<Firework>& fireworks, bool sound) {
    if (fireworks.empty()) {
        auto& rng = levelRandom();
        for (int i = 0; i < rng.nextInt(3) + 2; ++i)
            add(particleOption("poof"), pos, {rng.nextGaussian() * 0.05, 0.005, rng.nextGaussian() * 0.05});
        return;
    }
    auto& p = impl->pending.emplace_back(*impl, "starter", pos);
    p.noRender = true;
    p.base();
    p.vel = v;
    p.fireworks = fireworks;
    p.hit = sound;
    for (auto& burst : p.fireworks) {
        if (burst.colors.empty()) burst.colors.push_back(impl->black);
        if (burst.twinkle) p.twinkle = true;
    }
    p.life = int(fireworks.size()) * 2 - 1 + (p.twinkle ? 15 : 0);
}

void ParticleEngine::Impl::rocket(P& p) {
    auto& rng = p.random;
    const auto play = [&](const char* effect, float pitch) {
        const bool far = particleLength2(particleDelta(p.pos, owner.camera)) >= 256;
        cb.play(std::string("minecraft:entity.firework_rocket.") + effect + (far ? "_far" : ""), p.pos, 20, pitch, true);
    };
    if (p.age == 0 && p.hit) {
        const bool large = p.fireworks.size() >= 3 ||
            std::any_of(p.fireworks.begin(), p.fireworks.end(), [](const Firework& f) { return f.shape == 1; });
        play(large ? "large_blast" : "blast", 0.95f + rng.nextFloat() * 0.1f);
    }
    const int index = p.age / 2;
    if (p.age % 2 == 0 && index < int(p.fireworks.size())) {
        const auto& f = p.fireworks[index];
        const auto option = particleOption("firework");
        const auto spark = [&](Double3 velocity) {
            if (!owner.create(option, p.pos, velocity)) return;
            auto& child = pending.back();
            child.trail = f.trail;
            child.twinkle = f.twinkle;
            child.alpha = 0.99f;
            child.rgb(f.colors[rng.nextInt(int(f.colors.size()))]);
            if (!f.fade.empty()) {
                child.fade = true;
                child.to = particleRgb(f.fade[rng.nextInt(int(f.fade.size()))]);
            }
        };
        if (f.shape == 4) {
            const double dx = rng.nextGaussian() * 0.05, dz = rng.nextGaussian() * 0.05;
            for (int i = 0; i < 70; ++i) {
                const double vx = p.vel[0] * 0.5 + rng.nextGaussian() * 0.15 + dx;
                const double vz = p.vel[2] * 0.5 + rng.nextGaussian() * 0.15 + dz;
                spark({vx, p.vel[1] * 0.5 + rng.nextDouble() * 0.5, vz});
            }
        } else if (f.shape == 2 || f.shape == 3) {
            const auto& points = patterns[f.shape - 2];
            if (points.empty()) throw std::runtime_error("particles.tsv: missing firework pattern");
            spark({points[0][0] * 0.5, points[0][1] * 0.5, 0});
            const float baseAngle = rng.nextFloat() * kPi;
            for (int i = 0; i < 3; ++i) {
                const double angle = baseAngle + float(i) * kPi * (f.shape == 3 ? 0.034 : 0.34);
                const auto sc=particleSinCos(angle);
                const double c=sc[1],s=sc[0];
                for (std::size_t j = 1; j < points.size(); ++j) {
                    const auto& a = points[j - 1];
                    const auto& b = points[j];
                    for (double k = 0.25; k <= 1; k += 0.25) {
                        const double r = mth::lerp(k, a[0], b[0]) * 0.5, y = mth::lerp(k, a[1], b[1]) * 0.5;
                        spark({-r * c, y, -r * s});
                        spark({r * c, y, r * s});
                    }
                }
            }
        } else {
            const int n = f.shape == 1 ? 4 : 2;
            const double speed = f.shape == 1 ? 0.5 : 0.25;
            // 정육면체 겉면에서만 방향을 뽑으므로 안쪽 줄에서는 앞뒤 두 점만 쓴다.
            for (int y = -n; y <= n; ++y) for (int x = -n; x <= n; ++x) {
                const int step = std::abs(x) == n || std::abs(y) == n ? 1 : 2 * n;
                for (int z = -n; z <= n; z += step) {
                    Double3 v{x + particleDiffD(rng) * 0.5, y + particleDiffD(rng) * 0.5, z + particleDiffD(rng) * 0.5};
                    const double length = std::sqrt(particleLength2(v)) / speed + rng.nextGaussian() * 0.05;
                    for (double& a : v) a /= length;
                    spark(v);
                }
            }
        }
        auto flash = particleOption("flash");
        flash.color = f.colors[0];
        owner.create(flash, p.pos);
    }
    if (++p.age > p.life) {
        if (p.twinkle && p.hit) play("twinkle", 0.9f + rng.nextFloat() * 0.15f);
        p.dead = true;
    }
}
#endif
