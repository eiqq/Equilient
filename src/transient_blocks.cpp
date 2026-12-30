#include "transient_blocks.h"

#include "gen/packet_ids.h"
#include "model_drawer.h"
#include "weather.h"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace mc {

bool TransientBlocks::handle(int packet, Reader r, std::int64_t nowNs) {
    if (packet != packets::play_in::ADD_TRANSIENT_BLOCK) return false;
    const auto packed = r.i64();
    const int state = r.varint();
    // 같은 자리를 덮어써도 순서는 그대로다. 섹션 제거가 이 순서에 의존한다.
    auto it = std::find_if(live.begin(), live.end(), [packed](const Tile& t) { return World::packed(t.pos) == packed; });
    auto& tile = it == live.end() ? live.emplace_back() : *it;
    tile.pos = World::unpacked(packed);
    tile.state = state;
    tile.created = nowNs;
    tile.expires = -1;
    tile.options = -1;
    return true;
}

void TransientBlocks::rebuilt(SectionPos section, std::int64_t startedNs) {
    if (!live.empty()) removals.push_back({section.node(),startedNs});
}

void TransientBlocks::clear() {
    live.clear();
    removals.clear();
    parts.clear();
}

void TransientBlocks::prepare(const World& world, std::int64_t nowMs) {
    // 수명은 패킷 도착이 아니라 첫 추출부터 센다.
    for (Tile& t : live) if (t.expires < 0) {
        t.biome = world.biome(t.pos.x,t.pos.y,t.pos.z);
        t.expires = nowMs + 1000;
    }
    for (const auto& r : removals) {
        for (auto& t : live) {
            if (!t.expires) continue;
            if (t.created > r.start) break;
            if (SectionPos{t.pos.x>>4,t.pos.y>>4,t.pos.z>>4}.node() == r.node) t.expires = 0;
        }
    }
    removals.clear();
    live.erase(std::remove_if(live.begin(),live.end(),[nowMs](const Tile& t) { return nowMs >= t.expires; }),live.end());
}

namespace {
int tintOf(const std::vector<TintSource>& tints, int index, const BiomeTint* biome, BlockPos p) {
    if (unsigned(index) >= tints.size()) return -1;
    const auto source = tints[index];
    if (source.kind == TintSource::Constant) return source.value;
    if (!biome) return -1;
    if (source.kind == TintSource::Water) return biome->water;
    if (source.kind == TintSource::Foliage) return biome->foliage;
    if (source.kind == TintSource::DryFoliage) return biome->dryFoliage;
    if (biome->grassModifier == BiomeTint::Swamp)
        return climate::biomeNoise(p.x*0.0225,p.z*0.0225) < -0.1 ? -11766212 : -9801671;
    if (biome->grassModifier == BiomeTint::DarkForest) return int(0xff000000u | unsigned(((biome->grass & 16711422)+2634762)>>1));
    return biome->grass;
}

int hueOf(const World& world, const Blocks& blocks, int state, int index, const BiomeTint* biome, BlockPos p) {
    const auto& f = blocks[state];
    if (const BlockDye dye = world.dyes ? (*world.dyes)[std::size_t(state)] : BlockDye{}; dye.color) return dye.whole || blocks.tinted(f,index) ? int(dye.color) : -1;
    return tintOf(blocks.tints(f.tint),index,biome,p);
}

int blend(int a, int b, int c, int center) {
    if ((center >> 20 & 15) > 2 || (center >> 4 & 15) > 2) {
        for (int* n : {&a,&b,&c}) {
            if (!*n) *n = center;
            else if (!(*n & 0xf00000)) *n |= center & 0xff0000;
        }
    }
    return (a+b+c+center) >> 2 & 0xff00ff;
}

// MovingBlockRenderState는 바로 이 칸 외에는 모두 공기다. 빛만 실제 월드에서 읽는다.
struct Lighting {
    const Blocks& blocks;
    const BlockFacts& f;
    const std::array<int,27>& light;
    const float* shade;
    bool smooth;

