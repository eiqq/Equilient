#ifdef MC_PARTICLE_ENGINE
// particles.cpp 안에서 엔진과 같은 상태를 쓴다.
void ParticleEngine::Impl::smoke(P& p,Double3 v,Float3 dir,float scale,float jitter,int maxLife,float gravity,bool physics) {
    p.base({});
    p.friction=.96f;
    p.gravity=gravity;
    p.speedUp=p.animated=true;
    for (int i=0;i<3;++i) p.vel[i]=p.vel[i]*dir[i]+v[i];
    p.color.fill(p.random.nextFloat()*jitter);
    p.size*=.75f*scale;
    p.life=std::max(1,int(maxLife/(p.random.nextFloat()*.8+.2)*scale));
    p.physics=physics;
}

void ParticleEngine::Impl::construct(P& p,const Particle& o,Double3 v) {
    if (nature(p,o,v)) return;
    const auto& t=p.type;
    const auto f=particleFamily(p.provider);
    auto& r=p.random;
    auto& er=engineRandom;
    auto life=[&](double n){return int(n/(r.nextFloat()*.8+.2));};
    auto mix=[&](double scale,double add) {
        for (int i=0;i<3;++i) p.vel[i]=p.vel[i]*scale+v[i]*add;
    };
    auto spread=[&] {
        p.vel[1]*=.2f;
        if (v[0]==0 && v[2]==0) p.vel[0]*=.1f,p.vel[2]*=.1f;
    };
    if (f=="DustParticle" || f=="DustColorTransitionParticle") {
        p.base(v);
        p.friction=.96f;
        p.speedUp=p.animated=p.ramp=true;
        for (double& a:p.vel) a*=.1f;
        p.size*=.75f*o.scale;
        const int base=int(8/(r.nextDouble()*.8+.2));
        p.life=std::max(1,int(float(base)*o.scale));
        const float factor=r.nextFloat()*.4f+.6f;
        auto tint=[&](int c) {
            auto color=particleRgb(c);
            for (float& x:color) x=(r.nextFloat()*.2f+.8f)*x*factor;
            return color;
        };
        if (t=="dust") p.color=tint(o.color);
        else { p.from=tint(o.color); p.to=tint(o.toColor); }
    } else if (f=="SpellParticle") {
        p.base({.5-mathRandom.nextDouble(),v[1],.5-mathRandom.nextDouble()});
        p.friction=.96f; p.gravity=-.1f;
        p.speedUp=p.translucent=p.animated=true;
        spread();
        p.size*=.75f; p.life=life(8); p.physics=false;
        if (cb.scoping && cb.scoping(p.pos)) p.alpha=0;
        if (t=="effect" || t=="instant_effect") p.rgb(o.color),p.power(o.power);
        if (t=="entity_effect") p.rgb(o.color),p.alpha=float(unsigned(o.color)>>24)/255;
        if (t=="witch") {
            const float a=er.nextFloat()*.5f+.35f;
            p.color={a,0,a};
        }
        p.originalAlpha=p.alpha;
    } else if (f=="GlowParticle") {
        if (t=="glow") {
            p.base({.5-er.nextDouble(),v[1],.5-er.nextDouble()});
            p.color=er.next(1)?Float3{.6f,1,.8f}:Float3{.08f,.4f,.4f};
            spread();
            p.life=int(8/(er.nextDouble()*.8+.2));
        } else {
            p.base({});
            const bool spark=t=="electric_spark";
            p.color={1,.9f,1};
            if (t=="wax_on") p.color={.91f,.55f,.08f};
            if (t=="scrape") p.color=er.next(1)?Float3{.29f,.58f,.51f}:Float3{.43f,.77f,.62f};
            for (int i=0;i<3;++i) p.vel[i]=v[i]*(spark?.25:.01);
            if (t=="wax_on" || t=="wax_off") p.vel[0]/=2,p.vel[2]/=2;
            p.life=spark?2+er.nextInt(2):10+er.nextInt(30);
        }
        p.friction=.96f;
        p.speedUp=p.animated=p.glow=true;
        p.size*=.75f; p.physics=false;
    } else if (f=="FlameParticle" || f=="EmissiveRisingParticle") {
        const bool flame=f=="FlameParticle";
        if (flame) p.pick(er);
        p.base(v);
        p.friction=.96f;
        mix(.01f,1);
        // 처음 그릴 때의 흔들림은 충돌 상자를 옮기지 않는다.
        for (double& x:p.pos) x+=particleDiff(r)*.05f;
        p.life=life(8)+4;
        if (flame) {
            p.directMove=p.glow=true;
            if (t=="small_flame") p.scale(.5f);
        } else {
            p.scale(1.5f);
            p.animated=p.translucent=true;
            p.bright=t=="sculk_soul";
        }
    } else if (t=="sculk_charge" || t=="sculk_charge_pop") {
        p.base(v);
        p.friction=.96f;
        p.physics=false;
        p.bright=p.translucent=p.animated=true;
        p.vel=v;
        const bool pop=t=="sculk_charge_pop";
        p.scale(pop?1:1.5f);
        if (!pop) p.oldRoll=p.roll=o.roll;
        p.life=pop?6+er.nextInt(4):8+er.nextInt(12);
    } else if (t=="ash" || t=="white_ash" || t=="smoke" || t=="large_smoke" || t=="white_smoke" || t=="dust_plume") {
        const bool ash=t=="ash" || t=="white_ash", plume=t=="dust_plume";
        if (t=="ash") v={};
        if (t=="white_ash") for (int i=0;i<3;++i) {
            const auto part=[&] { return MC>=260400 && i!=1 ? 2*er.nextFloat()-1 : er.nextFloat(); };  // 26.4: 한쪽이 아니라 사방으로 (WhiteAshParticle.randomDirection)
            const double a=part()*(i==1?-.5:-1.9);
            v[i]=a*part()*.1*(i==1?5:1);
        }
        if (plume) v[1]+=.15f;
        smoke(p,v,plume?Float3{.7f,.6f,.7f}:Float3{.1f,ash?-.1f:.1f,.1f},t=="large_smoke"?2.5f:1,
              t=="white_ash"?0:ash||plume?.5f:.3f,ash?20:plume?7:8,t=="white_ash"?.0125f:ash?.1f:plume?.5f:-.1f,!ash&&!plume);
        p.ramp=true;
        if (plume || t=="white_ash" || t=="white_smoke") p.rgb(12235202);
        if (plume) {
            const float shift=r.nextFloat()*.2f;
            for (float& c:p.color) c-=shift;
        }
    } else if (f=="CritParticle") {
        p.pick(er); p.base({});
        p.friction=.7f; p.gravity=.5f;
        if (t=="damage_indicator") v[1]+=1;
        mix(.1f,.4);
        p.color.fill(r.nextFloat()*.3f+.6f);
        p.size*=.75f;
        p.life=int(6/(r.nextFloat()*.8+.6));
        p.physics=false; p.ramp=true;
        update(p);
        if (t=="damage_indicator") p.life=20;
        if (t=="enchanted_hit") p.color[0]*=.3f,p.color[1]*=.8f;
    } else if (f=="HeartParticle" || t=="note") {
        const bool note=t=="note";
        if (t=="angry_villager") p.pos[1]+=.5;
        p.pick(er); p.base({});
        p.speedUp=p.ramp=true;
        p.physics=note;
        p.friction=note?.66f:.86f;
        for (double& a:p.vel) a*=.01f;
        p.vel[1]+=note?.2:.1;
        p.size*=1.5f; p.life=note?6:16;
        if (note) for (int i=0;i<3;++i)
            p.color[i]=std::max(0.f,mth::sin((float(v[0])+float(i)/3)*(kPi*2))*.65f+.35f);
    } else if (f=="SimpleVerticalParticle") {
        p.pick(er); p.base(v);
        p.vel=v; p.vel[1]+=t=="reset_mob_growth"?.03:-.03;
        p.size*=r.nextFloat()*.6f+.5f;
        p.life=8;
    } else if (f=="PlayerCloudParticle") {
        p.base({});
        p.friction=.96f;
        mix(.1f,1);
        p.color.fill(1-r.nextFloat()*.3f);
        p.size*=1.875f;
        p.life=int(float(int(8/(r.nextFloat()*.8+.3)))*2.5f);
        p.physics=false;
        p.animated=p.translucent=p.ramp=true;
        if (t=="sneeze") p.color={.22f,1,.53f},p.alpha=.4f;
    } else if (t=="dragon_breath") {
        p.base();
        p.friction=.96f;
        p.vel=v;
        p.color={r.nextFloat()*(.8745098f-.7176471f)+.7176471f,0,r.nextFloat()*(.9764706f-.8235294f)+.8235294f};
        p.size*=.75f; p.life=life(20); p.physics=false;
        p.ramp=p.animated=true;
        p.power(o.power);
    } else if (t=="poof" || t=="spit" || t=="snowflake") {
        const bool snow=t=="snowflake";
        p.base();
        p.gravity=snow?.225f:t=="spit"?.5f:-.1f;
        p.friction=snow?1:.9f;
        for (int i=0;i<3;++i) p.vel[i]=v[i]+(r.nextFloat()*2-1)*.05f;
        if (snow) p.color={.923f,.964f,.999f};
        else p.color.fill(r.nextFloat()*.3f+.7f);
        const float first=r.nextFloat();
        p.size=.1f*(first*r.nextFloat()*(snow?1:6)+1);
        p.life=life(16)+2; p.animated=true;
    } else if (f=="TrialSpawnerDetectionParticle") {
        p.base({});
        p.friction=.96f; p.gravity=-.1f;
        p.speedUp=p.animated=p.bright=p.ramp=true;
        v[1]=p.vel[1]*.9+v[1]; p.vel=v;
        p.size*=.75f*1.5f;
        p.life=int(8/(r.nextFloat()*.5f+.5f)*1.5f);
    } else if (t=="flash") {
        p.pick(er); p.base();
        p.life=4; p.translucent=true;
        p.rgb(o.color); p.alpha=float(unsigned(o.color)>>24)/255;
    } else if (t=="totem_of_undying" || t=="end_rod" || t=="firework" || f=="SquidInkParticle") {
        p.base();
        p.simple=p.full=p.translucent=p.animated=true;
        p.vel=v;
        if (f=="SquidInkParticle") {
            p.friction=.92f; p.size=.5f; p.physics=false;
            p.rgb(t=="squid_ink"?0:0x33cc99);
            p.life=int(6/(r.nextFloat()*.8f+.2f));
        } else {
            p.size*=.75f;
            p.life=(t=="firework"?48:60)+r.nextInt(12);
            p.friction=.91f;
            if (t=="firework") p.alpha=.99f,p.gravity=.1f;
            else if (t=="end_rod") {
                p.gravity=.0125f; p.directMove=p.fade=true;
                p.to=particleRgb(15916745);
            } else {
                p.friction=.6f; p.gravity=1.25f;
                const bool yellow=r.nextInt(4)==0;
                p.color={(yellow?.6f:.1f)+r.nextFloat()*.2f,(yellow?.6f:.4f)+r.nextFloat()*.3f,r.nextFloat()*.2f};
            }
        }
    } else if (f=="FlyTowardsPositionParticle" || t=="ominous_spawning" || t=="portal" || t=="reverse_portal") {
        p.pick(er); p.base();
        p.vel=v;
        if (t=="portal" || t=="reverse_portal") {
            p.size=.1f*(r.nextFloat()*.2f+.5f);
            const float b=r.nextFloat()*.6f+.4f;
            p.color={b*.9f,b*.3f,b};
            p.life=int(r.nextFloat()*10)+40;
            if (t=="reverse_portal") p.size*=1.5f,p.life=int(r.nextFloat()*2)+60;
        } else {
            p.physics=false;
            for (int i=0;i<3;++i) p.prev[i]=p.pos[i]+=v[i];
            p.size=.1f*(r.nextFloat()*.5f+.2f);
            if (t=="ominous_spawning") {
                p.life=int(r.nextFloat()*5)+25;
                p.bright=true;
                p.scale(3+levelRandom.nextFloat()*2);
            } else {
                const float b=r.nextFloat()*.6f+.4f;
                p.color={b*.9f,b*.9f,b};
                p.life=int(r.nextFloat()*10)+30;
                if (t=="vault_connection") p.scale(1.5f),p.bright=p.translucent=true,p.alpha=0;
            }
        }
    } else if (t=="vibration" || t=="trail" || t=="shriek") {
        p.pick(er); p.base(t=="trail"?v:Double3{});
        p.target=o.target; p.life=o.ticks;
        if (t=="trail") {
            p.full=true; p.size=.26f;
            for (int i=0;i<3;++i) {
                const int c=(o.color>>(16-i*8))&255;
                p.color[i]=float(std::min(255,int(float(c)*(.875f+r.nextFloat()*.25f))))/255;
            }
        } else {
            p.bright=p.translucent=true;
            if (t=="shriek") {
                p.delay=o.ticks; p.life=30; p.size=.85f; p.vel={0,.1,0};
            } else {
                p.size=.3f; p.dest=o.targetEntity; p.yOffset=o.targetYOffset;
                if (p.destination()) p.faceTarget(),p.rotO=p.rot,p.pitchO=p.pitch;
            }
        }
    } else if (t=="explosion" || t=="sweep_attack" || t=="sonic_boom") {
        p.base({});
        p.full=p.animated=true;
        const bool sweep=t=="sweep_attack";
        p.life=sweep?4:6+r.nextInt(4);
        p.color.fill(r.nextFloat()*.6f+.4f);
        p.size=(sweep?1.f:2.f)*(1-float(v[0])*.5f);
        if (t=="sonic_boom") p.life=16,p.size=1.5f;
    } else if (f=="GustParticle") {
        p.base();
        p.full=p.animated=true;
        p.life=12+r.nextInt(4);
        p.size=1; p.resize(1,1);
        if (t=="small_gust") p.scale(.15f);
    } else if (t=="explosion_emitter" || f=="GustSeedParticle") {
        p.noRender=true;
        p.base({});
        p.life=t=="explosion_emitter"?8:t=="gust_emitter_large"?7:3;
    } else if (t=="elder_guardian") {
        p.noRender=true; p.base();
        p.group=Guardian; p.life=30;
    } else p.dead=true;
}

