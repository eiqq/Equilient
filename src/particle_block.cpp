#ifdef MC_PARTICLE_ENGINE
// particle_events.cpp 뒤에서 포함한다. 블록 엔티티의 캐시와 시계는 월드에서 틱마다 받는다.
namespace mc {
namespace {
void conduitParticles(ParticleEngine& engine, Int3 pos, const ParticleEngine::BlockTick& tick) {
    auto& r = engine.levelRandom();
    const auto& cb = engine.cb;
    double wave = mth::sin(float(int(unsigned(tick.age)+35u))*0.1f)/2 + 0.5f;
    wave = (wave*wave + wave)*0.3f;
    const Double3 end{pos[0]+0.5,pos[1]+1.5+wave,pos[2]+0.5};
    const auto shell = particleOption("nautilus");
    // frame 은 월드가 40틱마다 갱신한 전달체 테두리 블록을 x,y,z 순으로 준다.
    for (const Int3& at : tick.frame) if (r.nextInt(50) == 0) {
        Double3 d;
        for (int i=0; i<3; ++i) d[i] = (i == 1 ? -2.f : -0.5f) + r.nextFloat() + float(at[i]-pos[i]);
        engine.add(shell,end,d);
    }
    if (tick.target >= 0) if (const auto e=cb.entity(tick.target)) {
        const float width = 3 + e->width;
        const Double3 d{(r.nextFloat()-0.5f)*width, -1 + r.nextFloat()*e->height, (r.nextFloat()-0.5f)*width};
        auto eye=e->pos;
        eye[1]+=e->eyeHeight;
        engine.add(shell,eye,d);
    }
}

void bellParticles(ParticleEngine& engine, Int3 pos, const ParticleEngine::BlockTick& tick) {
    const auto& cb=engine.cb;
    if (tick.resonance != 40) return;  // 공명 소리는 서버에서 온다.
    std::vector<Double3> raiders;
    int count=0;
    for (int id : tick.nearby) if (const auto e=cb.entity(id)) {
        const auto d=particleLength2(particleDelta(e->pos,eventCenter(pos)));
        if (d >= 48*48) continue;
        ++count; // 입자 수에는 습격자가 아닌 생물도 센다.
        if (e->raider) raiders.push_back(e->pos);
    }
    auto effect=particleOption("entity_effect");
    effect.color=16700985;
    const int n=std::clamp((count-21)/-2,3,15);
    for (const auto& p : raiders) {
        const double dx=p[0]-pos[0], dz=p[2]-pos[2], inv=1/std::sqrt(dx*dx+dz*dz);
        const Double3 point{float(pos[0])+0.5f+inv*dx,float(pos[1])+0.5f,float(pos[2])+0.5f+inv*dz};
        for (int i=0; i<n; ++i) {
            effect.color+=5;
            engine.add(effect,point);
        }
    }
}

void sulfurParticles(ParticleEngine& engine, Int3 pos, std::string_view mode, const ParticleEngine::BlockTick& tick) {
    const auto& cb=engine.cb;
    const bool erupt=mode=="erupting" || mode=="continuous";
    if (mode.empty() || mode=="dry" || (erupt ? tick.age : tick.time)%20) return;
    for (int dy=1; dy<=5; ++dy) {
        const auto at=eventStep(pos,1,dy);
        const int state=eventState(cb,at);
        if (!cb.air(at) && cb.blocks->type(state).name!="minecraft:water" && !eventShapes(cb,at,state,false).empty()) return;
        if (cb.fluid(at)==1) continue;
        auto source=eventCenter(at);
        if (!erupt) engine.add(particleOption("noxious_gas_cloud"),source);
        else {
            auto option=particleOption("geyser");
            option.waterBlocks=dy-1;
            engine.add(option,{source[0],double(at[1]),source[2]});
            if (tick.age%40==0) eventSound(cb,mode=="erupting" ? "block.potent_sulfur.geyser_eruption_active" :
                                          "block.potent_sulfur.geyser_continuous_eruption_active",source,1,1);
        }
        return;
    }
}
}  // namespace

void ParticleEngine::blockEntityTick(Int3 pos, const BlockTick& info) {
    if (!cb.blocks) return;
    const auto center=eventCenter(pos);
    const int state=eventState(cb,pos);
    const auto& type=cb.blocks->type(state).name;
    auto& r=levelRandom();
    const auto prop=[&](const char* name) { return eventProp(cb,state,name); };
    const auto emit=[&](const char* name,Double3 p,Double3 v={}) { add(particleOption(name),p,v); };
    const auto offset=[&](Double3 p,float span) {
        for (double& a:p) a+=(r.nextFloat()-0.5f)*span;
        return p;
    };
    const auto ambient=[&](const char* sound) {
        if (r.nextFloat() <= 0.02f) {
            const float volume=r.nextFloat()*0.25f+0.75f;
            eventSound(cb,sound,center,volume,r.nextFloat()+0.5f);
        }
    };
    if (type=="minecraft:campfire" || type=="minecraft:soul_campfire") {
        if (prop("lit")!="true") return;
        if (r.nextFloat()<0.11f) {
            const auto smoke=particleOption(prop("signal_fire")=="true" ? "campfire_signal_smoke" : "campfire_cosy_smoke");
            for (int i=0; i<r.nextInt(2)+2; ++i) {
                const auto side=[&]() { const double a=r.nextDouble()/3; return r.next(1) ? a : -a; };
                const double x=center[0]+side(), y=pos[1]+r.nextDouble(), top=y+r.nextDouble();
                add(smoke,{x,top,center[2]+side()},{0,0.07,0},true,true);
            }
        }
        const int dir=eventFacing(prop("facing"));
        int x=kSteps[dir][0], z=kSteps[dir][2];
        for (int slot=0; slot<4; ++slot) {
            if ((info.slots & (1<<slot)) && r.nextFloat()<0.2f) {
                const Double3 point{center[0]-(x+z)*0.3125,center[1],center[2]+(x-z)*0.3125};
                for (int n=0; n<4; ++n) emit("smoke",point,{0,0.0005,0});
            }
            const int old=x;
            x=-z; z=old;
        }
    } else if (type=="minecraft:spawner") {
        if (info.active && cb.nearestPlayer && cb.nearestPlayer(center,info.range>0 ? info.range : 16.0)) {
            const Double3 p{pos[0]+r.nextDouble(),pos[1]+r.nextDouble(),pos[2]+r.nextDouble()};
            emit("smoke",p);
            emit("flame",p);
        }
    } else if (type=="minecraft:trial_spawner") {
        const auto mode=prop("trial_spawner_state");
        const bool ominous=prop("ominous")=="true";
        if (mode=="active") {
            const auto p=offset(center,1);
            emit("smoke",p);
            emit(ominous ? "soul_fire_flame" : "flame",p);
        } else if (mode=="cooldown") {
            const auto p=offset(center,0.9f);
            if (!r.nextInt(3)) emit("smoke",p);
            if (info.time%20==0) for (int n=r.nextInt(4)+20; n>0; --n)
                emit("smoke",{center[0],center[1]+0.5,center[2]});
        } else if (!mode.empty() && mode!="inactive" && !r.nextInt(2)) {
            emit(ominous ? "soul_fire_flame" : "small_flame",offset(center,0.9f));
        }
        if (mode=="active" || mode=="waiting_for_players")
            ambient(ominous ? "block.trial_spawner.ambient_ominous" : "block.trial_spawner.ambient");
    } else if (type=="minecraft:vault") {
        if (info.time%20==0 && cb.vault) {
            const auto& face=kSteps[eventFacing(prop("facing"))];
            const Double3 hole{center[0]+face[0]*0.5,center[1]+1.25,center[2]+face[2]*0.5};
            const double range=info.range>0 ? info.range : 4.5;
            const auto players=cb.vault(pos);
            if (!players) return;
            for (const int id:*players) if (const auto player=cb.entity(id)) {
                const auto cell=particleCell(player->pos);
                if (particleLength2(particleDelta(eventCenter(cell),center))>range*range) continue;
                auto target=player->pos;
                target[1]+=player->height/2;
                const auto direction=particleDelta(target,hole);
                for (int i=2+r.nextInt(4); i>0; --i) emit("vault_connection",hole,offset(direction,1));
            }
        }
        if (r.nextFloat()<=0.5f) {
            const Double3 p{pos[0]+(0.1+r.nextDouble()*0.8),pos[1]+(0.25+r.nextDouble()*0.5),pos[2]+(0.1+r.nextDouble()*0.8)};
            emit("smoke",p);
            if (info.active) emit(prop("ominous")=="true" ? "soul_fire_flame" : "small_flame",p);
        }
        if (info.active) ambient("block.vault.ambient");
    } else if (type=="minecraft:conduit") conduitParticles(*this,pos,info);
    else if (type=="minecraft:bell") bellParticles(*this,pos,info);
    else if (type=="minecraft:potent_sulfur") sulfurParticles(*this,pos,prop("potent_sulfur_state"),info);
}
}  // namespace mc
#endif