    void quad(BlockVertex* out, const Quad& q, int face, int tint) const {
        static constexpr int step[] = {-3,3,-9,9,-1,1};
        const int d = int(q.direction), axis = d < 2 ? 1 : d < 4 ? 2 : 0;
        const float factor = shade[int(q.shadeDirection.value_or(q.direction))];
        float bound[12] = {32,-32,32,-32,32,-32};
        bool partial = false, cubic = false;
        if (smooth || face == 6) {
            for (int k = 0; k < 3; k++) {
                const int a = (k+2)%3*2;
                for (const auto& v : q.pos) {
                    bound[a] = std::min(bound[a],v[k]);
                    bound[a+1] = std::max(bound[a+1],v[k]);
                }
                if (k != axis && (bound[a] >= 1.e-4f || bound[a+1] <= 0.9999f)) partial = true;
            }
            cubic = bound[d] == bound[d^1] && (f.is(BlockFacts::FullCollision) || ((d&1) ? bound[d] > 0.9999f : bound[d] < 1.e-4f));
            if (partial) for (int i=0;i<6;i++) bound[i+6] = 1-bound[i];
        }
        auto put = [&](int v, float brightness, int coords) {
            const int gray = int(float(int(brightness * 255)) * factor);
            const auto channel = [&](int bit) { return unsigned((tint >> bit & 255) * gray / 255); };
            const auto color = (unsigned(tint) & 0xff000000u) | channel(16) | channel(8)<<8 | channel(0)<<16;
            out[v] = {q.pos[v][0],q.pos[v][1],q.pos[v][2],color,q.uv[v][0],q.uv[v][1],unsigned(lightWithEmission(coords,q.lightEmission))};
        };
        if (!smooth) {
            const int sample = light[13 + (face < 6 ? step[face] : cubic ? step[d] : 0)];
            const int coords = f.is(BlockFacts::Emissive) ? kFullBright : (sample & 0xff0000) | std::max(sample&255,int(f.lightEmission)<<4);
            for (int i=0;i<4;i++) put(i,1.f,coords);
            return;
        }
        const auto& a = blocks.ao[d];
        const int base = 13 + (cubic ? step[d] : 0), center = light[13+step[d]];
        const float dim = (3.f + (cubic ? 1.f : f.shade))*0.25f;
        int coords[4];
        for (int i=0;i<4;i++) {
            const int j = step[a.corners[i >> 1]], k = step[a.corners[i==0 || i==3 ? 3 : 2]];
            coords[i] = blend(light[base+j],light[base+k],light[base+j+k],center);
        }
        for (int v=0;v<4;v++) {
            if (!partial) { put(a.vertex[v],dim,coords[v]); continue; }
            float s = 0, b = 0, sky = 0;
            for (int i=0;i<4;i++) {
                const float weight = bound[a.weights[v][i*2]]*bound[a.weights[v][i*2+1]];
                s += dim*weight;
                b += float(coords[i]&255)*weight;
                sky += float(coords[i]>>16&255)*weight;
            }
            put(a.vertex[v],std::clamp(s,0.f,1.f),(int(b)&255) | (int(sky)&255)<<16);
        }
    }
};
}  // namespace

void TransientBlocks::bake(Tile& t, const World& world, const Blocks& blocks, const BlockModels& models,
                           ModelDrawer& drawer, const std::vector<BiomeTint>& tints, bool ao, bool cutoutLeaves, std::vector<const ModelPart*>& parts) {
    const auto p = t.pos;
    const int options = int(ao) | int(cutoutLeaves)<<1;
    const auto dye = world.dyes ? (*world.dyes)[std::size_t(t.state)].color : 0;
    bool changed = t.models != &models || t.options != options || t.dye != dye;
    if (changed) t.translucent = drawer.translucent(t.state);
    int i = 0;
    for (int z = p.z-1; z <= p.z+1; z++) for (int y = p.y-1; y <= p.y+1; y++) for (int x = p.x-1; x <= p.x+1; x++) {
        const int light = world.blockLight(x,y,z)<<4 | world.skyLight(x,y,z)<<20;
        if (t.light[i] != light) t.light[i] = light, changed = true;
        ++i;
    }
    if (!changed) return;
    t.models = &models;
    t.options = options;
    t.dye = dye;
    for (auto& layer : t.mesh) layer.clear();
    const auto& f = blocks[t.state];
    const auto shift = blockOffset(f,p.x,p.y,p.z);
    t.shift = {float(shift[0]),float(shift[1]),float(shift[2])};
    parts.clear();
    models.parts(t.state,Mesher::seed(t.seed.x+f.seedFrom[0],t.seed.y+f.seedFrom[1],t.seed.z+f.seedFrom[2]),parts);
    if (parts.empty()) return;
    const auto* biome = unsigned(t.biome) < tints.size() ? &tints[t.biome] : nullptr;
    const bool opaque = !cutoutLeaves && f.is(BlockFacts::Leaves);
    const Lighting lighting{blocks,f,t.light,world.dimension().netherShade ? blocks.netherShade : blocks.dayShade,
                            ao && !f.lightEmission && parts.front()->ambientOcclusion};
    for (const auto* part : parts) for (int face = 0; face < 7; ++face) for (const auto& q : part->faces[face]) {
        auto& verts = t.mesh[t.translucent ? 2 : opaque ? 0 : int(q.layer)];
        verts.resize(verts.size()+4);
        lighting.quad(&verts[verts.size()-4],q,face,dye ? hueOf(world,blocks,t.state,q.tintIndex,biome,p) : tintOf(blocks.tints(f.tint),q.tintIndex,biome,p));
    }
}

