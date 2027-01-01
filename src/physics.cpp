#include "physics.h"
#include "blocks.h"
#include "matrix.h"
#include "registries.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <stdexcept>
#include <string>
#include <tuple>

namespace mc {
namespace {
using V = PhysicsVec;
using B = PhysicsBox;
using P = PlayerPhysics;
using Event = PhysicsEvent;
using Boxes = std::vector<B>;
constexpr double eps = 1e-7;
enum Flag {
    Suffocating = 2, Large = 4, Climbable = 8, GlideThrough = 16, NoBounce = 32, Fence = 64, Wall = 128,
    Ladder = 256, Trapdoor = 512, Scaffold = 1024, Powder = 2048, Piston = 4096, Slime = 8192, Honey = 16384,
    BubbleUp = 1 << 15, BubbleDown = 1 << 16, WaterBlock = 1 << 17, SoulSpeed = 1 << 18, FlowBarrier = 1 << 19,
    FallingFluid = 1 << 20, Web = 1 << 21, Berry = 1 << 22, Bamboo = 1 << 23, Dripstone = 1 << 24,
    FallReset = 1 << 25, Source = 1 << 26
};

V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, double d) { return {a.x * d, a.y * d, a.z * d}; }
double length2(V a) { return a.x * a.x + a.y * a.y + a.z * a.z; }
double horizontal2(V a) { return a.x * a.x + a.z * a.z; }
V normalize(V a) {
    double d = std::sqrt(length2(a));
    return d < 1e-5F ? V{} : V{a.x / d, a.y / d, a.z / d};
}
B span(V a, V b) {
    return {{std::min(a.x,b.x), std::min(a.y,b.y), std::min(a.z,b.z)}, {std::max(a.x,b.x), std::max(a.y,b.y), std::max(a.z,b.z)}};
}
B moved(B b, V d) { return {b.min + d, b.max + d}; }
B inflate(B b, double x, double y, double z) { return {b.min - V{x,y,z}, b.max + V{x,y,z}}; }
B expand(B b, V d) {
    B offsets = span({}, d);
    return {b.min + offsets.min, b.max + offsets.max};
}
bool intersects(B a, B b) {
    return a.max.x > b.min.x && a.min.x < b.max.x && a.max.y > b.min.y && a.min.y < b.max.y && a.max.z > b.min.z && a.min.z < b.max.z;
}
using Axis = double V::*;
constexpr Axis X = &V::x, Y = &V::y, Z = &V::z;
std::array<Axis,3> order(V d) {
    return std::abs(d.x) < std::abs(d.z) ? std::array<Axis,3>{Y,Z,X} : std::array<Axis,3>{Y,X,Z};
}
V look(const P& p) {
    float y = -p.yaw * kDegToRad, x = p.pitch * kDegToRad;
    return {mth::sin(y) * mth::cos(x), -mth::sin(x), mth::cos(y) * mth::cos(x)};
}
float width(const P& p) { return 0.6F * float(p.attributes.scale); }
float height(const P& p, int pose) {
    return (pose == P::Standing ? 1.8F : pose == P::Crouching ? 1.5F : 0.6F) * float(p.attributes.scale);
}
float eyeHeight(const P& p) {
    return (p.pose == P::Standing ? 1.62F : p.pose == P::Crouching ? 1.27F : 0.4F) * float(p.attributes.scale);
}
B boundsAt(const P& p, V pos, int pose) {
    double w = width(p) / 2;
    return {pos - V{w,0,w}, pos + V{w,height(p,pose),w}};
}
float friction(float f, double modifier) {
    return std::clamp(1.0F - (1.0F - f) * float(modifier), 0.0F, 1.0F);
}
struct Row {
    const char *cur, *end;
    template<class T> T take(char sep) {
        T result;
        auto r = std::from_chars(cur, end, result);
        if (r.ec != std::errc{} || (sep ? r.ptr == end || *r.ptr != sep : r.ptr != end))
            throw std::runtime_error("블록 물리 표 형식 오류");
        cur = r.ptr + (sep ? 1 : 0);
        return result;
    }
};
}  // namespace

void BlockPhysics::retag(const Registries& registries, const Blocks& blocks) {  // dev/tools/oracle/BlockPhysics.java 가 태그에서 뽑은 것들
    const auto set = [&](const char* tag, int flag, std::string_view always = {}) {
        const auto* ids = registries.tag("minecraft:block", tag);
        std::vector<char> on(blocks.types.size());
        for (std::size_t i = 0; i < on.size(); i++) {
            const std::string& name = blocks.types[i].name;
            on[i] = (ids && ids->count(int(i))) || (!always.empty() && name.size() >= always.size() && name.compare(name.size() - always.size(), always.size(), always) == 0);
        }
        for (int i = std::min(size(), blocks.size()); i-- > 0;) {
            int& flags = states[std::size_t(i)].flags;
            flags = on[std::size_t(blocks[i].block)] ? flags | flag : flags & ~flag;
        }
    };
    set("climbable", Climbable), set("can_glide_through", GlideThrough), set("suppresses_bounce", NoBounce), set("fences", Fence), set("walls", Wall, "fence_gate");
    set("soul_speed_blocks", SoulSpeed), set("blocks_fluid_flow", FlowBarrier);
    // 떨어진 거리를 지우는 것은 태그와 별개로 끝 차원의 관문과 차원문이 더 있다
    std::vector<int> ends;
    for (int i = std::min(size(), blocks.size()); i-- > 0;)
        if (const std::string& name = blocks.type(i).name; name == "minecraft:end_gateway" || name == "minecraft:end_portal") ends.push_back(i);
    set("fall_damage_resetting", FallReset);
    for (const int i : ends) states[std::size_t(i)].flags |= FallReset;
}

BlockPhysics::BlockPhysics(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("블록 물리 표를 열 수 없음 " + path.u8string());
    states.reserve(32768);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        Row r{line.data(), line.data() + line.size()};
        if (line.compare(0, 2, "S\t") == 0) {
            r.cur += 2;
            if (r.take<size_t>('\t') != shapes.size()) throw std::runtime_error("충돌 모양 번호 불일치");
            auto& boxes = shapes.emplace_back();
            auto& planes = stepPlanes.emplace_back();
            const char* end = r.end;
            r.end = std::find(r.cur,end,'\t');
            while (r.cur != r.end) {
                V lo{r.take<double>(','),r.take<double>(','),r.take<double>(',')};
                V hi{r.take<double>(','),r.take<double>(','),0};
                hi.z = r.take<double>(std::find(r.cur, r.end, ';') == r.end ? 0 : ';');
                boxes.push_back({lo,hi});
            }
            if (r.end != end) {
                r = {r.end+1,end};
                while (r.cur != end) planes.push_back(r.take<double>(std::find(r.cur,end,',') == end ? 0 : ','));
            }
        } else {
            if (r.take<int>('\t') != size()) throw std::runtime_error("블록 상태 번호 불일치");
            auto& s = states.emplace_back();
            s.shape = r.take<int>('\t');
            s.alternate = r.take<int>('\t');
            s.flags = r.take<int>('\t');
            s.friction = r.take<float>('\t');
            s.speed = r.take<float>('\t');
            s.jump = r.take<float>('\t');
            s.bounce = r.take<double>('\t');
            s.fluid = r.take<int>('\t');
            s.height = r.take<float>('\t');
            s.faces = r.take<int>('\t');
            s.facing = r.take<int>('\t');
            s.stuckXZ = r.take<double>('\t');
            s.stuckY = r.take<double>(0);
            if (size_t(s.shape) >= shapes.size() || size_t(s.alternate) >= shapes.size() || unsigned(s.fluid) > 2)
                throw std::runtime_error("블록 속성 범위 오류");
        }
    }
    if (!in.eof() || states.empty() || shapes.size() < 2) throw std::runtime_error("불완전한 블록 물리 표");
}

