#include "entity_motion.h"
#include "world.h"

#include <algorithm>
#include <cmath>

namespace mc {

void tickGuardian(Entity&, const Entities&);

void MotionContext::bind(const World& world, const Blocks& table) {
    blocks = &table;
    block = [&world](int x,int y,int z) { return world.block(x,y,z); };
    loaded = [&world](int x,int z) { return world.loaded(x >> 4,z >> 4); };
    fastLava = world.dimension().name == "minecraft:the_nether";
}

namespace motion {
namespace {

double length2(const Double3& v) { return v[0]*v[0]+v[1]*v[1]+v[2]*v[2]; }
double horizontal2(const Double3& v) { return v[0]*v[0]+v[2]*v[2]; }
Double3 difference(const Double3& a, const Double3& b) { return {a[0]-b[0],a[1]-b[1],a[2]-b[2]}; }
void scale(Double3& v, double x, double y, double z) { v[0] *= x, v[1] *= y, v[2] *= z; }
void scale(Double3& v, double a) { scale(v,a,a,a); }
void gravityStep(Double3& v, double g) {
    // Vec3.add의 나머지 두 성분도 충돌 뒤 -0을 +0으로 바꾼다.
    if (g!=0) v[0]+=0.0, v[1]-=g, v[2]+=0.0;
}
constexpr double epsilon = 1e-7;
Box bounds(const Entity& e, const Double3& p) {
    const auto d = size(e);
    const double r = d.width / 2.0;
    return {{p[0]-r,p[1],p[2]-r},{p[0]+r,p[1]+d.height,p[2]+r}};
}

std::vector<Box> obstacles(Box range, const Double3& travel, const MotionContext& c, const Entity& e, std::vector<Int3>* cells = nullptr) {
    std::vector<Box> result;
    if (!c.blocks) return result;
    int lo[3], hi[3];
    for (std::size_t i = 0; i < 3; ++i) {
        if (travel[i] < 0) range.min[i] += travel[i]; else range.max[i] += travel[i];
        lo[i] = mth::floor(range.min[i] - epsilon)-1;
        hi[i] = mth::floor(range.max[i] + epsilon)+1;
    }
    for (int z=lo[2];z<=hi[2];++z) for (int y=lo[1];y<=hi[1];++y) for (int x=lo[0];x<=hi[0];++x) {
        const int edges = int(x==lo[0] || x==hi[0])+int(y==lo[1] || y==hi[1])+int(z==lo[2] || z==hi[2]);
        if (edges>1) continue;
        const auto& f = (*c.blocks)[c.block(x,y,z)];
        if (edges && !f.is(BlockFacts::LargeCollision)) continue;
        const std::size_t before = result.size();
        // 스트라이더는 맨 위 용암 원천의 반 칸 높이에만 발을 디딘다.
        if (f.fluid==Fluid::Lava && f.is(BlockFacts::FluidSource) && entityType(e.type).name=="minecraft:strider" &&
            e.pos[1]>y+0.5-1e-5f && range.min[1]<y+0.5 && range.max[1]>y && (*c.blocks)[c.block(x,y+1,z)].fluid!=Fluid::Lava)
            result.push_back({{double(x),double(y),double(z)},{x+1.0,y+0.5,z+1.0}});
        const Int3 cell = {x,y,z};
        const auto offset = shapeOffset(f,cell);
        for (auto b : c.blocks->shape(f.collision)) {
            bool hit = true;
            // 꽉 찬 블록이 아니면 1e-7 보다 얇게 겹친 것은 닿지 않은 것이다 (BlockCollisions 의 joinIsNotEmpty)
            const double slack = f.is(BlockFacts::FullCollision) ? 0 : epsilon;
            for (int i=0;i<3;++i) {
                b.min[i]+=offset[i]+cell[i], b.max[i]+=offset[i]+cell[i];
                if (range.min[i]>=b.max[i]-slack || range.max[i]<=b.min[i]+slack) hit=false;
            }
            if (hit) result.push_back(b);
        }
        if (cells && result.size() > before) cells->push_back(cell);
    }
    return result;
}

// 축을 옮길 때마다 다음 축의 겹침 범위가 바뀐다.
Double3 resolve(Box box, Double3 d, const std::vector<Box>& shapes) {
    if (shapes.empty()) return d;
    const std::size_t first = std::abs(d[0]) < std::abs(d[2]) ? 2 : 0;
    for (const auto axis : {std::size_t(1),first,2-first}) {
        double& t = d[axis];
        if (!t) continue;
        for (const auto& b : shapes) {
            if (std::abs(t)<epsilon) { t=0; break; }
            auto overlap = [&](std::size_t i) {
                return box.max[i]-epsilon>=b.min[i] && box.min[i]+epsilon<b.max[i];
            };
            if (!overlap((axis+1)%3) || !overlap((axis+2)%3)) continue;
            if (t>0 && box.max[axis]-epsilon<b.min[axis]) {
                const double gap = b.min[axis]-box.max[axis];
                if (gap>=-epsilon) t=std::min(t,gap);
            } else if (t<0 && box.min[axis]+epsilon>=b.max[axis]) {
                const double gap = b.max[axis]-box.min[axis];
                if (gap<=epsilon) t=std::max(t,gap);
            }
        }
        box.min[axis]+=t, box.max[axis]+=t;
    }
    return d;
}

Double3 collide(const Entity& e, const MotionContext& c, const Double3& d, double step) {
    if (!c.blocks || length2(d)==0) return d;
    const Box box = bounds(e,e.pos);
    const Double3 out = resolve(box,d,obstacles(box,d,c,e));
    const bool landed = d[1]<0 && d[1]!=out[1];
    if (step<=0 || (!landed && !e.onGround) || (d[0]==out[0] && d[2]==out[2])) return out;
    Box ground = box;
    if (landed) ground.min[1]+=out[1], ground.max[1]+=out[1];
    Box test = ground;
    if (!landed) test.min[1]-=1e-5f;
    const auto shapes = obstacles(test,{d[0],step,d[2]},c,e);
    std::vector<float> levels;
    for (auto& b : shapes) for (double y : {b.min[1], b.max[1]}) {
        const float up = float(y-ground.min[1]);
        if (up>=0 && up<=step && up!=float(out[1])) levels.push_back(up);
    }
    std::sort(levels.begin(),levels.end());
    for (float up : levels) {
        auto attempt = resolve(ground,{d[0],up,d[2]},shapes);
        if (horizontal2(attempt)>horizontal2(out)) {
            attempt[1]-=box.min[1]-ground.min[1];
            return attempt;
        }
    }
    return out;
}

void predict(Entity& e, const MotionContext& c, const Double3& delta) {
    auto& g = e.glide;
    if (!g.active()) return;
    Double3 next = g.target.pos;
    for (std::size_t i=0;i<3;i++) next[i]+=delta[i], g.previous.pos[i]+=delta[i];
    if (!noCollision(e,c,next)) return;
    g.target.pos=next;
    if (g.kind == Glide::Stepped) {
        for (std::size_t i=0;i<3;i++) {
            g.last.pos[i]+=delta[i];
            for (auto& s : g.path) s.pos[i]+=delta[i];
        }
    }
}

void item(Entity& e,const MotionContext& c) {
    static const int itemField = entityField("ItemEntity.DATA_ITEM");
    const auto* stack = e.get<ItemStack>(itemField);
    if (!stack || stack->empty()) { e.removed=true; return; }
    updateFluids(e,c);
    auto& v=e.motion;
    if (e.waterDepth>0.1f || e.lavaDepth>0.1f) {
        const double f = e.waterDepth>0.1f ? 0.99f : 0.95f;
        v[0]*=f, v[2]*=f;
        v[1]+=v[1]<0.06f ? 5e-4f : 0.0f;
    } else if (!noGravity(e)) gravityStep(v,0.04);
    if (!e.onGround || horizontal2(v)>1e-5f || (e.age+e.id)%4==0) {
        move(e,c,v);
        inside(e,c);
        float f=0.98f;
        if (e.onGround && c.blocks) f*=c.blocks->type(under(e,c,0.999999f)).friction;
        scale(v,f,0.98f,f);
        if (e.onGround && v[1]<0) v[1]*=-0.5;
    } else inside(e,c);
    updateFluids(e,c);
}

void orb(Entity& e,const MotionContext& c) {
    if (e.age==1) return;
    updateFluids(e,c);
    auto& v=e.motion;
    const double gravity=noGravity(e) ? 0.0 : 0.03;
    if (e.eyeInWater) {
        v[0]*=0.99f, v[2]*=0.99f;
        v[1]=std::min(v[1]+5e-4f,double(0.06f));
    } else if (noCollision(e,c,e.pos)) gravityStep(v,gravity);
    if (c.blocks && (*c.blocks)[under(e,c,0)].fluid==Fluid::Lava) {
#if MC >= 260400
        auto& r=e.hookRandom;
        syncRandom(r,e,c);
#else
        auto& r=e.random;
#endif
        auto kick = [&] { const float first=r.nextFloat(); return (first-r.nextFloat())*0.2f; };
        v={kick(),0.2f,kick()};
    }
    const Entity* target=c.entities.find(e.following);
    if (!target || c.entities.spectates(*target) || length2(difference(target->pos,e.pos))>64) {
        target=nullptr;
        double best=64;
        c.entities.eachActor([&](const Entity& p) {
            if (entityType(p.type).name!="minecraft:player") return;
            const double d=length2(difference(p.pos,e.pos));
            if (d<best && !c.entities.spectates(p)) best=d,target=&p;
        });
        static const int health = entityField("LivingEntity.DATA_HEALTH_ID");
        if (target && value<float>(*target,health,1)<=0) target=nullptr;
        e.following=target ? target->id : Entity::kNobody;
    }
    if (target) {
        auto to=difference(target->pos,e.pos);
        to[1]=target->pos[1]+size(*target).eyeHeight/2.0-e.pos[1];
        const double len=std::sqrt(length2(to)), power=1-len/8;
        if (len>=1e-5f) for (std::size_t i=0;i<3;i++) v[i]+=to[i]/len*(power*power*0.1);
    }
    const double falling=v[1];
    move(e,c,v);
    inside(e,c);
    float f=0.98f;
    if (e.onGround && c.blocks) f*=c.blocks->type(under(e,c,0.999999f)).friction;
    scale(v,f);
    if (e.onGround && falling < -gravity) v[1]=-falling*0.4;
    if (e.age>6000) e.removed=true;
}

void livingStep(Entity& e,const MotionContext& c,const std::string& name) {
    // commonTick의 보간이 끝난 방향을 몸에 옮긴 뒤 이전 몸 방향을 저장한다.
    if (name=="minecraft:endermite" || name=="minecraft:silverfish") e.bodyYRot=e.yRot;
    e.oldBodyYRot=e.bodyYRot;
    if (name=="minecraft:strider") striderCold(e,c);
    updateFluids(e,c);
    if (name=="minecraft:guardian" || name=="minecraft:elder_guardian") tickGuardian(e,c.entities);
    auto& g=e.glide;
    if (g.headSteps>0) {
        double d=std::fmod(double(g.head)-e.headYRot,360.0);
        if (d>=180) d-=360;
        if (d< -180) d+=360;
        e.headYRot=float(e.headYRot+(1.0/g.headSteps--)*d);
    }
    // 원격 플레이어는 aiStep 자체가 달라 속도 패킷도 나눠 적용한다.
    if (name=="minecraft:player") {
        if (e.motionSteps>0) {
            for (std::size_t i=0;i<3;i++) e.motion[i]+=(e.targetMotion[i]-e.motion[i])/e.motionSteps;
            --e.motionSteps;
        }
    } else {
        if (!g.active() && !controlled(e,c.entities)) scale(e.motion,0.98);
        for (double& v : e.motion) if (std::abs(v)<0.003) v=0;
        vehicle(e,c);
    }
    if (e.inWater && (name=="minecraft:squid" || name=="minecraft:glow_squid")) {
        e.bodyYRot+=(-float(atan2(e.motion[0],e.motion[2]))*(180/kPi)-e.bodyYRot)*.1f;
        e.yRot=e.bodyYRot;
    }
    turnBody(e,c);
    tickRiding(e);
    if (name=="minecraft:bat") {
        static const int flags=entityField("Bat.DATA_ID_FLAGS");
        if (value<int>(e,flags)&1) {
            e.motion={};
            e.pos[1]=std::floor(e.pos[1])+1-size(e).height;
        } else e.motion[1]*=.6;
    } else if (name=="minecraft:dolphin") {
        static const int flags=entityField("Mob.DATA_MOB_FLAGS_ID");
        e.random.nextInt(1000);
        if (!(value<int>(e,flags)&1) && !e.inWater && e.onGround) {
            e.motion[0]+=(e.random.nextFloat()*2-1)*.2f;
            e.motion[1]+=.5;
            e.motion[2]+=(e.random.nextFloat()*2-1)*.2f;
            e.yRot=e.random.nextFloat()*360;
            e.onGround=false;
        } else if (e.inWater && length2(e.motion)>.03) e.random.nextFloat();
    } else if (name=="minecraft:panda") {
        static const int flags=entityField("Panda.DATA_ID_FLAGS"), gene=entityField("Panda.MAIN_GENE_ID"), eat=entityField("Panda.EAT_COUNTER");
        if ((value<int>(e,flags)&8) && (value<int>(e,gene)!=2 || value<int>(e,eat))) e.xRot=0;
    }
}
}  // namespace

// Entity.getOnPos. 받치는 블록은 내가 모는 것만 안다
int under(const Entity& e, const MotionContext& c, float offset) {
    const int y=mth::floor(e.pos[1]-offset);
    if (!e.support) return c.block(mth::floor(e.pos[0]),y,mth::floor(e.pos[2]));
    const auto& s=*e.support;
    const std::string_view name=c.blocks ? std::string_view(c.blocks->type(c.block(s[0],s[1],s[2])).name) : "";
    const auto ends=[&](std::string_view tail) { return name.size()>tail.size() && name.substr(name.size()-tail.size())==tail; };
    const bool itself=ends("_wall") || ends("_fence_gate") || (offset<=0.5 && ends("_fence"));
    return c.block(s[0],itself ? s[1] : y,s[2]);
}

// Entity.checkSupportingBlock
void checkSupport(Entity& e, const MotionContext& c, const Double3* moved) {
    const auto find=[&](double dx,double dz) {
        Box area=bounds(e,e.pos);
        area.max[1]=area.min[1], area.min[1]-=1e-6;
        area.min[0]-=dx, area.max[0]-=dx, area.min[2]-=dz, area.max[2]-=dz;
        std::vector<Int3> cells;
        obstacles(area,{},c,e,&cells);
        std::optional<Int3> best;
        double nearest=0;
        for (const auto& p : cells) {
            const double d=length2({p[0]+0.5-e.pos[0],p[1]+0.5-e.pos[1],p[2]+0.5-e.pos[2]});
            if (!best || d<nearest || (d==nearest && std::array{(*best)[1],(*best)[2],(*best)[0]}<std::array{p[1],p[2],p[0]})) best=p,nearest=d;
        }
        return best;
    };
    if (!e.onGround) { e.support.reset(); e.groundless=false; return; }
    auto found=find(0,0);
    if (found || e.groundless) e.support=found;
    else if (moved) e.support=found=find((*moved)[0],(*moved)[2]);
    e.groundless=!found;
}

// Entity.applyEffectsFromBlocks: from 에서 지금 자리까지 축마다 지나온 칸을 본다. wanted 는 막히기 전의 움직임
void inside(Entity& e, const MotionContext& c, Double3 from, const Double3& wanted) {
    if (!c.blocks) return;
    if (e.onGround && std::abs(e.motion[1]) < 0.1 && c.blocks->type(under(e,c,0.2f)).name=="minecraft:slime_block") {
        const double drag=0.4+std::abs(e.motion[1])*0.2;
        scale(e.motion,drag,1,drag);
    }
    const bool living=isMob(e), boat=e.boatStatus>=0;
    std::vector<Int3> seen;
    const auto touch=[&](int x,int y,int z,bool precise) {
        const int id=c.block(x,y,z);
        if (!id) return;
        const auto& type=c.blocks->type(id);
        if (type.name=="minecraft:cobweb") e.stuck={0.25,0.05f,0.25};
        else if (type.name=="minecraft:sweet_berry_bush") {
            if (living) e.stuck={0.8f,0.75,0.8f};
        } else if (type.name=="minecraft:powder_snow") {
            if (!living || c.block(mth::floor(e.pos[0]),mth::floor(e.pos[1]),mth::floor(e.pos[2]))==id) e.stuck={0.9f,1.5,0.9f};
        } else if (type.name=="minecraft:bubble_column" && precise) {
            const auto& above=(*c.blocks)[c.block(x,y+1,z)];
            const bool open=above.fluid==Fluid::None && c.blocks->shape(above.collision).empty();
            if (boat && (open || !controlled(e,c.entities))) return;  // 물기둥 위의 배는 서버가 흔든다
            double& speed=e.motion[1];
            if (id==type.defaultState) speed=std::max(open ? -0.9 : -0.3,speed-0.03);
            else speed=std::min(open ? 1.8 : 0.7,speed+(open ? 0.1 : 0.06));
        } else if (type.name=="minecraft:honey_block" && !e.onGround && e.pos[1]<=y+0.9375-epsilon) {
            const double vy=e.motion[1]/0.98f+0.08;
            const double dist=std::max(std::abs(e.pos[0]-x-0.5),std::abs(e.pos[2]-z-0.5));
            if (vy< -0.08 && dist+epsilon>0.4375+size(e).width/2.0) {
                if (vy< -0.13) scale(e.motion,-0.05/vy,1,-0.05/vy);
                e.motion[1]=(-0.05-0.08)*0.98f;
            }
        }
    };
    const auto scan=[&](const Double3& a,const Double3& b) {
        constexpr double inset=1e-5f;
        Box target=bounds(e,b), path;
        for (std::size_t i=0;i<3;i++) target.min[i]+=inset, target.max[i]-=inset;
        path=target;
        for (std::size_t i=0;i<3;i++) (b[i]<a[i] ? path.max : path.min)[i]-=b[i]-a[i];
        const Double3 way=difference(b,a);
        const bool far=length2(way)>(1-inset)*(1-inset), still=length2(way)<1e-5f*1e-5f;
        // 보는 차례 (BlockGetter.forEachBlockIntersectedBetween): 멈춰 있으면 z, y, x, 아니면 y 부터 가는 쪽으로
        const std::size_t second=std::abs(way[0])<std::abs(way[2]) ? 2 : 0;
        const std::array<std::size_t,3> order=still ? std::array<std::size_t,3>{2,1,0} : std::array<std::size_t,3>{1,second,2-second};
        int lo[3], count[3];
        for (std::size_t i=0;i<3;i++) lo[i]=mth::floor(path.min[i]), count[i]=mth::floor(path.max[i])-lo[i]+1;
        for (int p=0;p<count[order[0]];++p)
            for (int q=0;q<count[order[1]];++q)
                for (int s=0;s<count[order[2]];++s) {
                    Int3 cell;
                    const int nth[3]={p,q,s};
                    for (std::size_t i=0;i<3;i++) {
                        const auto axis=order[i];
                        cell[axis]=lo[axis]+(!still && way[axis]<0 ? count[axis]-1-nth[i] : nth[i]);
                    }
                    if (std::find(seen.begin(),seen.end(),cell)!=seen.end()) continue;
                    double enter=0, leave=1;  // 비스듬히 갈 때는 지나간 자리의 모서리 칸을 뺀다
                    for (std::size_t i=0;i<3;i++) if (const double t=way[i]; t!=0) {
                        const double one=(cell[i]-(target.max[i]-t))/t, two=(cell[i]+1.0-(target.min[i]-t))/t;
                        enter=std::max(enter,std::min(one,two)), leave=std::min(leave,std::max(one,two));
                    }
                    if (enter>leave) continue;
                    if (length2(way)>0) seen.push_back(cell);
                    bool precise=far;
                    if (!far) {
                        precise=true;
                        for (std::size_t i=0;i<3;i++) precise&=target.max[i]>cell[i] && target.min[i]<cell[i]+1.0;
                    }
                    touch(cell[0],cell[1],cell[2],precise);
                }
    };
    const Double3 to=e.pos;
    if (from==to || wanted==Double3{}) return scan(from,to);
    const std::size_t first=std::abs(wanted[0])<std::abs(wanted[2]) ? 2 : 0;
    for (const auto axis : {std::size_t(1),first,2-first}) {
        if (to[axis]==from[axis]) continue;
        Double3 next=from;
        next[axis]=to[axis];
        scan(from,next);
        from=next;
    }
}

bool noGravity(const Entity& e) {
    static const int field = entityField("Entity.DATA_NO_GRAVITY");
    return value<bool>(e,field);
}

bool noCollision(const Entity& e,const MotionContext& c,const Double3& p) {
    return obstacles(bounds(e,p),{},c,e).empty();
}

bool isFree(const Entity& e,const MotionContext& c,const Double3& p) {
    if (!noCollision(e,c,p)) return false;
    const Box b=bounds(e,p);
    if (!c.blocks) return true;
    for (int x=mth::floor(b.min[0]);x<=mth::floor(b.max[0]);++x)
        for (int y=mth::floor(b.min[1]);y<=mth::floor(b.max[1]);++y)
            for (int z=mth::floor(b.min[2]);z<=mth::floor(b.max[2]);++z)
                if ((*c.blocks)[c.block(x,y,z)].fluid!=Fluid::None) return false;
    return true;
}

void move(Entity& e,const MotionContext& c,Double3 d,double stepHeight) {
    if (length2(e.stuck)>epsilon) {
        for (std::size_t i=0;i<3;i++) d[i]*=e.stuck[i];
        e.stuck=e.motion={};
    }
    const auto m=collide(e,c,d,stepHeight);
    if (length2(m)>epsilon || length2(d)-length2(m)<epsilon) {
        for (std::size_t i=0;i<3;i++) e.pos[i]+=m[i];
        if (!controlled(e,c.entities)) predict(e,c,m);
    }
    const bool x=std::abs(d[0]-m[0])>=1e-5f, z=std::abs(d[2]-m[2])>=1e-5f;
    e.horizontalCollision=x||z;
    const bool steered=controlled(e,c.entities);
    if (d[1]!=0 || steered) {
        e.verticalCollision=d[1]!=m[1];
        e.onGround=e.verticalCollision && d[1]<0;
    }
    auto& v=e.motion;
    const auto& name=entityType(e.type).name;
    const bool living=isMob(e), ghast=name=="minecraft:happy_ghast";
    if (steered) {
        checkSupport(e,c,&m);
        // LivingEntity.checkFallDamage: 움직인 뒤 물에 들어갔는지 다시 본다 (26.4 부터는 보지 않는다)
        if constexpr (MC < 260400) if (living && !ghast && !e.inWater && !(e.inLava && name=="minecraft:strider")) updateFluids(e,c);
    } else e.support.reset();
    if ((d[1]!=0 && e.verticalCollision) || e.horizontalCollision) {
        double bounce=e.attribute("minecraft:bounciness",0);
        if (x) v[0]=-v[0]*bounce;
        if (z) v[2]=-v[2]*bounce;
        if (e.verticalCollision) {
            const double gravity = noGravity(e) ? 0 : e.attribute("minecraft:gravity",living ? 0.08 : name=="minecraft:experience_orb" ? 0.03 : 0.04);
            if (e.onGround) {
                const float b=c.blocks ? c.blocks->type(under(e,c,0.2f)).bounceRestitution : 0;
                bounce=-v[1]>gravity ? std::max(bounce,double(living ? b : b*0.8f)) : 0;
            }
            const double fraction=bounce>0 ? m[1]/v[1] : 0;
            const float drag=e.boatStatus>=0 ? 1.0f : ghast ? 0.91f : 0.98f;  // getAirDrag
            v[1]=(fraction*gravity-v[1])*mth::lerp(fraction,1.0,double(drag))*bounce;
        }
    }
    if (c.blocks) {
        const auto& b=c.blocks->type(under(e,c,0));
        float speed=b.speedFactor;
        if (speed==1 && b.name!="minecraft:water" && b.name!="minecraft:bubble_column")
            speed=c.blocks->type(under(e,c,name=="minecraft:item" || name=="minecraft:experience_orb" ? 0.999999f : 0.500001f)).speedFactor;
        if (living) speed=mth::lerp(float(e.attribute("minecraft:movement_efficiency",0)),speed,1.0f);
        v[0]*=speed, v[2]*=speed;
    }
}
}  // namespace motion

void simulate(Entity& e,const MotionContext& c) {
    if (e.local || e.removed) return;
    const auto& n=entityType(e.type).name;
    if (motion::isMob(e) || n=="minecraft:player" || n=="minecraft:armor_stand" || n=="minecraft:mannequin")
        motion::livingStep(e,c,n);
    else if (n=="minecraft:item") motion::item(e,c);
    else if (n=="minecraft:experience_orb") motion::orb(e,c);
    else if (n=="minecraft:end_crystal") ++e.crystalTime;
    else if (n=="minecraft:tnt" || n=="minecraft:falling_block") {
        if (n=="minecraft:falling_block" && !e.spawnData) { e.removed=true; return; }
        if (!motion::noGravity(e)) motion::gravityStep(e.motion,0.04);
        motion::move(e,c,e.motion);
        motion::inside(e,c);
        motion::scale(e.motion,0.98f);
        if (n=="minecraft:tnt") {
            if (e.onGround) motion::scale(e.motion,0.7,-0.5,0.7);
            static const int fuse=entityField("PrimedTnt.DATA_FUSE_ID");
            const int ticks=motion::value<int>(e,fuse)-1;
            e.data[std::size_t(fuse)]=ticks;
            if (ticks<=0) e.removed=true;
            else motion::updateFluids(e,c);
        }
    } else if (!motion::vehicle(e,c)) motion::projectile(e,c);
}
}  // namespace mc