void ParticleEngine::Impl::update(P& p) {
    const auto& t=p.type;
    const auto f=particleFamily(p.provider);
    if (t=="starter") { rocket(p); return; }
    if (p.group==Pickup) {
        p.dead=++p.age==3;
        p.oldTarget=p.target;
        p.destination();
        return;
    }
    if (natureTick(p)) return;
    if (t=="shriek" && p.delay>0) { --p.delay; return; }
    if (f=="GustSeedParticle" || t=="explosion_emitter") {
        const bool explosion=t=="explosion_emitter", small=t=="gust_emitter_small";
        if (!small || p.age%3==0) for (int n=0;n<(explosion?6:3);++n) {
            auto pos=p.pos;
            for (double& a:pos) a+=particleDiffD(p.random)*(explosion?4:small?1:3);
            owner.add(particleOption(explosion?"explosion":"gust"),pos,{float(p.age)/float(p.life),0,0});
        }
        p.dead=explosion?++p.age==p.life:p.age++==p.life;
        return;
    }
    if (t=="trail" || t=="vibration" || t=="portal" || t=="reverse_portal" || f=="FlyTowardsPositionParticle" || t=="ominous_spawning") {
        p.prev=p.pos;
        if (p.age++>=p.life) { p.dead=true; return; }
        if (t=="trail" || t=="vibration") {
            if (!p.destination()) { p.dead=true; return; }
            // 마지막 틱의 0 나눗셈까지 바닐라와 같아야 한다.
            const double a=1./(p.life-p.age);
            for (int i=0;i<3;++i) p.pos[i]=mth::lerp(a,p.pos[i],p.target[i]);
            if (t=="vibration") p.faceTarget();
        } else {
            const float a=float(p.age)/float(p.life);
            if (t=="reverse_portal") {
                for (int i=0;i<3;++i) p.pos[i]+=p.vel[i]*a;
                return;
            }
            const float b=t=="portal"?1-(-a+a*a*2):1-a;
            for (int i=0;i<3;++i) p.pos[i]=p.start[i]+p.vel[i]*b;
            if (t=="portal") p.pos[1]+=1-a;
            else if (t=="ominous_spawning") {
                for (int i=0;i<3;++i) {
                    const int c=(-12210434>>(16-8*i))&255;
                    p.color[i]=float(c+int(a*float(255-c)))/255;
                }
            } else {
                float drop=1-b;
                drop*=drop; drop*=drop;
                p.pos[1]-=drop*1.2f;
            }
        }
        return;
    }
    if (t=="explosion" || t=="sonic_boom" || t=="sweep_attack" || f=="GustParticle") {
        p.prev=p.pos;
        p.dead=p.age++>=p.life;
    } else if (t=="dragon_breath") {
        p.prev=p.pos;
        if (p.age++>=p.life) { p.dead=true; return; }
        if (p.ground) p.vel[1]=0,p.hit=true;
        if (p.hit) p.vel[1]+=.002;
        p.move(p.vel);
        if (p.pos[1]==p.prev[1]) p.vel[0]*=1.1,p.vel[2]*=1.1;
        p.vel[0]*=p.friction; p.vel[2]*=p.friction;
        if (p.hit) p.vel[1]*=p.friction;
    } else {
        if (t=="dust_plume") p.gravity*=.88f,p.friction*=.92f;
        p.tickBase();
    }
    if (p.animated) p.spriteAge();
    if (p.simple) {
        if (p.age>p.life/2) {
            p.alpha=1-float(p.age-p.life/2)/float(p.life);
            if (p.fade) for (int i=0;i<3;++i) p.color[i]=mth::lerp(.2f,p.color[i],p.to[i]);
        }
        if (f=="SquidInkParticle" && !p.dead && cb.air(particleCell(p.pos))) p.vel[1]-=.0074f;
        if (p.trail && p.age<p.life/2 && (p.age+p.life)%2==0 && owner.create(particleOption("firework"),p.pos)) {
            auto& child=pending.back();
            child.color=p.color; child.age=child.life/2; child.twinkle=p.twinkle;
        }
    } else if (f=="CritParticle") p.color[1]*=.96f,p.color[2]*=.9f;
    else if (t=="snowflake") p.vel[0]*=.95f,p.vel[1]*=.9f,p.vel[2]*=.95f;
    else if (f=="SpellParticle") p.alpha=cb.scoping && cb.scoping(p.pos)?0:mth::lerp(.05f,p.alpha,p.originalAlpha);
    else if (f=="PlayerCloudParticle" && !p.dead && cb.nearestPlayer) {
        const auto player=cb.nearestPlayer(p.pos,2);
        if (player && p.pos[1]>player->pos[1]) {
            p.pos[1]=mth::lerp(.2,p.pos[1],player->pos[1]);
            p.vel[1]=mth::lerp(.2,p.vel[1],player->vel[1]);
            p.place(p.pos);
        }
    }
}