bool BlockPhysics::soulSpeed(int id) const { return (states.at(id).flags & SoulSpeed) != 0; }
PhysicsBox PlayerPhysics::bounds() const { return boundsAt(*this, position, pose); }
void PlayerPhysics::addVelocity(V delta) {
    V sum = velocity + delta;
    if (std::isfinite(sum.x) && std::isfinite(sum.y) && std::isfinite(sum.z)) velocity = sum;
}
void PlayerPhysics::fireworkBoost() {
    if (!fallFlying) return;
    V d = look(*this);
    addVelocity(d * 0.1 + (d * 1.5 - velocity) * 0.5);
}

struct PhysicsTick {
    using Block = BlockPhysics::State;
    P& p;
    const PhysicsWorld& world;
    V &pos = p.position, &v = p.velocity;
    const P::Attributes& a = p.attributes;
    std::vector<Event> events;
    float rawX = 0, rawZ = 0, left = 0, forward = 0;
    double water = 0, lava = 0;
    bool wasPowder = false;
    V requested;
    PhysicsTick(P& player, const PhysicsWorld& level) : p(player), world(level) {}

    bool shift() const { return (p.input & P::Shift) != 0; }
    bool jumping() const { return (p.input & P::Jump) != 0; }
    float speed() const { return float(std::clamp(a.movementSpeed * (p.sprinting ? 1.0 + 0.3F : 1.0), 0.0, 1024.0)); }
    double gravity() const { return v.y <= 0 && p.effects.slowFalling ? std::min(a.gravity, 0.01) : a.gravity; }
    const Block& at(int x, int y, int z) const { return p.blocks.states.at(world.block(x,y,z)); }
    const Block& here() const { return at(mth::floor(pos.x),mth::floor(pos.y),mth::floor(pos.z)); }
    const Block& below(float offset = 0.500001F) const {
        int y = mth::floor(pos.y - offset);
        if (!p.supported) return at(mth::floor(pos.x),y,mth::floor(pos.z));
        const auto& b = at(p.supportX,p.supportY,p.supportZ);
        return (b.flags & Wall) || (offset <= 0.5 && (b.flags & Fence)) ? b : at(p.supportX,y,p.supportZ);
    }
    float jumpFactor() const { return here().jump == 1 ? below().jump : here().jump; }
    bool climbing() const {
        if (p.spectator || p.flying) return false;
        const auto& b = here();
        if (p.fallFlying && (b.flags & GlideThrough)) return false;
        if (b.flags & Climbable) return true;
        if (!(b.flags & Trapdoor)) return false;
        const auto& lower = at(mth::floor(pos.x),mth::floor(pos.y)-1,mth::floor(pos.z));
        return (lower.flags & Ladder) && lower.facing == b.facing;
    }

    int shapeIndex(const Block& s, int y) const;
    Boxes shape(int x, int y, int z) const;
    template<class F> bool forBlocks(B area, bool suffocating, F visit) const;
    bool nearBorder(B b, B& border) const;
    bool free(B box) const;
    Boxes collect(B box, const Boxes& entities, bool withBorder, std::vector<double>* planes = nullptr) const;
    Boxes collisions(B box, bool withBorder) const { return collect(box,world.entities(box),withBorder); }
    // 헤엄칠 수 있는 유체에 몸이 닿았나, 눈이 잠겼나. 26.4 는 태그로 정하고 눈은 이번 틱의 것을 본다
#if MC >= 260400
    bool swims() const { return (p.inWater && world.swimmable(1)) || (p.inLava && world.swimmable(2)); }
    bool dives() const { return (p.eyesWet && world.swimmable(1)) || (p.eyesHot && world.swimmable(2)); }
#else
    bool swims() const { return p.inWater; }
    bool dives() const { return p.underWater; }
#endif
    void support(V movement) const;
    void escape() const;
    V guardEdge(V d) const;
    V collide(V d) const;
    void fallReset(V d) const;
    void move(V d, bool external = false, bool piston = false);
    void effects(V start, double lifted = 0) const;
    void fluids();
    void autoJump(float dx, float dz) const;
    void jump() const;
    void keys(std::uint8_t input);
    void relative(float acceleration) const;
    void air();
    void liquid();
    void glide();
    void emit(Event::Kind kind) {
        events.push_back({kind,p.input,p.flying,pos,p.yaw,p.pitch,p.onGround,p.horizontalCollision});
    }
    void send();
    void run(std::uint8_t input);
};

int PhysicsTick::shapeIndex(const Block& s, int y) const {
    int id = s.shape;
    bool above = pos.y > y + 1.0 - 1e-5F && !shift();
    if ((s.flags & Scaffold) && !above) id = pos.y > double(y) - 1e-5F ? s.alternate : 0;
    if (s.flags & Powder) id = p.fallDistance > 2.5 ? s.alternate : p.leatherBoots && above ? 1 : 0;
    return id;
}

Boxes PhysicsTick::shape(int x, int y, int z) const {
    const Block& s = at(x,y,z);
    if (s.flags & Piston) return world.movingPiston(x,y,z);
    int id = shapeIndex(s,y);
    if (!id) return {};
    V origin{double(x),double(y),double(z)};
    if (s.flags & (Bamboo | Dripstone)) {
        // Java의 int 곱셈이 먼저 넘친 뒤 long으로 확장된다.
        std::uint64_t seed = std::uint64_t(std::int32_t(unsigned(x) * 3129871u)) ^ (std::uint64_t(z) * 116129781ull);
        seed = (seed * seed * 42317861 + seed * 11) >> 16;
        double limit = s.flags & Dripstone ? 0.125 : 0.25;
        auto offset = [limit](std::uint64_t n) { return std::clamp((float(n & 15) / 15 - 0.5) * 0.5, -limit, limit); };
        origin.x += offset(seed);
        origin.z += offset(seed >> 8);
    }
    Boxes result = p.blocks.shapes[id];
    for (auto& box : result) box = moved(box,origin);
    return result;
}

template<class F> bool PhysicsTick::forBlocks(B area, bool suffocating, F visit) const {
    int x0 = mth::floor(area.min.x-eps)-1, x1 = mth::floor(area.max.x+eps)+1;
    int y0 = mth::floor(area.min.y-eps)-1, y1 = mth::floor(area.max.y+eps)+1;
    int z0 = mth::floor(area.min.z-eps)-1, z1 = mth::floor(area.max.z+eps)+1;
    for (int z = z0; z <= z1; ++z) for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        int edge = (x==x0 || x==x1) + (y==y0 || y==y1) + (z==z0 || z==z1);
        if (edge == 3) continue;
        const Block& s = at(x,y,z);
        if ((suffocating && !(s.flags & Suffocating)) || (edge == 1 && !(s.flags & Large)) ||
            (edge == 2 && !(s.flags & Piston)) || (!s.shape && !(s.flags & (Powder | Piston)))) continue;
        auto boxes = shape(x,y,z);
        B test = s.shape == 1 || (s.flags & Powder && shapeIndex(s,y)==1) ? area : inflate(area,-eps,-eps,-eps);
        for (B b : boxes) {
            if (intersects(test,b)) {
                if (visit(x,y,z,boxes)) return true;
                break;
            }
        }
    }
    return false;
}

