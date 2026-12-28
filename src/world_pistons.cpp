#include "world.h"
#include "physics.h"
#include "gen/pistons.h"

#include <algorithm>
#include <cmath>

namespace mc {
namespace {
using B = PhysicsBox;
using V = PhysicsVec;
using namespace piston;

BlockPos relative(BlockPos p, int d, int n = 1) {
    return {p.x + n*kSteps[d][0], p.y + n*kSteps[d][1], p.z + n*kSteps[d][2]};
}
bool same(BlockPos a, BlockPos b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
bool sticky(int s) { return s == slime || s == honey; }
bool joins(int s, int t) { return s == t || !sticky(t); }

// 피스톤은 블록 갱신보다 먼저 온 사건으로 블록 엔티티를 만든다. 옆으로 붙은 줄도 같은 순서로 민다.
struct Resolver {
    const World& world;
    const Blocks& blocks;
    BlockPos base;
    int dir, count = 0;
    BlockPos line[12]{};

    int at(BlockPos p) const { return world.block(p.x,p.y,p.z); }
    bool canMove(BlockPos p, int s, int from, bool destroy) const {
        const auto& dim = world.dimension();
        if (p.y < dim.minY + (dir == 0) || p.y >= dim.minY + dim.height - (dir == 1)) return false;
        for (const auto& type : parts) for (const auto& a : type) {
            if (s == a.base) return true;
            if (s == a.extended) return false;
        }
        if (blocks.type(s).destroyTime == -1) return false;
        switch (reaction[blocks[s].block]) {
            case IMMOVEABLE: return false;
            case PUSH: return dir == from;
            case POPPED: return destroy;
            default: return !blocks.type(s).hasBlockEntity;
        }
    }
    int index(BlockPos p) const {
        for (int i = 0; i < count; ++i) if (same(line[i],p)) return i;
        return count;
    }
    bool add(BlockPos p, int from) {
        int s = at(p);
        if (!s || same(p,base) || index(p) != count || !canMove(p,s,from,false)) return true;
        int back = 0, start = count;
        while (sticky(s)) {
            const BlockPos prev = relative(p,dir,-back-1);
            const int t = at(prev);
            if (!t || same(prev,base) || !joins(s,t) || !canMove(prev,t,opposite(dir),false)) break;
            if (++back + count >= 12) return false;
            s = t;
        }
        for (int i = -back; ; ++i) {
            const BlockPos cell = relative(p,dir,i);
            if (i > 0) {
                const int hit = index(cell);
                if (hit < start) {
                    std::rotate(line+hit,line+start,line+count);
                    for (int j = 0; j <= hit + count - start; ++j) if (!branches(line[j])) return false;
                    return true;
                }
                s = at(cell);
                if (blocks[s].is(BlockFacts::Air)) return true;
                if (same(cell,base) || !canMove(cell,s,dir,true)) return false;
                if (reaction[blocks[s].block] == POPPED) return true;  // 도착 칸에 이동 블록을 바로 덮는다
            }
            if (count == 12) return false;
            line[count++] = cell;
        }
    }
    bool branches(BlockPos p) {
        const int s = at(p);
        if (sticky(s)) for (int d = 0; d < 6; ++d) if (d/2 != dir/2) {
            const BlockPos next = relative(p,d);
            if (joins(s,at(next)) && !add(next,d)) return false;
        }
        return true;
    }
    bool resolve(BlockPos p, int facing) {
        const int s = at(p);
        if (blocks[s].is(BlockFacts::Air)) return true;
        if (!canMove(p,s,facing,false)) return dir == facing && reaction[blocks[s].block] == POPPED;
        if (!add(p,dir)) return false;
        for (int i = 0; i < count; ++i) if (!branches(line[i])) return false;
        return true;
    }
};

V origin(BlockPos p, const PistonMotion& m) {
    const auto& step = kSteps[m.direction()];
    const double offset = std::min(2,m.age) * 0.5 - 1;
    return {p.x + step[0]*offset, p.y + step[1]*offset, p.z + step[2]*offset};
}
B translated(const Box& b, V v) {
    return {{v.x+b.min[0],v.y+b.min[1],v.z+b.min[2]}, {v.x+b.max[0],v.y+b.max[1],v.z+b.max[2]}};
}
bool overlaps(B a, B b) {
    return a.max.x > b.min.x && a.min.x < b.max.x && a.max.y > b.min.y && a.min.y < b.max.y && a.max.z > b.min.z && a.min.z < b.max.z;
}
}  // namespace

void World::pistonEvent(BlockPos pos, int action, int param, bool stickyBase) {
    const int base = block(pos.x,pos.y,pos.z);
    int facing = 0;
    for (; facing < 6; ++facing) {
        const auto& part = parts[stickyBase][facing];
        if (base == part.base || base == part.extended) break;
    }
    if (facing == 6 || action < 0 || action > 2) return;
    const bool extend = action == 0;
    const auto& part = parts[stickyBase][facing];
    const BlockPos arm = relative(pos,facing), front = relative(arm,facing);
    Resolver resolver{*this,blocks,pos,extend ? facing : opposite(facing)};
    const auto place = [&](BlockPos p, int state, bool source) {
        Chunk* c = chunk(p.x >> 4,p.z >> 4);
        if (!c || p.y < dim.minY || p.y >= dim.minY + dim.height) return;
        setBlock(p,parts[source && stickyBase][facing].moving);
        BlockEntity& e = c->entities[entityKey(p)];
        e.pos = p;
        e.type = pistonType;
        load(e,{});
        e.piston = {state,facing,extend,source};
        pistons.emplace_back(p,e.revision);
    };
    if (!extend) {
        if (const auto* e = blockEntity(arm); e && e->piston.state) setBlock(arm,e->piston.source ? 0 : e->piston.state);
        place(pos,parts[stickyBase][(param & 7) % 6].base,true);
        if (stickyBase) {
            if (const auto* e = blockEntity(front); e && e->piston.extending && e->piston.facing == facing) {
                setBlock(front,e->piston.source ? 0 : e->piston.state);
                return;
            }
        }
        setBlock(arm,0);
        if (!stickyBase || action != 1 || !resolver.resolve(front,facing)) return;
    } else if (!resolver.resolve(arm,facing)) return;

    for (int i = resolver.count-1; i >= 0; --i) {
        const BlockPos p = resolver.line[i];
        place(relative(p,resolver.dir),resolver.at(p),false);
    }
    for (int i = 0; i < resolver.count; ++i) {
        const BlockPos p = resolver.line[i];
        if ((extend && same(p,arm)) || resolver.index(relative(p,resolver.dir,-1)) < resolver.count) continue;
        setBlock(p,0);
    }
    if (extend) {
        place(arm,part.head,true);
        setBlock(pos,part.extended);
    }
}

std::vector<PhysicsBox> PistonMotion::shape(const Blocks& blocks, BlockPos p, int noClip) const {
    std::vector<B> result;
    const auto append = [&](int s, V at) {
        for (const Box& b : blocks.shape(blocks[s].collision)) result.push_back(translated(b,at));
    };
    const auto& part = parts[0][facing];
    if (source && !extending) append(part.extended,{double(p.x),double(p.y),double(p.z)});
    if (age >= 2 || direction() != noClip) {
        append(source ? (extending != (age >= 2) ? part.shortHead : part.head) : state,origin(p,*this));
    } else if (!result.empty()) {
        // 축을 접을 때 이미 받침 안에 있으면 VoxelShape는 다음 내부 격자면에서 막는다.
        const auto axis = facing < 2 ? &V::y : facing < 4 ? &V::z : &V::x;
        const B base = result.front();
        const double step = (base.max.*axis - base.min.*axis) / 3;
        result.resize(3,base);
        for (int i = 0; i < 3; ++i) {
            result[i].min.*axis = base.min.*axis + i*step;
            result[i].max.*axis = base.min.*axis + (i+1)*step;
        }
    }
    return result;
}

std::vector<PhysicsBox> World::pistonShape(BlockPos p) const {
    const auto* e = blockEntity(p);
    return e && e->piston.state ? e->piston.shape(blocks,p,pistonNoClip) : std::vector<B>{};
}

void PistonMotion::push(const Blocks& blocks, BlockPos pos, PlayerPhysics& player, const PhysicsWorld& scene, V& total) const {
    const V o = origin(pos,*this);
    const B body = player.bounds();
    if (!overlaps(body,{{o.x-1,o.y-1,o.z-1},{o.x+2,o.y+2,o.z+2}})) return;
    const int d = direction(), sign = (d & 1) ? 1 : -1;
    const auto axis = d < 2 ? &V::y : d < 4 ? &V::z : &V::x;
    const auto move = [&](double amount) {
        // 여러 칸이 한꺼번에 닿아도 한 축에서 한 틱에 0.51칸까지만 움직인다.
        const double next = std::clamp(total.*axis + amount*sign,-0.51,0.51);
        V delta{};
        delta.*axis = next - total.*axis;
        total.*axis = next;
        if (std::abs(delta.*axis) > 1e-5F) player.displace(scene,delta,true);
    };
    const auto& part = parts[0][facing];
    const int s = source && !extending ? (age ? part.shortHead : part.head) : state;
    double penetration = 0, top = 0;
    for (const auto& box : blocks.shape(blocks[s].collision)) {
        B swept = translated(box,o);
        top = std::max(top,swept.max.y);
        double& lead = sign > 0 ? swept.max.*axis : swept.min.*axis;
        double& tail = sign > 0 ? swept.min.*axis : swept.max.*axis;
        const double start = lead;
        lead += sign * 0.5;
        if (state == slime && overlaps(swept,body)) player.velocity.*axis = sign;
        tail = start;
        if (overlaps(swept,body))
            penetration = std::max(penetration,sign > 0 ? lead - body.min.*axis : body.max.*axis - lead);
    }
    if (penetration > 0) {
        move(std::min(0.5,penetration) + 0.01);
        if (source && !extending) {
            const B base{{double(pos.x),double(pos.y),double(pos.z)},{pos.x+1.,pos.y+1.,pos.z+1.}};
            const B now = player.bounds();
            if (overlaps(now,base)) {
                const double amount = sign > 0 ? now.max.*axis - base.min.*axis : base.max.*axis - now.min.*axis;
                if (amount - 1 < 0.01) move(-(std::min(0.5,amount+0.01)+0.01));
            }
        }
    }
    if (state == honey && d >= 2 && player.onGround && overlaps(player.bounds(),{{o.x,top,o.z},{o.x+1,o.y+1.5000010000000001,o.z+1}})) {
        const V at = player.position;
        if (player.supportedBy(pos.x,pos.y,pos.z) || (at.x >= o.x && at.x <= o.x+1 && at.z >= o.z && at.z <= o.z+1)) move(0.5);
    }
}

void World::tickPistons(PlayerPhysics* player, const PhysicsWorld* scene) {
    if (pistons.empty()) return;
    V total{};
    std::size_t kept = 0;
    for (const auto& [pos,revision] : pistons) {
        Chunk* c = chunk(pos.x >> 4,pos.z >> 4);
        if (!c) continue;
        const auto it = c->entities.find(entityKey(pos));
        if (it == c->entities.end() || it->second.revision != revision) continue;
        auto& m = it->second.piston;
        if (m.age >= 7) {
            setBlock(pos,m.state);
            continue;
        }
        if (m.age < 2 && player && scene && !player->spectator) {
            pistonNoClip = m.direction();
            m.push(blocks,pos,*player,*scene,total);
            pistonNoClip = -1;
        }
        ++m.age;
        pistons[kept++] = {pos,revision};
    }
    pistons.resize(kept);
}
}  // namespace mc
