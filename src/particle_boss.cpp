#ifdef MC_PARTICLE_ENGINE
// particle_events.cpp 에서 포함한다. action 은 소문자 자세·단계 이름, state 는 그 단계가 시작된 뒤 지난 틱이다.
namespace mc {
namespace {
static Double3 bossLook(float yaw, float pitch) {
    const float y = -yaw * kDegToRad, x = pitch * kDegToRad;
    const float c = mth::cos(x);
    return {mth::sin(y) * c, -mth::sin(x), mth::cos(y) * c};
}

static void tickDragonParticles(ParticleEngine& engine, const ParticleEngine::Entity& e, LegacyRandom& r) {
    const auto explodeAt = [&](const char* type, Double3 p) {
        p[0] += (r.nextFloat() - 0.5f) * 8;
        p[1] += 2.0 + (r.nextFloat() - 0.5f) * 4;
        p[2] += (r.nextFloat() - 0.5f) * 8;
        engine.add(particleOption(type), p);
    };
    if (e.action == "dead" || (e.action.empty() && e.state > 0)) {
        // 죽은 뒤에는 tickDeath 가 먼저 폭발을 만들고 위로 움직인 다음에 aiStep 이 실행된다.
        if (e.state >= 180 && e.state <= 200)
            explodeAt("explosion_emitter", e.prev.value_or(Double3{e.pos[0], e.pos[1] - 0.1f, e.pos[2]}));
        explodeAt("explosion", e.pos);
        return;
    }
    r.nextInt(10);  // 살아 있는 동안 수정 탐색이 단계별 입자보다 앞선다.
    if (e.action == "dying") {
        if (e.state % 10 == 0) explodeAt("explosion_emitter", e.pos);
        return;
    }
    const bool sitting = e.action == "sitting_flaming";
    if (sitting ? (e.state >= 9 || e.state % 2 == 0) : e.action != "landing") return;
    float pitch = -45;
    if (!sitting) {
        const double h = engine.cb.worldSurface ? engine.cb.worldSurface(0,0) : 0;
        const Double3 to = particleDelta(e.pos, {0.5,h + 0.5,0.5});
        const float d = std::max(1.0f, float(std::sqrt(particleLength2(to))) / 4);
        pitch = -(6 / d) * 1.5f * 5;
    }
    auto look = bossLook(e.yaw, pitch);
    const double length = std::sqrt(particleLength2(look));
    for (double& a : look) a /= length;
    const float angle = (std::isnan(e.bodyYaw) ? e.yaw : e.bodyYaw) * kDegToRad;
    const auto head = e.head.value_or(Double3{e.pos[0] + mth::sin(angle) * 6.5f, e.pos[1] + (sitting ? -0.5 : 0.5), e.pos[2] - mth::cos(angle) * 6.5f});
    const auto breath = particleOption("dragon_breath");
    // 자바는 yRot 이 반환하는 새 벡터를 버리므로 여덟 방향이 모두 같다.
    for (int i = 0; i < 8; ++i) {
        auto p = head;
        for (double& a : p) a += r.nextGaussian() / 2;
        if (sitting) {
            for (int j = 0; j < 6; ++j)
                engine.add(breath,p,{-look[0]*0.08f*j,-look[1]*0.6f,-look[2]*0.08f*j});
        } else engine.add(breath,p,{-look[0]*0.08f+e.vel[0],-look[1]*0.3f+e.vel[1],-look[2]*0.08f+e.vel[2]});
    }
}

static void tickParticleBoss(ParticleEngine& engine, int, const ParticleEngine::Entity& e, LegacyRandom& r) {
    const auto& cb = engine.cb;
    auto type = std::string_view(e.type);
    if (type.substr(0,10) == "minecraft:") type.remove_prefix(10);
    const double x=e.pos[0], y=e.pos[1], z=e.pos[2];
    const auto below = [&] { return e.support.value_or(particleCell({x,y-1.e-5f,z})); };
    const auto debris = [&](Int3 at, int n, Double3 pos, bool scatter, bool jump) {
        auto block = particleOption("block");
        block.blockState = eventState(cb,at);
        if (!jump && cb.invisible(block.blockState)) return;
        for (int i = 0; i < n; ++i) {
            auto p = pos;
            if (scatter) for (int j : {0,2}) p[j] += r.nextFloat()*1.4f - 0.7f;
            engine.add(block,p);
        }
    };
    if (type == "ender_dragon") {
        tickDragonParticles(engine,e,r);
    } else if (type == "wither") {
        // 위더에서 charged 는 체력이 절반 이하, state 는 무적 남은 틱이다.
        const float yaw = std::isnan(e.bodyYaw) ? e.yaw : e.bodyYaw;
        auto aura = particleOption("entity_effect");
        aura.color = int(0xffb2b27fu);
        for (int i = 0; i < 3; ++i) {
            const float a = (yaw + 180.0f*float(i-1)) * kDegToRad;
            const Double3 head{x + (i ? mth::cos(a)*1.3*e.scale : 0), y + (i ? 2.2f : 3)*e.scale, z + (i ? mth::sin(a)*1.3*e.scale : 0)};
            const auto point = [&] {
                auto p = head;
                for (double& v : p) v += r.nextGaussian() * (0.3f*e.scale);
                return p;
            };
            engine.add(particleOption("smoke"),point());
            if (e.charged && engine.levelRandom().nextInt(4) == 0) engine.add(aura,point());
        }
        aura.color = int(0xffb2b2e5u);
        if (e.state > 0) for (int i = 0; i < 3; ++i)
            engine.add(aura,{x+r.nextGaussian(),y+r.nextFloat()*(3.3f*e.scale),z+r.nextGaussian()});
    } else if (type == "breeze") {
        const bool jump = e.action == "long_jumping";
        int count;
        if (jump && e.state < 5) count = 3;
        else if (e.action == "sliding") count = 20;
        else if (e.action.empty() || e.action == "standing" || e.action == "shooting" || e.action == "inhaling")
            count = 1 + r.nextInt(1);
        else return;
        if (e.passenger && !jump) return;
        const auto at = particleCell(e.pos);
        auto p = e.pos;
        if (jump) {
            for (int i = 0; i < 3; ++i) p[i] += e.vel[i];
            p[1] += 0.1f;
        } else for (int i : {0,2}) {
            const double half = e.width / 2;
            p[i] = ((p[i] - half) + (p[i] + half)) / 2;
        }
        debris(cb.air(at) ? below() : at,count,p,false,jump);
    } else if (type == "warden") {
        if ((e.action == "digging" || e.action == "emerging" || (e.action.empty() && e.charged)) && e.state < 90)
            debris(below(),30,e.pos,true,false);
    } else if (type == "sniffer" && e.action == "digging" && e.state > 34 && e.state < 120) {
        const float a = -e.yaw*kDegToRad - kPi, c = -mth::cos(-e.pitch*kDegToRad);
        auto at = particleCell({x + mth::sin(a)*c*2.25, y + 0.2f, z + mth::cos(a)*c*2.25});
        const Double3 center{at[0]+0.5,at[1]+0.5-0.65f,at[2]+0.5};
        --at[1];
        debris(at,30,center,false,false);
        if (e.age % 10 == 0 && cb.blockSound) {
            const int s = eventState(cb,at);
            if (!cb.invisible(s)) cb.blockSound(s,at,true);
        }
    } else if ((type == "nautilus" || type == "zombie_nautilus") && e.inWater) {
        const double speed = std::sqrt(particleLength2(e.vel));
        if (r.nextFloat() >= std::clamp(speed * 2, double(0.15f), 1.0)) return;
        const auto look = bossLook(e.yaw,std::clamp(e.pitch,-10.f,10.f));
        const double spread = r.nextDouble()*0.8*(1+speed);
        Double3 v;
        for (double& d : v) d = (r.nextFloat()-0.5)*spread;
        engine.add(particleOption("bubble"), {x-look[0]*1.1,y-look[1]+0.25,z-look[2]*1.1}, v);
    }
}
}  // namespace
}  // namespace mc
#endif