bool PhysicsTick::nearBorder(B b, B& border) const {
    border = world.border();
    V lo = pos - border.min, hi = border.max - pos;
    double d = std::max({1.0,b.max.x-b.min.x,b.max.z-b.min.z});
    if (std::min({lo.x,lo.z,hi.x,hi.z}) >= 2*d || lo.x < -d || lo.z < -d || hi.x <= -d || hi.z <= -d) return false;
    border.min.x = std::floor(border.min.x);
    border.min.z = std::floor(border.min.z);
    border.max.x = std::ceil(border.max.x);
    border.max.z = std::ceil(border.max.z);
    return true;
}

static bool anyBlock(int, int, int, const Boxes&) { return true; }
bool PhysicsTick::free(B box) const {
    if (forBlocks(box,false,anyBlock) || !world.entities(box).empty()) return false;
    B edge;
    return !nearBorder(box,edge) || (box.min.x >= edge.min.x && box.min.z >= edge.min.z && box.max.x <= edge.max.x && box.max.z <= edge.max.z);
}

Boxes PhysicsTick::collect(B box, const Boxes& entities, bool withBorder, std::vector<double>* planes) const {
    Boxes result = entities;
    B edge;
    if (withBorder && nearBorder(box,edge)) {
        for (Axis axis : {X,Z}) {
            B wall{{-1e30,-1e30,-1e30},{1e30,1e30,1e30}};
            wall.max.*axis = edge.min.*axis;
            result.push_back(wall);
            wall.min.*axis = edge.max.*axis;
            wall.max.*axis = 1e30;
            result.push_back(wall);
        }
    }
    forBlocks(box,false,[&](int x,int y,int z,const Boxes& boxes) {
        result.insert(result.end(),boxes.begin(),boxes.end());
        if (planes) for (double h : p.blocks.stepPlanes[shapeIndex(at(x,y,z),y)]) planes->push_back(y+h);
        return false;
    });
    return result;
}

void PhysicsTick::support(V movement) const {
    if (!p.onGround) {
        p.supported = p.groundWithoutBlock = false;
        return;
    }
    B b = p.bounds();
    b.max.y = b.min.y;
    b.min.y -= 1e-6;
    auto find = [&](B box) {
        double best = 1e100;
        forBlocks(box,false,[&](int x,int y,int z,const Boxes&) {
            double distance = length2(V{x+0.5,y+0.5,z+0.5} - pos);
            if (distance < best || (distance == best && std::tie(y,z,x) > std::tie(p.supportY,p.supportZ,p.supportX))) {
                p.supportX = x;
                p.supportY = y;
                p.supportZ = z;
                best = distance;
            }
            return false;
        });
        return best < 1e100;
    };
    p.supported = find(b) || (!p.groundWithoutBlock && find(moved(b,{-movement.x,0,-movement.z})));
    p.groundWithoutBlock = !p.supported;
}

void PhysicsTick::escape() const {
    B box = p.bounds();
    auto blocked = [&](int x,int z) {
        return forBlocks({{x+eps,box.min.y+eps,z+eps},{x+1.0-eps,box.max.y-eps,z+1.0-eps}},true,anyBlock);
    };
    double r = width(p) * 0.35;
    for (V corner : {V{-r,0,r},V{-r,0,-r},V{r,0,-r},V{r,0,r}}) {
        V point = pos + corner;
        int x = mth::floor(point.x), z = mth::floor(point.z);
        if (!blocked(x,z)) continue;
        double best = 2;
        int dx = 0, dz = 0;
        auto test = [&](double d, int sx, int sz) {
            if (d < best && !blocked(x+sx,z+sz)) {
                best = d;
                dx = sx;
                dz = sz;
            }
        };
        double u = point.x-x, w = point.z-z;
        test(u,-1,0);
        test(1-u,1,0);
        test(w,0,-1);
        test(1-w,0,1);
        if (dx) v.x = dx * 0.1;
        if (dz) v.z = dz * 0.1;
    }
}

V PhysicsTick::guardEdge(V d) const {
    if (!shift() || p.flying || d.y > 0) return d;
    B box = p.bounds();
    double step = float(a.stepHeight);
    auto drop = [&](double x, double z, double depth) {
        return free({{box.min.x+eps+x,box.min.y-depth-eps,box.min.z+eps+z},{box.max.x-eps+x,box.min.y,box.max.z-eps+z}});
    };
    if (!p.onGround && (p.fallDistance >= step || drop(0,0,step-p.fallDistance))) return d;
    auto trim = [](double& n) { n = std::abs(n) <= 0.05 ? 0.0 : n - std::copysign(0.05,n); };
    while (d.x && drop(d.x,0,step)) trim(d.x);
    while (d.z && drop(0,d.z,step)) trim(d.z);
    while (d.x && d.z && drop(d.x,d.z,step)) {
        trim(d.x);
        trim(d.z);
    }
    return d;
}

// 먼저 Y축, 다음으로 긴 수평축부터 해결한다. 뒤 축은 앞 축이 끝난 위치에서 시작한다.
static V resolve(V d, B box, const Boxes& obstacles) {
    if (obstacles.empty()) return d;
    V done{};
    for (Axis axis : order(d)) {
        double travel = d.*axis;
        if (travel == 0) continue;
        B now = moved(box,done);
        for (B b : obstacles) {
            if (std::abs(travel) < eps) {
                travel = 0;
                break;
            }
            auto overlap = [&](Axis j) {
                return axis == j || (now.max.*j - eps >= b.min.*j && now.min.*j + eps < b.max.*j);
            };
            if (!overlap(X) || !overlap(Y) || !overlap(Z)) continue;
            if (travel > 0 && now.max.*axis - eps < b.min.*axis) {
                double gap = b.min.*axis - now.max.*axis;
                if (gap >= -eps) travel = std::min(travel,gap);
            } else if (travel < 0 && now.min.*axis + eps >= b.max.*axis) {
                double gap = b.max.*axis - now.min.*axis;
                if (gap <= eps) travel = std::max(travel,gap);
            }
        }
        done.*axis = travel;
    }
    return done;
}

V PhysicsTick::collide(V d) const {
    if (length2(d) == 0) return d;
    B box = p.bounds(), area = expand(box,d);
    float step = float(a.stepHeight);
    const auto entities = world.entities(expand(area,{0,step,0}));
    V out = resolve(d,box,collect(area,entities,true));
    bool landed = d.y < 0 && out.y != d.y;
    if (step <= 0 || (!landed && !p.onGround) || (d.x == out.x && d.z == out.z)) return out;
    B ground = landed ? moved(box,{0,out.y,0}) : box;
    B test = expand(ground,{d.x,step,d.z});
    if (!landed) test.min.y -= 1e-5F;
    std::vector<double> planes;
    auto obstacles = collect(test,entities,true,&planes);
    for (B b : obstacles) for (double y : {b.min.y,b.max.y}) {
        planes.push_back(y);
    }
    std::vector<float> levels;
    for (double y : planes) {
        float up = float(y-ground.min.y);
        if (up >= 0 && up <= step && up != float(out.y)) levels.push_back(up);
    }
    std::sort(levels.begin(),levels.end());
    levels.erase(std::unique(levels.begin(),levels.end()),levels.end());
    for (float up : levels) {
        V attempt = resolve({d.x,up,d.z},ground,obstacles);
        if (horizontal2(attempt) > horizontal2(out)) {
            attempt.y -= box.min.y - ground.min.y;
            return attempt;
        }
    }
    return out;
}

