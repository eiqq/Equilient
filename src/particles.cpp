#include "particles.h"
#include "addons/addon_api.h"
#include "block_models.h"
#include "entity_packets.h"
#include "item_models.h"
#include "vertices.h"
#include "world.h"
#include "rows.h"

#include <algorithm>
#include <deque>
#include <limits>
#include <sstream>

namespace mc {
namespace {
Particle particleOption(std::string path) {
    Particle o;
    o.type = fullId(path);
    return o;
}
Int3 particleCell(Double3 v) {
    auto cell = [](double a) { return std::isnan(a) ? 0 : mth::floor(std::clamp(a,-2147483648.,2147483647.)); };
    return {cell(v[0]),cell(v[1]),cell(v[2])};
}
double particleLength2(Double3 v) { return v[0]*v[0]+v[1]*v[1]+v[2]*v[2]; }
Double3 particleDelta(Double3 a, Double3 b) {
    for (int i=0; i<3; ++i) a[i] -= b[i];
    return a;
}
Float3 particleRgb(int c) { return {float(c>>16&255)/255, float(c>>8&255)/255, float(c&255)/255}; }
float particleUnit(float x) { return std::clamp(x,0.f,1.f); }
float particleDiff(LegacyRandom& r) { const float a=r.nextFloat(); return a-r.nextFloat(); }
double particleDiffD(LegacyRandom& r) { const double a=r.nextDouble(); return a-r.nextDouble(); }

// 낙엽과 폭죽은 double 로 누적한다. JVM 처럼 π/32 의 배수와 잔여각으로 나누어
// 큰 항과 작은 항의 합에서 반올림되어 사라지는 부분을 마지막에 한 번만 더한다.
struct ParticleNumber {
    double hi,lo;
    ParticleNumber plus(double x) const {
        const double sum=hi+x, d=sum-hi;
        return {sum,lo+((hi-(sum-d))+(x-d))};
    }
    double value() const { return hi+lo; }
};
ParticleNumber particleResidual(int n,double a) {
    const double h=a-n*(1.57079632673412561417/16), l=n*(6.07710050650619224932e-11/16);
    const double x=h-l;
    return {x,((h-x)-l)-n*(2.02226624879595063154e-21/16)};
}
ParticleNumber particleTableValue(int index) {
    const int i=index>32?index-32:index, k=std::min(i,32-i);
    const bool sine=k<=8;
    const auto angle=particleResidual(sine?-k:k-16,0);
    const double x=angle.hi, dx=angle.lo, x2=-x*x, tail=std::fma(-x,x,-x2)-2*x*dx;
    double a=sine?x:1, error=sine?dx:0;
    ParticleNumber sum{a,error};
    for (int n=sine?3:2;n<=21;n+=2) {
        const double divisor=n*(n-1), product=a*x2, factor=product/divisor;
        error=(std::fma(-factor,divisor,product)+std::fma(a,x2,-product)+a*tail+error*x2)/divisor;
        a=factor;
        sum=sum.plus(a);
        sum.lo+=error;
    }
    const double high=sum.value(),low=(sum.hi-high)+sum.lo;
    return index>32?ParticleNumber{-high,-low}:ParticleNumber{high,low};
}
std::array<double,2> particleSinCos(double angle) {
    static const auto table=[] {
        std::array<ParticleNumber,64> t{};
        for (int i=0;i<64;++i) t[i]=particleTableValue(i);
        return t;
    }();
    const int q=int(std::nearbyint(angle*(32./3.141592653589793)));
    const auto r=particleResidual(q,angle);
    const double x=r.hi,z=x*x;
    const double sinTail=x*z*(-1./6+z*(1./120+z*(-1./5040+z/362880)));
    const double cosTail=z*(-.5+z*(1./24+z*(-1./720+z/40320)));
    const auto eval=[&](int i) {
        const auto s=table[i&63], c=table[(i+16)&63];
        const double head=std::copysign(std::nearbyint(std::abs(c.hi)*2)*.5,c.hi);
        const auto sum=s.plus(head*x).plus(((c.hi-head)+c.lo)*x);
        return sum.hi+(sum.lo+(s.hi*cosTail+c.hi*sinTail+(c.hi-s.hi*x)*r.lo));
    };
    return {eval(q),eval(q+16)};
}

// 진동 방향도 Mth 의 역제곱근 근사 뒤에 1/256 단위로 반올림한다.
float particleAngle(double y, double x) {
    const double d=x*x+y*y;
    if (!std::isfinite(d)) return std::fabs(std::numeric_limits<float>::quiet_NaN());
    const bool ny=y<0,nx=x<0;
    x=std::abs(x); y=std::abs(y);
    const bool steep=y>x;
    if (steep) std::swap(x,y);
    std::uint64_t bits;
    std::memcpy(&bits,&d,8);
    bits=6910469410427058090ull-(bits>>1);
    double inv;
    std::memcpy(&inv,&bits,8);
    inv*=1.5-0.5*d*inv*inv;
    x*=inv; y*=inv;
    const double s=std::nearbyint(y*256)/256, a=std::asin(s), u=y*std::cos(a)-x*s;
    double t=a+(6+u*u)*u*(1./6);
    constexpr double pi=3.141592653589793;
    if (steep) t=pi/2-t;
    if (nx) t=pi-t;
    return float(ny?-t:t);
}
}  // namespace

struct ParticleEngine::Impl {
    struct Definition {
        std::string provider;
        bool force=false, textured=false;
        std::vector<const Sprite*> frames;
    };
    enum Group { Quads, Pickup, Guardian, Hidden, Groups };
    // 그릴 때 따로 다루는 종류. 프레임마다 입자마다 이름을 견주지 않게 만들 때 한 번 정한다
    enum class Look : std::uint8_t { Plain, Shriek, Flash, DustTransition, VaultConnection, Portal, ReversePortal, Nearing, Vibration, Marker, Lava, Tear, Firefly, Puff };
    static Look lookOf(const std::string& type) {
        static const std::unordered_map<std::string_view,Look> known{{"shriek",Look::Shriek},{"flash",Look::Flash},{"dust_color_transition",Look::DustTransition},{"vault_connection",Look::VaultConnection},
            {"portal",Look::Portal},{"reverse_portal",Look::ReversePortal},{"enchant",Look::Nearing},{"nautilus",Look::Nearing},{"vibration",Look::Vibration},{"block_marker",Look::Marker},{"lava",Look::Lava},
            {"firefly",Look::Firefly},{"falling_dust",Look::Puff},{"noxious_gas",Look::Puff},{"geyser_base",Look::Puff},{"geyser_poof",Look::Puff}};
        if (const auto it=known.find(type); it!=known.end()) return it->second;
#if MC >= 260400  // 떨어지는 용암 방울도 스스로 빛난다 (DripParticle.isGlowing)
        if (type.find("_lava")!=std::string::npos) return Look::Tear;
#endif
        return type.find("obsidian_tear")!=std::string::npos ? Look::Tear : Look::Plain;
    }
    struct P : Snapshot {
        Impl* e;
        std::string_view provider;
        const Definition* def=nullptr;
        const Sprite* sprite=nullptr;
        Double3 start{},target{},oldTarget{};
        Float3 from{},to{};
        Box bb;
        Int3 source{};
        float width=.6f,height=1.8f,originalAlpha=1,rot=0,rotO=0,pitch=0,pitchO=0,yOffset=0;
        float spin=0,spinAccel=0,minSize=0,maxSize=0,propulsion=0;
        float u0=0,u1=1,v0=0,v1=1;
        int delay=0,block=0,id=-1,dest=-1;
        bool stopped=false,speedUp=false,animated=false,translucent=false,bySprite=false,noRender=false,directMove=false,debris=false;
        bool full=false,bright=false,ramp=false,glow=false,simple=false,fade=false,trail=false,twinkle=false,hit=false;
        bool flame=false,upright=false;  // FlameParticle, TrialSpawnerDetectionParticle
        Look look=Look::Plain;
        Group group=Quads;
        std::vector<Firework> fireworks;
        DrawPickup pickup;