static std::array<Float3,4> particleCorners(const Quat& q) { return {q.rotate({1,-1,0}),q.rotate({1,1,0}),q.rotate({-1,1,0}),q.rotate({-1,-1,0})}; }

ParticleEngine::Layers ParticleEngine::extract(const Camera& cam,float partial) {
    Layers out;
    for (std::size_t i=0;i<out.size();++i) out[i].reserve(impl->lastBytes[i]);
    impl->lit.fill({});
    impl->facing=particleCorners(cam.rotation);
    Quat flat=cam.rotation;
    flat.x=flat.z=0;
    impl->upright=particleCorners(flat);
    for (auto& p:impl->groups[Impl::Quads]) {
        const auto delta=particleDelta(p.pos,cam.position);
        const float x=float(delta[0]),y=float(delta[1]),z=float(delta[2]);
        if (cb.visible ? cb.visible(p.pos) : (std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && cam.sees(x,y,z,x,y,z)))
            impl->render(p,cam,partial,out);
    }
    for (const auto& p:impl->groups[Impl::Pickup]) {
        const float a=(float(p.age)+partial)/3;
        Double3 offset{};
        for (int i=0;i<3;++i) {
            const double x=mth::lerp(double(partial),p.oldTarget[i],p.target[i]);
            offset[i]=mth::lerp(double(a*a),p.start[i],x)-cam.position[i];
        }
        if (p.pickup) p.pickup(offset);
        else if (cb.pickupModel) cb.pickupModel(p.id,offset);
    }
    if (cb.guardian) for (const auto& p:impl->groups[Impl::Guardian]) {
        const float a=(float(p.age)+partial)/float(p.life);
        const auto alpha=unsigned((.05f+.5f*mth::sin(a*kPi))*255);
        auto m=Mat4::rotation(cam.rotation);
        m.rotateX((60-150*a)*kDegToRad).scale(.42553192f,-.42553192f,-.42553192f).translate(0,-.56f,3.5f);
        cb.guardian(m,(alpha<<24)|0xffffff);
    }
    for (std::size_t i=0;i<out.size();++i) impl->lastBytes[i]=out[i].size()+out[i].size()/8;
    return out;
}