void PhysicsTick::fallReset(V d) const {
    if (p.fallDistance == 0 || length2(d) < 1) return;
    d = normalize(d) * std::min(8.0,std::sqrt(length2(d)));
    B range = span(pos,pos+d);
    for (int x=mth::floor(range.min.x); x<=mth::floor(range.max.x); ++x)
    for (int y=mth::floor(range.min.y); y<=mth::floor(range.max.y); ++y)
    for (int z=mth::floor(range.min.z); z<=mth::floor(range.max.z); ++z) {
        const Block& b = at(x,y,z);
        if (!(b.flags & FallReset) && b.fluid != 1) continue;
        double h = (b.flags & FallReset) || at(x,y+1,z).fluid == 1 ? 1.0 : b.height;
        B cell{{double(x),double(y),double(z)},{x+1.0,y+h,z+1.0}};
        double enter = 0, leave = 1;
        for (Axis j : {X,Y,Z}) {
            double lo = cell.min.*j - pos.*j, hi = cell.max.*j - pos.*j;
            if (d.*j == 0) {
                if (lo > 0 || hi <= 0) leave = -1;
            } else {
                if (d.*j < 0) std::swap(lo,hi);
                enter = std::max(enter,lo / (d.*j));
                leave = std::min(leave,hi / (d.*j));
            }
        }
        if (enter < leave) {
            p.fallDistance = 0;
            return;
        }
    }
}

void PhysicsTick::move(V d, bool external, bool piston) {
    V start = pos;
    if (p.spectator) {
        pos = pos + d;
        p.horizontalCollision = p.verticalCollision = p.minorHorizontalCollision = false;
        return;
    }
    if (length2(p.stuck) > eps) {
        if (!piston) d = {d.x*p.stuck.x,d.y*p.stuck.y,d.z*p.stuck.z};
        v = p.stuck = {};
    }
    if (!external) d = guardEdge(d);
    requested = d;
    V m = collide(d);
    if (length2(m) > eps || length2(d)-length2(m) < eps) {
        if constexpr (MC < 260400) fallReset(m);
        pos = pos + m;
    }
    bool hitX = std::abs(d.x-m.x) >= 1e-5F, hitZ = std::abs(d.z-m.z) >= 1e-5F;
    p.horizontalCollision = hitX || hitZ;
    p.verticalCollision = d.y != m.y;
    p.onGround = p.verticalCollision && d.y < 0;
    support(m);
    p.minorHorizontalCollision = false;
    if (p.horizontalCollision && horizontal2(m) >= 1e-5F) {
        double s = mth::sin(p.yaw*kDegToRad), c = mth::cos(p.yaw*kDegToRad);
        double x = left*c-forward*s, z = forward*c+left*s;
        double q = x*x+z*z;
        p.minorHorizontalCollision = q >= 1e-5F && std::acos((x*m.x+z*m.z)/std::sqrt(q*horizontal2(m))) < 0.13962634F;
    }
    const Block& ground = below(0.2F);
#if MC < 260400  // 26.4 는 틱마다 한 번만 조사하고, 낙하 거리는 이동이 다 끝난 뒤 effects 에서 센다
    // 착지 처리 직전에 물에 들어갔는지 다시 조사한다. 용암에서는 유속도 한 번 더 더해진다.
    if (!p.inWater) fluids();
    if (!p.inWater && m.y < 0) p.fallDistance -= float(m.y);
    if (p.onGround) p.fallDistance = 0;
#endif
    if ((d.y != 0 && p.verticalCollision) || p.horizontalCollision) {
        double restitution = shift() ? 0 : a.bounciness;
        V next = v;
        if (hitX) next.x = -v.x * restitution;
        if (hitZ) next.z = -v.z * restitution;
        if (p.verticalCollision) {
            if (p.onGround)
                restitution = -v.y > gravity() && !shift() && !(ground.flags & NoBounce) ? std::max(restitution,ground.bounce) : 0;
            double compensate = 0, drag = 1;
            if (restitution > 0) {
                double fraction = m.y / v.y;
                compensate = fraction * gravity();
                drag = mth::lerp(fraction,1.0,double(friction(0.98F,a.airDragModifier)));
            }
            next.y = (compensate-v.y)*drag*restitution;
        }
        if (std::isfinite(next.y)) v = next;
    }
    if (!p.flying && !p.fallFlying) {
        const Block& b = here();
        float scale = b.speed;
        if (scale == 1 && !(b.flags & (WaterBlock | BubbleUp | BubbleDown))) scale = below().speed;
        scale = mth::lerp(float(a.movementEfficiency),scale,1.0F);
        v.x *= scale;
        v.z *= scale;
    }
    autoJump(float(pos.x-start.x),float(pos.z-start.z));
}

void PhysicsTick::autoJump(float dx, float dz) const {
    if (!p.autoJumpEnabled || p.autoJumpTime > 0 || !p.onGround || shift() || (rawX == 0 && rawZ == 0) || jumpFactor() < 1) return;
    V from = pos, d{dx,0,dz}, to = from + d;
    float q = float(length2(d));
    if (q <= 0.001F) {
        float x = speed()*rawX, z = speed()*rawZ, s = mth::sin(p.yaw*kDegToRad), c = mth::cos(p.yaw*kDegToRad);
        d = {x*c-z*s,0,z*c+x*s};
        q = float(length2(d));
        if (q <= 0.001F) return;
    }
    float inv = 1.0F/std::sqrt(q), angle = -p.yaw*kDegToRad-kPi, h = -mth::cos(-p.pitch*kDegToRad);
    d = d * inv;
    if (float(mth::sin(angle)*h*d.x + mth::cos(angle)*h*d.z) < -0.15F) return;
    int x = mth::floor(pos.x), z = mth::floor(pos.z), top = mth::floor(p.bounds().max.y);
    if (!shape(x,top,z).empty() || !shape(x,top+1,z).empty()) return;
    float maxUp = 1.2F + float(p.effects.jumpBoost)*0.75F, w = width(p);
    to = to + d * std::max(speed()*7.0F,1.0F/inv);
    B area = inflate(span(from,to+V{0,height(p,p.pose),0}),w,0,w);
    from.y += 0.51F;
    to.y += 0.51F;
    V side = V{-d.z,0,d.x} * (w*0.5F);
    for (B obstacle : collisions(area,false)) {
        if (!intersects(obstacle,span(from-side,to-side)) && !intersects(obstacle,span(from+side,to+side))) continue;
        V center = obstacle.min + (obstacle.max-obstacle.min)*0.5;
        float high = float(obstacle.max.y);
        for (int i=1; float(i)<maxUp; ++i) {
            int y = mth::floor(center.y)+i;
            auto above = shape(mth::floor(center.x),y,mth::floor(center.z));
            if (!above.empty()) {
                double peak = above.front().max.y;
                for (B part : above) peak = std::max(peak,part.max.y);
                high = float(peak-y)+float(y);
                if (high-pos.y > maxUp) return;
            }
            if (i>1 && !shape(x,top+i,z).empty()) return;
        }
        float dy = float(high-pos.y);
        if (dy > 0.5F && dy <= maxUp) p.autoJumpTime = 1;
        break;
    }
}