        P(Impl& impl, const std::string& name, Double3 at) : e(&impl),start(at),source(particleCell(at)) {
            type=name;
            pos=prev=at;
            const auto it=impl.defs.find(type);
            if (it!=impl.defs.end()) {
                def=&it->second;
                provider=def->provider;
                const auto family=provider.substr(0,provider.find('$'));
                flame=family=="FlameParticle", upright=family=="TrialSpawnerDetectionParticle";
            }
            look=lookOf(type);
        }
        void place(Double3 at) {
            pos=at;
            const float w=width*.5f;
            bb={{at[0]-w,at[1],at[2]-w},{at[0]+w,at[1]+height,at[2]+w}};
        }
        void resize(float w,float h) {
            if (width==w && height==h) return;
            width=w; height=h;
            for (int i:{0,2}) {
                bb.min[i]=(bb.min[i]+bb.max[i]-w)/2;
                bb.max[i]=bb.min[i]+w;
            }
            bb.max[1]=bb.min[1]+h;
        }
        void power(float f) { vel[0]*=f; vel[1]=(vel[1]-.1f)*f+.1f; vel[2]*=f; }
        void scale(float f) { size*=f; resize(.2f*f,.2f*f); }
        void rgb(int c) { color=particleRgb(c); }
        int frames() const { return def ? std::max(1,int(def->frames.size())) : 1; }
        void pick(LegacyRandom& r) { frame=r.nextInt(frames()); }
        void spriteAge(int a,int n) { if (!dead && n>0) frame=int(std::int64_t(a)*(frames()-1)/n); }
        void spriteAge() { spriteAge(age,life); }
        void init(const Double3* speed) {
            random.setSeed(e->cb.particleSeed ? e->cb.particleSeed() : e->nextSeed());
            width=height=.2f;
            prev=start=pos;
            place(pos);
            life=int(4.f/(random.nextFloat()*.9f+.1f));
            if (speed) {
                for (int i=0;i<3;++i) vel[i]=(*speed)[i]+(random.nextFloat()*2-1)*.4f;
                const float first=random.nextFloat();
                const double v=(first+random.nextFloat()+1)*.15f, len=std::sqrt(particleLength2(vel));
                for (double& x:vel) x=x/len*v*.4f;
                vel[1]+=.1f;
            }
            if (noRender) {
                group=Hidden;
                alpha=0; color={};
            } else size=.1f*(random.nextFloat()*.5f+.5f)*2;
        }
        void base() { init(nullptr); }
        void base(Double3 v) { init(&v); }
        void move(Double3 delta);
        void tickBase() {
            prev=pos;
            if (age++>=life) { dead=true; return; }
            vel[1]-=.04*gravity;
            move(vel);
            if (speedUp && pos[1]==prev[1]) vel[0]*=1.1,vel[2]*=1.1;
            for (double& x:vel) x*=friction;
            if (ground) vel[0]*=.7f,vel[2]*=.7f;
        }
        bool destination() {
            if (dest<0) return true;
            auto entity=e->cb.entity(dest);
            if (!entity) return false;
            target=entity->pos;
            target[1]+=group==Pickup ? entity->eyeHeight*.5 : yOffset;
            return true;
        }
        void faceTarget() {
            const auto d=particleDelta(pos,target);
            rotO=rot; pitchO=pitch;
            rot=particleAngle(d[0],d[2]);
            pitch=particleAngle(d[1],std::sqrt(d[0]*d[0]+d[2]*d[2]));
        }
    };
    struct Tracker { P p; Particle option; };
    ParticleEngine& owner;
    Callbacks& cb;
    LegacyRandom engineRandom{0},levelRandom{0},mathRandom{0},packetRandom{0},seeder{0};
    std::map<std::string,Definition,std::less<>> defs;
    std::map<int,std::string> levelEvents,entityEvents;
    std::map<std::string,std::string> animateClasses;
    std::vector<const std::string*> animateByBlock;  // 같은 것을 블록 번호로. 처음 쓸 때 채운다
    std::map<std::string,int> growth,dust;
    std::vector<Explosion> explosions;
    std::vector<std::array<double,2>> patterns[2];
    int black=0,spores=0,rainSoundTime=0;
    const Atlas* atlas=nullptr;
    std::vector<P> groups[Groups];
    bool used[Groups]{};  // 바닐라는 처음 쓸 때 묶음을 만들고, 비어도 둔다
    std::deque<P> pending;
    std::vector<Tracker> trackers;
    // 그리는 동안에는 월드가 바뀌지 않는다. 같은 칸의 빛은 한 번만 찾고, 카메라를 보는 네 꼭짓점은 한 번만 돌린다
    using Corners=std::array<Float3,4>;
    struct Lit { Int3 at{INT_MIN,INT_MIN,INT_MIN}; int light=0; };
    std::array<Lit,256> lit;
    Corners facing{},upright{};
    std::array<std::size_t,LayerCount> lastBytes{};
    int lightAt(Int3 at) {
        Lit& l=lit[(unsigned(at[0])*73856093u^unsigned(at[1])*19349663u^unsigned(at[2])*83492791u)>>7&255];
        if (l.at!=at) l={at,cb.light(at)};
        return l.light;
    }
    // 틱을 도는 동안에도 그렇다. 부딪힐 모양을 같은 자리의 입자끼리 나눠 쓴다
    struct Near { Int3 lo{},hi{}; unsigned tick=0; std::vector<Box> shapes; };
    mutable std::array<Near,64> nears;
    unsigned ticks=0;
    bool ticking=false;
    std::optional<Snapshot> removed;