void ParticleEngine::Impl::render(P& p,const Camera& cam,float partial,Layers& out) {
    const Look look=p.look;
    if (look==Look::Shriek && p.delay>0) return;
    if (p.twinkle && p.age>=p.life/3 && ((p.age+p.life)/3)%2) return;
    const float age=float(p.age)+partial, a=age/float(p.life);
    float size=p.size;
    int light=p.full?15728880:lightAt(particleCell(p.pos));
    if (p.bright) light=(light&0xff0000)|240;
    if (p.ramp) size*=particleUnit(a*32);
    if (p.flame) size*=1-a*a*.5f;
    if (look==Look::Flash) {
        p.alpha=.6f-(age-1)*.25f*.5f;
        size=7.1f*mth::sin((age-1)*.25f*kPi);
    } else if (look==Look::DustTransition) {
        for (int i=0;i<3;++i) p.color[i]=mth::lerp(age/(float(p.life)+1),p.from[i],p.to[i]);
    } else if (look==Look::Shriek) {
        p.alpha=1-particleUnit(a);
        size*=particleUnit(a*.75f);
    } else if (look==Look::VaultConnection) p.alpha=mth::clampedLerp((a-.25f)/.75f,0,.6f);
    else if (look==Look::Portal) size*=1-(1-a)*(1-a);
    else if (look==Look::ReversePortal) size*=1-age/(float(p.life)*1.5f);
    if (p.glow || look==Look::Portal || look==Look::ReversePortal || look==Look::Nearing) {
        float b=float(p.age)/float(p.life);
        b*=b; b*=b;
        light=(light&0xff0000)|std::min(240,(light&255)+int(particleUnit(p.glow?a:b)*240));
    }
    natureRender(p,partial,size,light);
    const Sprite* sprite=p.sprite;
    if (!sprite && p.def && p.frame>=0 && p.frame<int(p.def->frames.size())) sprite=p.def->frames[p.frame];
    if (!sprite) return;
    const int layer=p.bySprite?((sprite->atlas=="minecraft:blocks"?Terrain:sprite->atlas=="minecraft:items"?Items:Opaque)
        +int(sprite->transparency.translucent)):int(p.translucent);
    auto& data=out[layer];
    const auto channel=[](float c) { return std::uint32_t(mth::floor(c*255))&255; };
    const auto color=(channel(p.alpha)<<24)|(channel(p.color[0])<<16)|(channel(p.color[1])<<8)|channel(p.color[2]);
    Float3 pos;
    for (int i=0;i<3;++i) pos[i]=float(mth::lerp(double(partial),p.prev[i],p.pos[i])-cam.position[i]);
    const float u0=p.u0==0?sprite->u0:sprite->u(p.u0), u1=p.u1==1?sprite->u1:sprite->u(p.u1);
    const float v0=p.v0==0?sprite->v0:sprite->v(p.v0), v1=p.v1==1?sprite->v1:sprite->v(p.v1);
    auto put=[&](const Corners& turned) {
        struct Vertex { float at[3],uv[2]; std::uint32_t rgba; int light; } four[4];
        static_assert(sizeof(Vertex)==28);
        const float us[]={u1,u1,u0,u0}, vs[]={v1,v0,v0,v1};
        for (std::size_t c=0;c<4;++c) {
            Vertex& o=four[c];
            // 도착 틱의 진동은 위치와 방향이 모두 NaN 이다. 회전의 NaN 을 보존한다.
            for (std::size_t i=0;i<3;++i) o.at[i]=std::isnan(p.rot)?p.rot:turned[c][i]*size+pos[i];
            o.uv[0]=us[c],o.uv[1]=vs[c];
            o.rgba=(color&0xff00ff00u)|(color>>16&255)|(color&255)<<16;
            o.light=light;
        }
        const auto* bytes=reinterpret_cast<const std::uint8_t*>(four);
        data.insert(data.end(),bytes,bytes+sizeof four);
    };
    auto quad=[&](const Quat& q) { put(particleCorners(q)); };
    if (look==Look::Shriek) {
        quad(Quat::axis(1,0,0,-1.0472f));
        quad(Quat::yxz(-kPi,1.0472f,0));
    } else if (look==Look::Vibration) {
        if (std::isnan(p.rot)) { quad({}); quad({}); return; }
        const float sway=mth::sin((age-kPi*2)*.05f)*2;
        const float y=mth::lerp(partial,p.rotO,p.rot), x=mth::lerp(partial,p.pitchO,p.pitch)+kPi/2;
        const auto turn=Quat::axis(0,1,0,sway);
        quad(Quat::yxz(y,-x,0)*turn);
        quad(Quat::yxz(-kPi+y,x,0)*turn);
    } else if (p.roll==0) put(p.upright?upright:facing);
    else {
        Quat q=cam.rotation;
        if (p.upright) q.x=q.z=0;
        quad(q*Quat::axis(0,0,1,mth::lerp(partial,p.oldRoll,p.roll)));
    }
}
#endif