void PhysicsTick::fluids() {
    B box = inflate(p.bounds(),-0.001,-0.001,-0.001);
    int x0 = mth::floor(box.min.x), x1 = int(std::ceil(box.max.x))-1;
    int y0 = mth::floor(box.min.y), y1 = int(std::ceil(box.max.y))-1;
    int z0 = mth::floor(box.min.z), z1 = int(std::ceil(box.max.z))-1;
    water = lava = 0;
#if MC >= 260400
    const bool before = p.inWater || p.inLava;  // 앞 틱에 닿았던 유체는 한 틱 더 남아 0 을 더한다 (-0 이 0 이 된다)
    p.eyesHot = false;
#endif
    p.inWater = p.inLava = p.eyesWet = false;
    for (int x=x0-1; x<=x1+1; ++x) for (int z=z0-1; z<=z1+1; ++z)
        if (!world.loaded(x,z)) {
#if MC >= 260400
            if (before && !p.flying) p.addVelocity({});
#endif
            return;
        }
    double eye = pos.y + eyeHeight(p);
    constexpr int dx[] = {0,1,0,-1}, dz[] = {-1,0,1,0};
    V sum[3]{};
    int count[3]{};
    // 얕은 물에서는 지금까지 본 최고 수위가 유속에 곱해져 순서가 중요하다.
    for (int x=x0; x<=x1; ++x) for (int y=y0; y<=y1; ++y) for (int z=z0; z<=z1; ++z) {
        const Block& s = at(x,y,z);
        int f = s.fluid;
        if (!f) continue;
        const Block& above = at(x,y+1,z);
        double top = double(y) + (above.fluid == f ? 1.0F : s.height);
        if (top < box.min.y) continue;
        double& depth = f == 1 ? water : lava;
        depth = std::max(depth,top-pos.y);
        double camera = (s.flags & Source) && (above.faces & 16) ? y+1.0 : top;
        if (f==1 && x==mth::floor(pos.x) && z==mth::floor(pos.z) && eye>=y && eye<=camera) p.eyesWet = true;
#if MC >= 260400
        if (f==2 && x==mth::floor(pos.x) && z==mth::floor(pos.z) && eye>=y && eye<=camera) p.eyesHot = true;
        if (f==1) p.waterTop = float(y) + (above.fluid == f ? 1.0F : s.height);
#endif
        if (p.flying) continue;
        V flow{};
        bool down = false;
        for (int i=0; i<4; ++i) {
            int nx = x+dx[i], nz = z+dz[i];
            const Block& n = at(nx,y,nz);
            if (s.flags & FallingFluid) {
                auto solid = [&](const Block& b) { return b.fluid != f && (b.faces & (1<<i)); };
                down = down || solid(n) || solid(at(nx,y+1,nz));
            }
            float d = 0;
            if (n.fluid == f) d = s.height - n.height;
            else if (!n.fluid && !(n.flags & FlowBarrier)) {
                const Block& low = at(nx,y-1,nz);
                if (low.fluid == f) d = s.height - (low.height - 0.8888889F);
            }
            flow.x += float(dx[i])*d;
            flow.z += float(dz[i])*d;
        }
        if (down) flow = normalize(flow) + V{0,-6,0};
        flow = normalize(flow);
        sum[f] = sum[f] + (depth < 0.4 ? flow*depth : flow);
        ++count[f];
    }
    p.inWater = water > 0;
    p.inLava = lava > 0;
#if MC >= 260400  // EntityFluidInteraction.applyCurrentsTo: 두 유체의 물살을 더한 다음 한 번 민다
    if (p.flying || !(before || p.inWater || p.inLava)) return;
    V impulse{};
    for (int f=1; f<=2; ++f) {
        if (!count[f] || length2(sum[f]) < 1e-5F) continue;
        const double k = f==1 ? 0.014 : world.fastLava() ? 0.007 : 0.0023333333333333335;
        impulse = impulse + sum[f]*(1.0/count[f])*k;
    }
    constexpr double least = 0.0045000000000000005;
    const double strength = std::sqrt(length2(impulse));
    if (horizontal2(v+impulse) < 9e-6 && strength > 1e-5F && strength < least) impulse = normalize(impulse)*least;
    p.addVelocity(impulse);
#else
    if (p.inWater) p.fallDistance = 0;
    for (int f=1; f<=2; ++f) {
        if (!count[f] || length2(sum[f]) < 1e-5F) continue;
        double k = f==1 ? 0.014 : world.fastLava() ? 0.007 : 0.0023333333333333335;
        V impulse = sum[f]*(1.0/count[f])*k;
        constexpr double minimum = 0.0045000000000000005;
        if (std::abs(v.x)<0.003 && std::abs(v.z)<0.003 && std::sqrt(length2(impulse)) < minimum)
            impulse = normalize(impulse)*minimum;
        p.addVelocity(impulse);
    }
#endif
}

#if MC >= 260400
// VoxelShape.clip: 발의 가운데가 지나간 선이 블록 한 칸에 들어갔나
static bool passes(V from, V to, V cell) {
    const V d = to-from, start = from-cell, in = start+d*0.001;
    if (length2(d) < eps) return false;
    if (in.x >= 0 && in.x < 1 && in.y >= 0 && in.y < 1 && in.z >= 0 && in.z < 1) return true;
    for (auto [i,j,k] : {std::array<Axis,3>{X,Y,Z},std::array<Axis,3>{Y,Z,X},std::array<Axis,3>{Z,X,Y}}) {
        if (std::abs(d.*i) <= eps) continue;
        const double s = ((d.*i < 0 ? 1 : 0)-start.*i)/d.*i, a = start.*j+s*d.*j, b = start.*k+s*d.*k;
        if (s > 0 && s < 1 && a > -eps && a < 1+eps && b > -eps && b < 1+eps) return true;
    }
    return false;
}
#endif