    explicit Impl(ParticleEngine& parent) : owner(parent), cb(parent.cb) {}
    std::int64_t nextSeed() {
        const auto hi=std::uint64_t(seeder.nextInt())<<32;
        return std::int64_t(hi+std::uint64_t(seeder.nextInt()));
    }
    Double3 collide(Box box,Double3 delta) const;
    void smoke(P&,Double3,Float3,float,float,int,float,bool);
    bool nature(P&,const Particle&,Double3);
    bool natureTick(P&);
    void natureRender(P&,float,float&,int&);
    void construct(P&,const Particle&,Double3);
    void update(P&);
    void render(P&,const Camera&,float,Layers&);
    void emit(Tracker&);
    void rocket(P&);
    P& debris(Int3 source,int state,Double3 pos,Double3 v) {
        P& p=pending.emplace_back(*this,"block",pos);
        p.source=source; p.debris=true;
        Particle o=particleOption("block");
        o.blockState=state;
        nature(p,o,v);
        if (addons::Controls::particle && !addons::Controls::acting) {
            const auto factor=addons::Controls::particle(p.type);
            if (!factor) p.group=Hidden;
            else p.size*=factor;
        }
        return p;
    }
};

Double3 ParticleEngine::Impl::collide(Box box,Double3 delta) const {
    if (cb.collide) return cb.collide(box,delta);
    if (!cb.shapes) return delta;
    Int3 lo{},hi{};
    for (int i=0;i<3;++i) {
        lo[i]=mth::floor(box.min[i]+std::min(0.,delta[i])-1.e-7)-1;
        hi[i]=mth::floor(box.max[i]+std::max(0.,delta[i])+1.e-7)+1;
    }
    Near& near=nears[(unsigned(lo[0])*73856093u^unsigned(lo[1])*19349663u^unsigned(lo[2])*83492791u)>>7&63];
    auto& shapes=near.shapes;
    constexpr std::string_view kMoving="minecraft:moving_piston";
    const bool known=ticking && near.tick==ticks && near.lo==lo && near.hi==hi;
    if (!known) near.lo=lo,near.hi=hi,near.tick=ticking?ticks:0,shapes.clear();
    if (!known) for (int z=lo[2];z<=hi[2];++z) for (int y=lo[1];y<=hi[1];++y) for (int x=lo[0];x<=hi[0];++x) {
        // BlockCollisions: 둘레의 옆 칸은 넘쳐 나오는 모양만, 두 면이 만나는 칸은 움직이는 피스톤만, 꼭짓점의 칸은 아예 보지 않는다
        const int edge=(x==lo[0]||x==hi[0])+(y==lo[1]||y==hi[1])+(z==lo[2]||z==hi[2]);
        if (edge==3) continue;
        const Int3 at{x,y,z};
        const int state=cb.block(at);
        if (state==0) continue;
        if (edge && cb.blocks) {
            if (edge==1 ? !(*cb.blocks)[state].is(BlockFacts::LargeCollision) : cb.blocks->type(state).name!=kMoving) continue;
        }
        for (Box b:cb.shapes(state,at)) {
            for (int i=0;i<3;++i) b.min[i]+=at[i],b.max[i]+=at[i];
            shapes.push_back(b);
        }
    }
    if (shapes.empty()) return delta;
    // Entity 는 세로를 먼저, 그 뒤에는 더 많이 움직이는 축부터 푼다.
    const int horizontal=std::abs(delta[0])<std::abs(delta[2])?2:0;
    for (int axis:{1,horizontal,2-horizontal}) {
        double& step=delta[axis];
        if (step==0) continue;
        for (const Box& shape:shapes) {
            if (std::abs(step)<1.e-7) { step=0; break; }
            const auto overlaps=[&](int i) { return box.min[i]+1.e-7<shape.max[i] && box.max[i]-1.e-7>shape.min[i]; };
            if (!overlaps((axis+1)%3) || !overlaps((axis+2)%3)) continue;
            if (step>0) {
                const double gap=shape.min[axis]-box.max[axis];
                if (gap>=-1.e-7) step=std::min(gap,step);
            } else {
                const double gap=shape.max[axis]-box.min[axis];
                if (gap<=1.e-7) step=std::max(gap,step);
            }
        }
        box.min[axis]+=step; box.max[axis]+=step;
    }
    return delta;
}

void ParticleEngine::Impl::P::move(Double3 delta) {
    if (stopped && !directMove) return;
    const auto original=delta;
    if (!directMove && physics && delta!=Double3{} && particleLength2(delta)<10000) delta=e->collide(bb,delta);
    if (delta!=Double3{} || directMove) {
        for (int i=0;i<3;++i) bb.min[i]+=delta[i],bb.max[i]+=delta[i];
        pos={(bb.min[0]+bb.max[0])/2,bb.min[1],(bb.min[2]+bb.max[2])/2};
    }
    if (directMove) return;
    stopped=std::abs(original[1])>=1.e-5f && std::abs(delta[1])<1.e-5f;
    ground=original[1]!=delta[1] && original[1]<0;
    for (int i:{0,2}) if (original[i]!=delta[i]) vel[i]=0;
}

ParticleEngine::ParticleEngine(std::int64_t initial,const std::filesystem::path& table) : impl(std::make_unique<Impl>(*this)) {
    auto& e=*impl;
    Rows input(table);
    if (!input) throw std::runtime_error("particle definitions unavailable");
    for (std::string line;getline(input,line);) {
        Rows in{std::string_view(line)};
        std::string key,name;
        int id=0;
        if (!(in>>key)) continue;
        if (key=="@block") { in>>name; in>>e.animateClasses[name]; }
        else if (key=="@growth") { in>>name; in>>e.growth[name]; }
        else if (key=="@dust") { in>>name; in>>e.dust[name]; }
        else if (key=="@level") { in>>id; in>>e.levelEvents[id]; }
        else if (key=="@entity") { in>>id; in>>e.entityEvents[id]; }
        else if (key=="@black") in>>e.black;
        else if (key=="@star" || key=="@creeper") {
            std::array<double,2> point{};
            in>>point[0]>>point[1];
            e.patterns[key=="@creeper"].push_back(point);
        } else if (key[0]!='@') {
            auto& def=e.defs[key];
            int n=0;
            in>>def.force>>def.provider>>def.textured>>n;
            def.frames.resize(std::size_t(std::max(n,1)));
        }
        if (!in) throw std::runtime_error("invalid particle definition: "+line);
    }
    const auto bits=std::uint64_t(initial);
    seed(initial,std::int64_t(bits+1),std::int64_t(bits+2),std::int64_t(bits+3));
    cb.soundSeed=[this] {
        const auto hi=std::uint64_t(levelRandom().nextInt())<<32;
        return std::int64_t(hi+std::uint64_t(levelRandom().nextInt()));
    };
    cb.block=[](Int3){return 0;};
    cb.light=[](Int3){return 15728640;};
    cb.fluid=[](Int3){return 0;};
    cb.fluidHeight=[](Int3){return 0.f;};
    cb.air=[this](Int3 at){return cb.block(at)==0;};
    cb.surface=[this](Double3 at) {
        double h=0;
        if (cb.shapes) {
            const auto cell=particleCell(at);
            const double x=at[0]-cell[0],z=at[2]-cell[2];
            for (const auto& b:cb.shapes(cb.block(cell),cell))
                if (x>=b.min[0] && x<b.max[0] && z>=b.min[2] && z<b.max[2]) h=std::max(h,b.max[1]);
        }
        return h;
    };
    cb.terrain=[](int s){return s!=0;};
    cb.invisible=[](int s){return s==0;};
    cb.tint=[](int,Int3,bool){return -1;};
    cb.blockSprite=[](int)->const Sprite*{return nullptr;};
    cb.itemSprite=[](const ItemStack&,LegacyRandom& r)->const Sprite*{r.nextInt(1);return nullptr;};
    cb.entity=[](int){return std::optional<Entity>{};};
}
ParticleEngine::~ParticleEngine()=default;
void ParticleEngine::Callbacks::play(const std::string& id,Double3 pos,float volume,float pitch,bool delay) const {
    // 소리를 재생하지 않아도 월드 난수는 같은 순서로 소비한다.
    const auto seed=soundSeed?soundSeed():0;
    if (sound) sound(id,pos,volume,pitch,delay,seed);
}

void ParticleEngine::bindBlocks(const Blocks& blocks,const std::filesystem::path& states) {
    clear();
    cb.blocks=&blocks;
    Rows stateFile(states);
    if (!stateFile) throw std::runtime_error("block states unavailable");
    std::vector<std::string> properties(std::size_t(blocks.size()));
    for (std::string line;getline(stateFile,line);) {
        const auto start=line.find_last_of('\t');
        const int state=std::stoi(line);
        if (start!=std::string::npos && state>=0 && state<blocks.size()) properties[state]=","+line.substr(start+1)+",";
    }
    cb.property=[props=std::move(properties)](int state,std::string key) {
        if (state<0 || state>=int(props.size())) return std::string();
        const auto& set=props[state];
        auto i=set.find(","+key+"=");
        if (i==std::string::npos) return std::string();
        i+=key.size()+2;
        return set.substr(i,set.find(',',i)-i);
    };
    cb.air=[this,&blocks](Int3 p){return blocks[cb.block(p)].is(BlockFacts::Air);};
    cb.terrain=[&blocks](int s){return s>=0 && s<blocks.size() && blocks[s].is(BlockFacts::TerrainParticles) &&
        !blocks[s].is(BlockFacts::Air) && blocks.type(s).name!="minecraft:moving_piston";};
    cb.invisible=[&blocks](int s){return s<0 || s>=blocks.size() || !blocks[s].is(BlockFacts::HasModel);};
    cb.fluidOf=[&blocks](int state){
        const auto& b=blocks[state];
        return int(b.fluid)+(b.fluid!=Fluid::None && !b.is(BlockFacts::FluidSource)?2:0);
    };
    cb.fluid=[this,&blocks](Int3 p){
        const auto& b=blocks[cb.block(p)];
        return int(b.fluid)+(b.fluid!=Fluid::None && !b.is(BlockFacts::FluidSource)?2:0);
    };
    cb.fluidHeight=[this,&blocks](Int3 p){
        const auto& b=blocks[cb.block(p)];
        ++p[1];
        return b.fluid!=Fluid::None && blocks[cb.block(p)].fluid==b.fluid ? 1.f : b.fluidHeight;
    };
    auto shape=[&blocks](int s,Int3 p,bool outline) {
        const auto& b=blocks[s];
        std::vector<Box> result;
        Double3 offset{};
        if (b.shapeOffset && b.offset) {
            const std::uint64_t k=std::uint64_t(std::int32_t(std::uint32_t(p[0])*3129871u))^(std::uint64_t(p[2])*116129781ull);
            const auto r=(k*k*42317861ull+k*11)>>16;
            const auto part=[&](int n){return double(float((r>>n)&15)/15);};
            const double limit=b.maxHorizontalOffset;
            offset={std::clamp((part(0)-.5)*.5,-limit,limit), b.offset==2?(part(4)-1)*b.maxVerticalOffset:0,
                    std::clamp((part(8)-.5)*.5,-limit,limit)};
        }
        for (const auto& a:blocks.shape(outline?b.outline:b.collision)) {
            auto& box=result.emplace_back();
            for (int j=0;j<3;++j) box.min[j]=a.min[j]+offset[j],box.max[j]=a.max[j]+offset[j];
        }
        return result;
    };
    cb.shapes=[shape](int s,Int3 p){return shape(s,p,false);};
    cb.outline=[shape](int s,Int3 p){return shape(s,p,true);};
    cb.tint=[this,&blocks](int s,Int3,bool falling) {
        if (falling) {
            const auto it=impl->dust.find(blocks.type(s).name);
            if (it!=impl->dust.end()) return it->second;
        }
        const auto& t=blocks.tints(blocks[s].tint);
        return !t.empty() && t[0].kind==TintSource::Constant?t[0].value:-1;
    };
}

void ParticleEngine::bind(const World& world,const Blocks& blocks,const BlockModels& models,const ItemModels& items,const Atlas* itemAtlas) {
    bindBlocks(blocks);
    cb.block=[&world](Int3 p){return world.block(p[0],p[1],p[2]);};
    cb.rainHeight=[&world](int x,int z){
        const int y=world.rainHeight(x,z);
        return y<=world.dimension().minY?-1000000:y;
    };
    cb.light=[this,&world,&blocks](Int3 p){
        if (!world.loaded(p[0]>>4,p[2]>>4)) return 15728640;
        const auto& b=blocks[cb.block(p)];
        if (b.is(BlockFacts::Emissive)) return 15728880;
        return (world.skyLight(p[0],p[1],p[2])<<20)|(std::max(int(b.lightEmission),world.blockLight(p[0],p[1],p[2]))<<4);
    };
    cb.blockSprite=[&models](int s){return models.particle(s);};
    cb.itemSprite=[&items,&world,itemAtlas](const ItemStack& item,LegacyRandom& r)->const Sprite* {
        ItemRender draw;
        ItemContext ctx;
        ctx.level=true; ctx.dimension=world.dimension().name;
        items.resolve(item,ItemDisplayContext::Ground,ctx,draw);
        if (!draw.layers.empty()) {
            const auto model=draw.layers[std::size_t(r.nextInt(int(draw.layers.size())))].model;
            if (model && model->particle) return model->particle;
        }
        return itemAtlas?&itemAtlas->missing():nullptr;
    };
}

void ParticleEngine::reload(const Resources& packs,const Atlas& atlas) {
    clear();
    impl->atlas=&atlas;
    for (auto& pair:impl->defs) {
        auto& def=pair.second;
        if (!def.textured) continue;
        def.frames.clear();
        if (const auto data=packs.read("minecraft:particles/"+pair.first+".json")) try {
            const auto json=Json::first(*data);
            if (const auto* list=codec::find(json,"textures"))
                for (const auto& id:list->items()) def.frames.push_back(&atlas.find(codec::id(id)));
        } catch (const JsonError& e) {  // 바닐라도 이 파일 하나 때문에 팩을 통째로 못 읽은 것으로 친다. 어느 파일인지는 기록에 남긴다
            throw JsonError("particles/"+pair.first+".json: "+e.what());
        }
        if (def.frames.empty()) def.frames.push_back(&atlas.missing());
    }
}
void ParticleEngine::sprites(std::string_view type,std::vector<const Sprite*> frames) {
    if (frames.empty()) throw std::invalid_argument("empty particle sprite set");
    impl->defs.at(splitId(type).second).frames=std::move(frames);
}
const std::vector<const Sprite*>& ParticleEngine::sprites(std::string_view type) const {
    return impl->defs.at(splitId(type).second).frames;
}
const Sprite* ParticleEngine::picture(std::string_view id) const { return impl->atlas?&impl->atlas->find(id):nullptr; }
void ParticleEngine::seed(std::int64_t engine,std::int64_t level,std::int64_t spell,std::int64_t packet) {
    impl->engineRandom.setSeed(engine);
    impl->levelRandom.setSeed(level);
    impl->mathRandom.setSeed(spell);
    impl->packetRandom.setSeed(packet);
    impl->seeder.setSeed(engine);
}
LegacyRandom& ParticleEngine::levelRandom() { return impl->levelRandom; }
LegacyRandom& ParticleEngine::engineRandom() { return impl->engineRandom; }
LegacyRandom& ParticleEngine::spellRandom() { return impl->mathRandom; }

bool ParticleEngine::add(const Particle& o,Double3 pos,Double3 v,bool force,bool always) {
    const auto it=impl->defs.find(splitId(o.type).second);
    return filtered(o,pos,v,force || (it!=impl->defs.end() && it->second.force),always);
}
bool ParticleEngine::add(const Particle& o,Double3 pos,Double3 v,bool force,const Tune& tune) {
    if (!add(o,pos,v,force,force)) return false;
    auto& p=impl->pending.back();  // 방금 만든 것
    if (tune.color) p.color=p.from=p.to=particleRgb(*tune.color);
    if (tune.toColor) p.to=particleRgb(*tune.toColor), p.fade=true;
    if (tune.alpha<1) p.alpha=p.originalAlpha=tune.alpha, p.translucent=true;
    p.size*=tune.size, p.minSize*=tune.size, p.maxSize*=tune.size;
    if (tune.life) p.life=tune.life;
    if (tune.sprite) p.sprite=tune.sprite;
    return true;
}
bool ParticleEngine::addAlwaysVisible(const Particle& o,Double3 pos,Double3 v) {
    // 강제 여부를 받지 않는 오버로드는 종류의 overrideLimiter 도 무시한다.
    return filtered(o,pos,v,false,true);
}
bool ParticleEngine::filtered(const Particle& o,Double3 pos,Double3 v,bool force,bool always) {
    if (cb.intercept && cb.intercept(o,pos,v)) return false;
    auto mode=particleSetting();
    if (always && mode==Setting::Minimal && levelRandom().nextInt(10)==0) mode=Setting::Decreased;
    if (mode==Setting::Decreased && levelRandom().nextInt(3)==0) mode=Setting::Minimal;
    if (!force && (mode==Setting::Minimal || particleLength2(particleDelta(camera,pos))>1024)) return false;
    return create(o,pos,v);
}
bool ParticleEngine::create(const Particle& o,Double3 pos,Double3 v) {
    const auto name=splitId(o.type);
    if (name.first!="minecraft") return false;
    Impl::P p(*impl,name.second,pos);
    if (!p.def || p.provider=="-") return false;
    if (addons::Controls::particle && !addons::Controls::acting) {
        const auto factor=addons::Controls::particle(p.type);
        if (!factor) return false;
        impl->construct(p,o,v);
        p.size*=factor, p.minSize*=factor, p.maxSize*=factor;
    } else impl->construct(p,o,v);
    if (p.dead) return false;
    if (p.type=="spore_blossom_air") {
        if (impl->spores>=1000) return false;
        ++impl->spores;
    }
    impl->pending.push_back(std::move(p));
    return true;
}

void ParticleEngine::track(int entity,const Particle& o,int ticks) {
    auto source=cb.entity(entity);
    if (!source) return;
    Double3 pos=source->pos;
    pos[1]+=source->height*.5;
    Impl::Tracker emitter{Impl::P(*impl,"tracker",pos),o};
    auto& p=emitter.p;
    p.noRender=true;
    p.base(source->vel);
    p.id=entity; p.life=ticks;
    impl->emit(emitter);
    impl->trackers.push_back(std::move(emitter));
}
void ParticleEngine::Impl::emit(Tracker& emitter) {
    auto& p=emitter.p;
    auto source=cb.entity(p.id);
    if (!source) { p.dead=true; return; }
    for (int n=0;n<16;++n) {
        Double3 v{};
        for (double& a:v) a=p.random.nextFloat()*2-1;
        if (particleLength2(v)>1) continue;
        Double3 pos=source->pos;
        for (int i:{0,2}) pos[i]+=v[i]/4*source->width;
        pos[1]+=(.5+v[1]/4)*source->height;
        v[1]+=.2;
        owner.add(emitter.option,pos,v);
    }
    p.dead=++p.age>=p.life;
}
void ParticleEngine::pickup(int item,int target) {
    auto source=cb.entity(item);
    if (!source) return;
    Impl::P p(*impl,"pickup",source->pos);
    p.noRender=true;
    p.base(source->vel);
    p.group=Impl::Pickup; p.id=item; p.dest=target;
    if (!p.destination()) return;
    p.oldTarget=p.target;
    if (cb.capturePickup) p.pickup=cb.capturePickup(item);
    impl->pending.push_back(std::move(p));
}

void ParticleEngine::clear() {
    for (auto& g:impl->groups) g.clear();
    for (bool& u:impl->used) u=false;
    impl->pending.clear();
    impl->explosions.clear();
    impl->trackers.clear();
    impl->spores=0;
    impl->rainSoundTime=0;
    impl->removed.reset();
}

void ParticleEngine::tick() {
    auto& e=*impl;
    tickExplosions();
    if (++e.ticks==0) ++e.ticks;
    e.ticking=true;
    for (auto& g:e.groups) {
        g.erase(std::remove_if(g.begin(),g.end(),[&](Impl::P& p) {
            e.update(p);
            if (p.dead) {
                e.removed=p;
                if (p.type=="spore_blossom_air") --e.spores;
            }
            return p.dead;
        }),g.end());
    }
    auto& trackers=e.trackers;
    trackers.erase(std::remove_if(trackers.begin(),trackers.end(),[&](Impl::Tracker& t) {
        e.emit(t);
        return t.p.dead;
    }),trackers.end());
    e.ticking=false;
    // 새 입자의 첫 화면은 나이가 0인 채로 그린다.
    for (auto& p:e.pending) {
        auto& group=e.groups[p.group];
        e.used[p.group]=true;
        const int n=int(group.size());
        const float freeSpace=float(16384-n)/4096;
        if (n>=16384 || (n>=12288 && e.engineRandom.nextFloat()>=freeSpace*freeSpace)) {
            if (p.type=="spore_blossom_air") --e.spores;
        } else group.push_back(std::move(p));
    }
    e.pending.clear();
}

std::vector<std::pair<std::string, int>> ParticleEngine::groups() const {
    static constexpr const char* names[Impl::Groups]{"SQ","IP","EG","NR"};
    std::vector<std::pair<std::string, int>> out;
    for (int i=0;i<Impl::Groups;++i) if (impl->used[i]) out.emplace_back(names[i],int(impl->groups[i].size()));
    return out;
}

std::size_t ParticleEngine::count() const {
    std::size_t n=0;
    for (const auto& g:impl->groups) n+=g.size();
    return n;
}
void ParticleEngine::visit(const std::function<void(const Snapshot&)>& each) const {
    for (const auto& g:impl->groups) for (const auto& p:g) each(p);
}
std::optional<ParticleEngine::Snapshot> ParticleEngine::lastRemoved() const { return impl->removed; }

#define MC_PARTICLE_ENGINE
#include "particle_nature.cpp"
#include "particle_fireworks.cpp"
#include "particle_effects.cpp"
}  // namespace mc

#include "particle_events.cpp"
#include "particle_block.cpp"