namespace {
RenderType movingType(int layer, const gpu::Texture* atlas) {
    static const PipelineName pipelines[] = {"solid_block","cutout_block","translucent_block"};
    RenderType type;
    type.pipeline = pipelines[layer];
    type.sampler = gpu::SamplerInfo{true,false,false,false,1,1000};
    type.texture = atlas;
    type.sort = layer == 2;
    type.vertexSize = sizeof(BlockVertex);
    return type;
}
}  // namespace

int verifyDetailMoving(const std::string& path, const Blocks& blocks) {
    std::array<int,27> light{};
    int at = 0;
    for (int z=-1;z<=1;z++) for (int y=-1;y<=1;y++) for (int x=-1;x<=1;x++)
        light[at++] = ((x+2*y+5*z)&15)<<20 | ((3*y-4*x-z)&15)<<4;
    std::ifstream in(path);
    int layers = 0, count = 0;
    for (char op; in >> op;) {
        if (op == 'T' && layers < 3) {
            std::string pipeline;
            int size;
            bool sort;
            const auto t = movingType(layers++,nullptr);
            if (!(in >> pipeline >> size >> sort) || "pipeline/"+t.pipeline.str()!=pipeline || size!=t.vertexSize || sort!=t.sort)
                throw std::runtime_error("이동 블록 렌더 타입");
        } else if (op == 'Q') {
            int id, face;
            bool smooth;
            Quad q;
            int color[4], coords[4];
            if (!(in >> id >> face >> smooth) || unsigned(id) >= unsigned(blocks.size()) || unsigned(face)>=6) throw std::runtime_error(path);
            q.direction = Direction(face);
            for (int i=0;i<4;i++)
                if (!(in >> q.pos[i][0] >> q.pos[i][1] >> q.pos[i][2] >> color[i] >> coords[i])) throw std::runtime_error(path);
            BlockVertex got[4];
            Lighting{blocks,blocks[id],light,blocks.dayShade,smooth}.quad(got,q,6,-1);
            for (int i=0;i<4;i++) if (got[i].color!=unsigned(color[i]) || got[i].light!=unsigned(coords[i]))
                throw std::runtime_error(path+" 면 "+std::to_string(count+1)+" 점 "+std::to_string(i));
            ++count;
        } else throw std::runtime_error(path);
    }
    if (layers!=3 || count!=162) throw std::runtime_error(path);
    return count+layers;
}