void PhysicsTick::effects(V start, [[maybe_unused]] double lifted) const {
    if (p.spectator) return;
    if (p.onGround && (below(0.2F).flags & Slime) && std::abs(v.y) < 0.1 && !shift()) {
        double k = 0.4 + std::abs(v.y)*0.2;
        v.x *= k;
        v.z *= k;
    }
    // 축별 이동 경로에서 같은 블록이 여러 번 나타나도 한 번만 작용한다.
    std::vector<std::array<int,3>> visited;
    int remaining = 16;
#if MC >= 260400
    bool splashed = false;  // 움직이는 동안 물을 스쳤다 (EntityFluidInteraction.visitedFluidDuringMovement)
    const double dropped = lifted + (pos.y-start.y);
#endif
    auto scan = [&](V from, V to) {
        constexpr double inset = 1e-5F;
        B target = inflate(boundsAt(p,to,p.pose),-inset,-inset,-inset);
        V travel = to-from;
        bool tiny = length2(travel) < 1e-5F*1e-5F;
        B path = tiny ? target : expand(target,travel*(-1));
        bool far = length2(travel) > (1-inset)*(1-inset);
        auto apply = [&](int x,int y,int z) {
            const Block& b = at(x,y,z);
            if (!(b.flags & (Web|Berry|Powder|Honey|BubbleDown|BubbleUp|(MC >= 260400 ? FallReset : 0))) && (MC < 260400 || b.fluid != 1)) return;
            std::array<int,3> loc{x,y,z};
            if (std::find(visited.begin(),visited.end(),loc) != visited.end()) return;
            visited.push_back(loc);
#if MC >= 260400
            if (b.fluid == 1 && std::min(from.y,to.y)+eps < y+double(at(x,y+1,z).fluid == 1 ? 1.0F : b.height)) splashed = true;
            if ((b.flags & FallReset) && passes(from,to,{double(x),double(y),double(z)})) p.fallDistance = 0;
#endif
            if (b.flags & Powder) {
                auto snow = shape(x,y,z);
                if (!snow.empty() && !intersects(path,snow.front())) return;
                p.inPowderSnow = true;
            }
            if (!p.flying && (b.flags & (Web|Berry|Powder)) && (!(b.flags & Powder) || (here().flags & Powder))) {
                p.stuck = (b.flags & Web) && p.effects.weaving ? V{0.5,0.25,0.5} : V{b.stuckXZ,b.stuckY,b.stuckXZ};
                p.fallDistance = 0;
            }
            if ((b.flags & Honey) && !p.onGround && pos.y <= y+0.9375-eps) {
                double speedY = v.y/0.98F+0.08;
                double dist = std::max(std::abs(x+0.5-pos.x),std::abs(z+0.5-pos.z));
                if (speedY < -0.08 && dist+eps > 0.4375+width(p)/2) {
                    if (speedY < -0.13) {
                        v.x *= -0.05/speedY;
                        v.z *= -0.05/speedY;
                    }
                    v.y = (-0.05-0.08)*0.98F;
                    p.fallDistance = 0;
                }
            }
            if (!p.flying && (b.flags & (BubbleUp|BubbleDown)) &&
                (far || intersects(target,{{double(x),double(y),double(z)},{x+1.0,y+1.0,z+1.0}}))) {
                const Block& above = at(x,y+1,z);
                bool open = !above.shape && !above.fluid;
                if (b.flags & BubbleDown) v.y = std::max(open ? -0.9 : -0.3,v.y-0.03);
                else v.y = std::min(open ? 1.8 : 0.7,v.y+(open ? 0.1 : 0.06));
                if (!open) p.fallDistance = 0;
            }
        };
        auto visit = [&](Axis axis, auto fn) {
            int lo = mth::floor(path.min.*axis), hi = mth::floor(path.max.*axis);
            for (int n=0; n<=hi-lo; ++n) fn(travel.*axis < 0 ? hi-n : lo+n);
        };
        if (tiny) {
            visit(Z,[&](int z){ visit(Y,[&](int y){ visit(X,[&](int x){ apply(x,y,z); }); }); });
            return;
        }
        const auto axes = order(travel);
        V cursor{};
        for (Axis j : axes) {
            if (!(travel.*j)) continue;
            double& edge = travel.*j > 0 ? path.max.*j : path.min.*j;
            double begin = edge - travel.*j;
            int steps = std::abs(mth::floor(edge) - mth::floor(begin));
            if (steps >= remaining) edge = begin + std::copysign(double(remaining-1),travel.*j);
            remaining = std::max(0,remaining-steps);
        }
        visit(Y,[&](int y) {
            visit(axes[1],[&](int n) {
                cursor.*axes[1] = n;
                visit(axes[2],[&](int k) {
                    cursor.*axes[2] = k;
                    apply(int(cursor.x),y,int(cursor.z));
                });
            });
        });
    };
    if (p.spinLift) scan(p.spinStart,start);
    V delta = pos-start;
    if (length2(delta) == 0) scan(pos,pos);
    for (Axis j : order(requested)) {
        if (delta.*j == 0 || !remaining) continue;
        V to = start;
        to.*j += delta.*j;
        scan(start,to);
        start = to;
    }
    if (!remaining) scan(pos,pos);
#if MC >= 260400  // Entity.updateFallDistanceAndCheckFallDamage: 물은 0 배, 용암은 반
    if (dropped < 0) p.fallDistance -= dropped;
    p.fallDistance *= splashed || p.inWater ? 0.0F : p.inLava ? 0.5F : 1.0F;
    if (p.onGround) p.landed = std::max(p.landed,p.fallDistance), p.fallDistance = 0;
#endif
}

void PhysicsTick::jump() const {
    float power = float(a.jumpStrength)*jumpFactor() + 0.1F*float(p.effects.jumpBoost);
    if (power <= 1e-5F) return;
    v.y = std::max(double(power),v.y);
    if (p.sprinting) {
        float angle = p.yaw*kDegToRad;
        p.addVelocity({-mth::sin(angle)*0.2,0,mth::cos(angle)*0.2});
    }
}

void PhysicsTick::keys(std::uint8_t input) {
    if (p.sprintTrigger) --p.sprintTrigger;
    bool prevShift = shift(), prevJump = jumping(), prevForward = (p.input & 3) == P::Forward;
    auto fit = [&](int pose) { return free(inflate(boundsAt(p,pos,pose),-eps,-eps,-eps)); };
    p.crouching = !p.passenger && !p.flying && !p.swimming && fit(P::Crouching) && (prevShift || !fit(P::Standing));
    p.input = input;
    bool automatic = p.autoJumpTime > 0;
    if (automatic) {
        --p.autoJumpTime;
        p.input |= P::Jump;
    }
    if (!p.spectator && !p.passenger) escape();
    rawX = float(bool(input & P::Left)) - float(bool(input & P::Right));
    rawZ = float(bool(input & P::Forward)) - float(bool(input & P::Backward));
    float distance = std::sqrt(rawX*rawX + rawZ*rawZ);
    if (distance > 0) {
        rawX /= distance;
        rawZ /= distance;
    }
    bool slow = p.crouching || (!swims() && (p.pose == P::Swimming || (!p.fallFlying && p.pose == P::FallFlying)));
    bool usingSlow = p.usingItem && !p.canSprintUsingItem;
    bool enough = !p.effects.blindness && (p.passenger ? p.vehicleSprint : p.food > 6 || p.mayFly);
    bool canRun = enough && (p.flying || !p.inWater || p.underWater);
    bool ahead = rawZ > 1e-5F;
    if (prevShift || (usingSlow && !p.passenger) || (input & P::Backward)) p.sprintTrigger = 0;
    if (!p.sprinting && ahead && canRun && !usingSlow && (dives() || (!p.fallFlying && !slow))) {
        if (!prevForward) {
            if (p.sprintTrigger > 0) p.sprinting = true;
            else p.sprintTrigger = p.sprintWindow;
        }
        if (input & P::Sprint) p.sprinting = true;
    }
    if (p.sprinting) {
        if (p.swimming) p.sprinting = enough && swims() && (ahead || p.onGround || shift());
        else p.sprinting = canRun && ahead && (!p.horizontalCollision || p.minorHorizontalCollision);
    }

    if (p.passenger) return;
    bool toggled = false;
    if (p.mayFly) {
        if (p.alwaysFlies) {
            if (!p.flying) p.flying = toggled = true;
        } else if (!prevJump && jumping() && !automatic) {
            if (!p.flightTrigger) p.flightTrigger = 7;
            else if (!p.swimming) {
                p.flying = !p.flying;
                if (p.flying && p.onGround) jump();
                toggled = true;
                p.flightTrigger = 0;
            }
        }
        if (toggled) emit(Event::Abilities);
    }
    if (jumping() && !toggled && !prevJump && !climbing() && !p.fallFlying && p.glider && !p.flying &&
        !p.onGround && !p.effects.levitation && !p.inWater && !p.inLava) {
        p.fallFlying = true;
        emit(Event::StartFallFlying);
    }
    if (p.inWater && shift() && !p.flying) p.addVelocity({0,-0.04F,0});
    if (p.flying && p.controlledCamera && jumping() != shift()) p.addVelocity({0,(jumping() ? 1 : -1)*p.flySpeed*3.0F,0});

    if (p.flightTrigger) --p.flightTrigger;
    if (p.flying) p.fallDistance = 0;
    if (p.jumpDelay) --p.jumpDelay;
    if (horizontal2(v) < 9e-6) v.x = v.z = 0;
    if (std::abs(v.y) < 0.003) v.y = 0;

    // 먼저 정규화 뒤 감속하고, 마지막에 단위 정사각형까지 늘린다.
    if (!p.controlledCamera) rawX = rawZ = 0;
    left = rawX * 0.98F;
    forward = rawZ * 0.98F;
    if (p.usingItem) {
        left *= p.useSpeed;
        forward *= p.useSpeed;
    }
    if (slow) {
        left *= float(a.sneakingSpeed);
        forward *= float(a.sneakingSpeed);
    }
    float len = std::sqrt(left*left+forward*forward);
    if (len > 0) {
        float inv = 1.0F/len;
        left *= inv;
        forward *= inv;
        float x = std::abs(left), z = std::abs(forward);
        float tan = z > x ? x/z : z/x;
        float adjusted = std::min(len*std::sqrt(1.0F+tan*tan),1.0F);
        left *= adjusted;
        forward *= adjusted;
    }

    if (!p.controlledCamera || !jumping() || p.flying) p.jumpDelay = 0;
    else {
        double depth = p.inLava ? lava : water, threshold = eyeHeight(p) < 0.4 ? 0 : 0.4;
        bool wet = p.inWater && depth > 0;
        // 26.4 는 두 유체 가운데 깊은 쪽만 보면 된다 (EntityFluidInteraction.getFluidsToJumpIn)
        if (MC >= 260400 ? std::max(water,lava) > (p.onGround ? threshold : 0) : (wet && (!p.onGround || depth > threshold)) || (p.inLava && (!p.onGround || lava > threshold)))
            p.addVelocity({0,0.04F,0});
        else if ((p.onGround || (MC < 260400 && wet && depth <= threshold)) && !p.jumpDelay) {
            jump();
            p.jumpDelay = 10;
        }
    }
}

void PhysicsTick::relative(float acceleration) const {
    V input{left,0,forward};
    double len = length2(input);
    if (len < eps) {
        p.addVelocity({});
        return;
    }
    V motion = (len > 1 ? normalize(input) : input) * acceleration;
    float s = mth::sin(p.yaw*kDegToRad), c = mth::cos(p.yaw*kDegToRad);
    p.addVelocity({motion.x*c-motion.z*s,0,motion.z*c+motion.x*s});
}

void PhysicsTick::air() {
    int x = p.supported ? p.supportX : mth::floor(pos.x), z = p.supported ? p.supportZ : mth::floor(pos.z);
    float f = p.onGround ? friction(below().friction,a.frictionModifier) : 1;
    float acceleration = p.flying ? p.flySpeed*(p.sprinting ? 2 : 1) : p.sprinting ? 0.025999999F : 0.02F;
    if (p.onGround) acceleration = f > 0.6 ? speed()*(0.21600002F/(f*f*f)) : speed();
    relative(acceleration);
    if (climbing()) {
        p.fallDistance = 0;
        constexpr double cap = 0.15F;
        v.x = std::clamp(v.x,-cap,cap);
        v.z = std::clamp(v.z,-cap,cap);
        v.y = std::max(v.y,-cap);
        if (v.y < 0 && !(here().flags & Scaffold) && shift()) v.y = 0;
    }
    move(v);
    double y = v.y;
    if ((p.horizontalCollision || jumping()) && (climbing() || (wasPowder && p.leatherBoots))) y = 0.2;
    if (p.effects.levitation) y += (0.05*p.effects.levitation-y)*0.2;
    else if (world.loaded(x,z)) y -= gravity();
    else y = pos.y > world.minY() ? -0.1 : 0.0;
    float drag = f*friction(0.91F,a.airDragModifier);
    v = {v.x*drag,y*friction(0.98F,a.airDragModifier),v.z*drag};
}

void PhysicsTick::liquid() {
    bool falling = v.y <= 0, swimmingInWater = p.inWater;
    double startY = pos.y, g = gravity();
    float drag = p.sprinting ? 0.9F : 0.8F, acceleration = 0.02F;
    if (swimmingInWater) {
        float efficiency = float(a.waterMovementEfficiency);
        if (!p.onGround) efficiency *= 0.5F;
        if (efficiency > 0) {
            drag += (0.54600006F-drag)*efficiency;
            acceleration += (speed()-acceleration)*efficiency;
        }
        if (p.effects.dolphinsGrace) drag = 0.96F;
    }
    relative(acceleration);
    move(v);
    if (swimmingInWater && p.horizontalCollision && climbing()) v.y = 0.2;
    if (swimmingInWater || lava <= (eyeHeight(p) < 0.4 ? 0.0 : 0.4)) {
        double f = swimmingInWater ? drag : 0.5;
        v = {v.x*f,v.y*0.8F,v.z*f};
        if (g != 0 && !p.sprinting)
            v.y = falling && std::abs(v.y-0.005) >= 0.003 && std::abs(v.y-g/16) < 0.003 ? -0.003 : v.y-g/16;
    } else v = v*0.5;
    if (!swimmingInWater && g != 0) p.addVelocity({0,-g/4,0});
    if (p.horizontalCollision && (MC < 260400 || jumping() || p.swimming)) {  // 26.4: 뛰거나 헤엄칠 때만 물가로 올라선다 (LivingEntity.jumpOutOfFluid)
        B test = moved(p.bounds(),{v.x,v.y+0.6F-pos.y+startY,v.z});
        if (!free(test)) return;
        for (int x=mth::floor(test.min.x); x<=mth::floor(test.max.x); ++x)
        for (int y=mth::floor(test.min.y); y<=mth::floor(test.max.y); ++y)
        for (int z=mth::floor(test.min.z); z<=mth::floor(test.max.z); ++z)
            if (at(x,y,z).fluid) return;
        v.y = 0.3F;
    }
}