void TransientBlocks::submit(Features& out, const Camera& camera, const World& world, const Blocks& blocks, const BlockModels& models,
                             ModelDrawer& drawer, const gpu::Texture& atlas, const std::vector<BiomeTint>& tints, bool ao, bool cutoutLeaves, std::int64_t nowMs) {
    if (live.empty()) return;
    prepare(world,nowMs);
    const auto& eye = camera.position;
    for (auto& t : live) {
        if (unsigned(t.state) >= unsigned(blocks.size())) continue;
        bake(t,world,blocks,models,drawer,tints,ao,cutoutLeaves,parts);
        const float x = float(t.pos.x-eye[0]), y = float(t.pos.y-eye[1]), z = float(t.pos.z-eye[2]);
        const float dist = t.translucent ? distanceSqOf(Mat4().translate(x,y,z),{.5f,.5f,.5f}) : 0;
        auto& submit = out.submit(t.translucent ? Features::TranslucentBlocksAndItems : Features::Solid,Features::MovingBlock,dist);
        for (int i = 0; i < 3; ++i) {
            if (t.mesh[i].empty()) continue;
            auto& bytes = submit.vertices(movingType(i,&atlas));
            const auto first = bytes.size();
            bytes.resize(first+t.mesh[i].size()*sizeof(BlockVertex));
            auto* dest = bytes.data()+first;
            for (auto v : t.mesh[i]) {
                v.x += x+t.shift[0];
                v.y += y+t.shift[1];
                v.z += z+t.shift[2];
                std::memcpy(dest,&v,sizeof v);
                dest += sizeof v;
            }
        }
    }
}

int MovingBlocks::hue(int state, int index, BlockPos at) const {
    if (index < 0 && !now.world->dyes) return -1;
    const auto id = std::size_t(now.world->biome(at.x,at.y,at.z));
    const BiomeTint* biome = id < now.tints->size() ? &(*now.tints)[id] : nullptr;
    const auto& f = (*now.blocks)[state];
    if (const bool dyed = now.world->dyes && (*now.world->dyes)[std::size_t(state)].color; !dyed && f.fluid == Fluid::Water && !f.is(BlockFacts::HasModel)) return biome ? biome->water : -1;
    return hueOf(*now.world,*now.blocks,state,index,biome,at);
}

void MovingBlocks::submit(Features& out, ModelDrawer& drawer, int state, BlockPos at, BlockPos seed, const Mat4& pose) {
    if (!now.world || unsigned(state) >= unsigned(now.blocks->size())) return;
    if (taken == tiles.size()) tiles.push_back({at, -1});
    auto& t = tiles[taken++];
    const auto same = [](BlockPos a, BlockPos b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    if (t.state != state || !same(t.pos,at) || !same(t.seed,seed)) {
        t.pos = at, t.state = state, t.seed = seed, t.models = nullptr;
        t.biome = now.world->biome(at.x,at.y,at.z);
    }
    TransientBlocks::bake(t,*now.world,*now.blocks,*now.models,drawer,*now.tints,now.ao,now.cutoutLeaves,parts);
    auto& to = out.submit(t.translucent ? Features::TranslucentBlocksAndItems : Features::Solid,Features::MovingBlock,t.translucent ? distanceSqOf(pose,{.5f,.5f,.5f}) : 0);
    for (int i = 0; i < 3; ++i) {
        if (t.mesh[i].empty()) continue;
        auto& bytes = to.vertices(movingType(i,now.atlas));
        const auto first = bytes.size();
        bytes.resize(first+t.mesh[i].size()*sizeof(BlockVertex));
        auto* dest = bytes.data()+first;
        for (auto v : t.mesh[i]) {
            const Float3 p = pose.point({v.x+t.shift[0],v.y+t.shift[1],v.z+t.shift[2]});
            v.x = p[0], v.y = p[1], v.z = p[2];
            std::memcpy(dest,&v,sizeof v);
            dest += sizeof v;
        }
    }
    if (!drawer.edge) return;
    RenderType around;  // 발광: 같은 면을 색 하나로 (MovingBlockFeatureRenderer.putBakedQuad)
    around.pipeline = "outline_cull", around.texture = now.atlas, around.vertexSize = 24;
    auto& edges = out.submit(Features::Outline,Features::MovingBlock).vertices(around);
    const auto put = [&](const void* from, std::size_t n) { edges.insert(edges.end(),static_cast<const std::uint8_t*>(from),static_cast<const std::uint8_t*>(from)+n); };
    const std::uint32_t rgba = (drawer.edge & 0xff00ff00) | (drawer.edge >> 16 & 255) | (drawer.edge & 255) << 16;
    for (const auto& layer : t.mesh) for (const auto& v : layer) {
        const Float3 p = pose.point({v.x+t.shift[0],v.y+t.shift[1],v.z+t.shift[2]});
        put(p.data(),12), put(&v.u,8), put(&rgba,4);
    }
}

}  // namespace mc