void PhysicsTick::glide() {
    if (climbing()) {
        air();
        p.fallFlying = false;
        return;
    }
    V facing = look(p);
    float lean = p.pitch*kDegToRad;
    double flat = std::sqrt(horizontal2(facing)), momentum = std::sqrt(horizontal2(v));
    double cosine = std::cos(double(lean)), lift = cosine*cosine;
    p.addVelocity({0,gravity()*(-1.0+lift*0.75),0});
    if (flat > 0) {
        if (v.y < 0) {
            double d = v.y*(-0.1)*lift;
            p.addVelocity({facing.x*d/flat,d,facing.z*d/flat});
        }
        if (lean < 0) {
            double d = momentum*(-mth::sin(lean))*0.04;
            p.addVelocity({-facing.x*d/flat,d*3.2,-facing.z*d/flat});
        }
        p.addVelocity({(facing.x/flat*momentum-v.x)*0.1,0,(facing.z/flat*momentum-v.z)*0.1});
    }
    v = {v.x*0.99F,v.y*0.98F,v.z*0.99F};
    move(v);
}

void PlayerPhysics::riptide(const PhysicsWorld& world, float strength) {
    if (strength <= 0) return;
    float tilt = pitch*kDegToRad, angle = yaw*kDegToRad;
    float x = -mth::sin(angle)*mth::cos(tilt), y = -mth::sin(tilt), z = mth::cos(angle)*mth::cos(tilt);
    float mul = strength/std::sqrt(x*x+y*y+z*z);
    addVelocity({x*mul,y*mul,z*mul});
    spinTicks = 20;
    if (onGround) {
        spinStart = position;
        spinLift = true;
        PhysicsTick(*this,world).move({0,1.1999999F,0});
#if MC >= 260400
        lifted += position.y-spinStart.y;
#endif
    }
}

void PlayerPhysics::displace(const PhysicsWorld& world, PhysicsVec delta, bool piston) {
    PhysicsTick step(*this,world);
    const V from = position;
    step.move(delta,true,piston);
    if (piston) step.effects(from);
#if MC >= 260400
    else lifted += position.y-from.y;
#endif
}

std::vector<PhysicsBox> PlayerPhysics::around(const PhysicsWorld& world, double reach) const {
    PlayerPhysics copy = *this;  // PhysicsTick 은 몸을 고치기도 한다
    return PhysicsTick(copy, world).collisions(inflate(bounds(), reach, reach, reach), false);
}

bool PlayerPhysics::climbing(const PhysicsWorld& world) {
    return PhysicsTick(*this,world).climbing();
}

void PlayerPhysics::push(const PhysicsWorld& world, double otherX, double otherZ) {
    if (spectator || climbing(world)) return;
    double x = position.x-otherX, z = position.z-otherZ, dist = std::max(std::abs(x),std::abs(z));
    if (dist < 0.01F) return;
    double d = std::sqrt(dist), factor = std::min(1.0/d,1.0);
    addVelocity({x/d*factor*0.05F,0,z/d*factor*0.05F});
}

void PhysicsTick::send() {
    if (p.lastInput != p.input) emit(Event::Input);
    p.lastInput = p.input;
    if (p.passenger) {
        emit(Event::Rot);
        if (!p.driver) return;
    }
    if (p.sprinting != p.lastSprint) {
        emit(p.sprinting ? Event::StartSprint : Event::StopSprint);
        p.lastSprint = p.sprinting;
    }
    if (p.passenger || !p.controlledCamera) return;  // 관전 해제 입력은 내 좌표와 별개다
    ++p.reminder;
    bool changed = length2(pos-p.lastPosition) > 2e-4*2e-4 || p.reminder >= 20;
    bool turned = p.yaw != p.lastYaw || p.pitch != p.lastPitch;
    if (changed) {
        emit(turned ? Event::PosRot : Event::Pos);
        p.lastPosition = pos;
        p.reminder = 0;
    } else if (turned) emit(Event::Rot);
    else if (p.onGround != p.lastGround || p.horizontalCollision != p.lastCollision) emit(Event::Status);
    if (turned) {
        p.lastYaw = p.yaw;
        p.lastPitch = p.pitch;
    }
    p.lastGround = p.onGround;
    p.lastCollision = p.horizontalCollision;
    p.autoJumpEnabled = p.autoJump;
}

void PhysicsTick::run(std::uint8_t input) {
    p.pitch = std::clamp(std::fmod(p.pitch,360.0F),-90.0F,90.0F);
    if (p.passenger) {
        p.onGround = p.swimming = p.fallFlying = p.supported = false;
        p.pose = P::Standing;
        keys(input);
        world.beforeSend(p);
        send();
        return;
    }
    if (p.spectator) p.onGround = false;
    if (p.firstTick || p.spectator) support({});
    p.underWater = p.eyesWet;
    wasPowder = p.inPowderSnow;
    p.inPowderSnow = false;
    fluids();
#if MC >= 260400
    p.swimming = !p.flying && !p.spectator && p.sprinting && (p.swimming ? swims() : dives() && here().fluid && world.swimmable(here().fluid));
#else
    p.swimming = !p.flying && !p.spectator && p.sprinting && (p.swimming ? p.inWater : p.underWater && here().fluid == 1);
    if (!p.firstTick && p.inLava) p.fallDistance *= 0.5;
#endif
    p.firstTick = false;
    keys(input);
    if (p.fallFlying && v.y > -0.5 && p.fallDistance > 1) p.fallDistance = 1;
    if (p.effects.slowFalling || p.effects.levitation) p.fallDistance = 0;
    if (p.swimming) {
        double dy = look(p).y;
        if (dy <= 0 || jumping() || at(mth::floor(pos.x),mth::floor(pos.y+1.0-0.1),mth::floor(pos.z)).fluid)
            p.addVelocity({0,(dy-v.y)*(dy < -0.2 ? 0.085 : 0.06),0});
    }
    V start = pos;
    double oldY = v.y;
    if (!p.flying && (p.inWater || p.inLava)) liquid();
    else if (p.fallFlying) glide();
    else air();
    if (p.flying) v.y = oldY*0.6;
#if MC >= 260400
    p.landed = 0;
    effects(start,p.lifted);
    p.lifted = 0;
#else
    effects(start);
#endif
    p.spinLift = false;
    if (p.spinTicks > 0) {
        --p.spinTicks;
        if (world.spinHit(expand(boundsAt(p,start,p.pose),pos-start))) {
            p.spinTicks = 0;
            v = v*(-0.2);
        } else if (p.horizontalCollision) p.spinTicks = 0;
    }
    for (V other : world.pushers(p.bounds())) p.push(world,other.x,other.z);
    if (p.onGround && p.flying && !p.alwaysFlies) {
        p.flying = false;
        emit(Event::Abilities);
    }
    pos.x = std::clamp(pos.x,-29999999.0,29999999.0);
    pos.z = std::clamp(pos.z,-29999999.0,29999999.0);
    auto fits = [&](int pose) { return free(inflate(boundsAt(p,pos,pose),-eps,-eps,-eps)); };
    if (fits(P::Swimming)) {
        int wanted = p.swimming ? P::Swimming : p.fallFlying ? P::FallFlying : p.autoSpinAttack ? P::SpinAttack :
                     shift() && !p.flying ? P::Crouching : P::Standing;
        p.pose = p.spectator || fits(wanted) ? wanted : fits(P::Crouching) ? P::Crouching : P::Swimming;
    }
    world.beforeSend(p);
    send();
}

std::vector<PhysicsEvent> PlayerPhysics::tick(const PhysicsWorld& world, std::uint8_t keys) {
    PhysicsTick step(*this,world);
    step.run(keys);
    return std::move(step.events);
}

}  // namespace mc
