#include "transient_blocks.h"
#include "entity_motion.h"
#include "interaction.h"
#include "model_drawer.h"
#include "rows.h"

#include <algorithm>
#include <charconv>

namespace mc {
namespace {
std::string_view property(std::string_view props, std::string_view key) {
    while (!props.empty()) {
        const auto comma = props.find(',');
        const auto part = props.substr(0,comma);
        if (part.size() > key.size() && part[key.size()] == '=' && part.substr(0,key.size()) == key)
            return part.substr(key.size()+1);
        if (comma == props.npos) break;
        props.remove_prefix(comma+1);
    }
    return {};
}

// 정수 속성은 +01도 1로 읽는다. 범위 양끝도 실제로 가능한 값이어야 한다.
bool propertyMatches(const std::vector<std::string>& values, const BlockType& type, int state,
                     std::string_view key, const Nbt& matcher) {
    const auto current = property(values[state],key);
    if (current.empty()) return false;
    auto compare = [&](std::string_view requested, int direction) {
        char buffer[16];
        if (current.front() >= '0' && current.front() <= '9') {
            if (!requested.empty() && requested.front() == '+') {
                requested.remove_prefix(1);
                if (requested.empty() || requested.front() == '-') return false;
            }
            int n = 0;
            const auto last = requested.data()+requested.size();
            const auto parsed = std::from_chars(requested.data(),last,n);
            if (parsed.ec != std::errc{} || parsed.ptr != last) return false;
            requested = {buffer,std::size_t(std::to_chars(buffer,buffer+sizeof buffer,n).ptr-buffer)};
        }
        if (current == requested) return true;
        if (!direction || requested.empty()) return false;
        if (current == "true" || current == "false") return requested == (direction > 0 ? "false" : "true");
        int a = -1, b = -1;
        for (int i = 0; i < type.states && (a < 0 || b < 0); ++i) {
            const auto candidate = property(values[type.firstState+i],key);
            if (a < 0 && candidate == current) a = i;
            if (b < 0 && candidate == requested) b = i;
        }
        if (a < 0 || b < 0) return false;
        if (key == "facing" || key == "vertical_direction") {
            for (int i = 0; i < 6; ++i) {
                const auto& name = wire::enumName("Direction",i);
                if (name == current) a = i;
                if (name == requested) b = i;
            }
        }
        return (a-b)*direction > 0;
    };
    if (matcher.type == Nbt::String) return compare(matcher.text,0);
    if (matcher.type != Nbt::Compound) return false;
    for (const auto& [k,v] : matcher.fields) {
        if (k == "min" && !compare(v.text,1)) return false;
        if (k == "max" && !compare(v.text,-1)) return false;
    }
    return true;
}

bool tagMatches(const Nbt& expected, const Nbt& actual) {
    if (expected.type != actual.type) return false;
    if (expected.type == Nbt::Compound) {
        for (const auto& [key,v] : expected.fields) {
            const auto* value = actual.find(key);
            if (!value || !tagMatches(v,*value)) return false;
        }
        return true;
    }
    if (expected.type == Nbt::List) {
        if (expected.list.empty()) return actual.list.empty();
        if (actual.list.size() < expected.list.size()) return false;
        for (const auto& v : expected.list) {
            if (std::none_of(actual.list.begin(),actual.list.end(),[&](const Nbt& x){ return tagMatches(v,x); })) return false;
        }
        return true;
    }
    return expected.integer == actual.integer && expected.real == actual.real && expected.text == actual.text && expected.numbers == actual.numbers;
}

bool blockTag(const Game& game, BlockPos p, const Nbt& tag) {
    const auto* e = game.world.blockEntity(p);
    if (!e || tag.type != Nbt::Compound) return false;
    // saveWithFullMetadata가 덧붙일 네 필드만 별도로 비교한다.
    for (const auto& [key,v] : tag.fields) {
        if (key == "x" || key == "y" || key == "z") {
            if (v.type != Nbt::Int || v.integer != (key == "x" ? p.x : key == "y" ? p.y : p.z)) return false;
        } else if (key == "id") {
            static const std::string registry = "minecraft:block_entity_type";
            if (v.type != Nbt::String || v.text != game.registries.name(registry,e->type)) return false;
        } else {
            const auto* value = e->data.find(key);
            if (!value || !tagMatches(v,*value)) return false;
        }
    }
    return true;
}

const Entity* cameraPlayer(const Game& g) {
    const auto* e = g.cameraEntity();
    static const int player = g.registries.id("minecraft:entity_type","minecraft:player");
    return e && e->type == player ? e : nullptr;
}

// VoxelShape 순서(z,y,x)로 격자선을 따라가며 접한 네 칸의 점유가 바뀌는 곳만 남긴다.
void collectEdges(const std::vector<Box>& boxes, std::vector<std::array<double,6>>& lines) {
    lines.clear();
    if (boxes.empty()) return;
    std::vector<double> axis[3];
    for (int i = 0; i < 3; ++i) {
        auto& a = axis[i];
        a.reserve(boxes.size()*2);
        for (const auto& b : boxes) a.push_back(b.min[i]), a.push_back(b.max[i]);
        std::sort(a.begin(),a.end());
        a.erase(std::unique(a.begin(),a.end()),a.end());
    }
    const int step[] = {1, int(axis[0].size()+1), int((axis[0].size()+1)*(axis[1].size()+1))};
    std::vector<std::uint8_t> full((axis[2].size()+1)*step[2]);
    for (const auto& b : boxes) {
        int lo[3], hi[3];
        for (int i = 0; i < 3; ++i) {
            const auto& a = axis[i];
            lo[i] = int(std::lower_bound(a.begin(),a.end(),b.min[i])-a.begin())+1;
            hi[i] = int(std::lower_bound(a.begin(),a.end(),b.max[i])-a.begin())+1;
        }
        for (int z = lo[2]; z < hi[2]; ++z) for (int y = lo[1]; y < hi[1]; ++y) {
            auto begin = full.begin() + z*step[2] + y*step[1];
            std::fill(begin+lo[0],begin+hi[0],std::uint8_t(1));
        }
    }
    for (int d = 2; d >= 0; --d) {
        const int a = (d+1)%3, b = (d+2)%3, u = step[a], v = step[b];
        for (int i = 0; i < int(axis[a].size()); ++i) for (int j = 0; j < int(axis[b].size()); ++j) {
            int start = -1, at = u*i+v*j;
            for (int k = 0; k < int(axis[d].size()); ++k) {
                at += step[d];
                const int diag = full[at]+full[at+u+v], other = full[at+u]+full[at+v];
                if (diag != other) {
                    if (start < 0) start = k;
                } else if (start >= 0) {
                    auto& e = lines.emplace_back();
                    e[d] = axis[d][start]; e[d+3] = axis[d][k];
                    e[a] = e[a+3] = axis[a][i]; e[b] = e[b+3] = axis[b][j];
                    start = -1;
                }
            }
        }
    }
}
}  // namespace

const BlockOutline::Table& BlockOutline::shared(const std::filesystem::path& data) {
    static const Table all = [&] {
        Table t;
        Rows table(data/"detail_outline.tsv"), states(data/"block_states.tsv");
        int id = 0;
        Rule r;
        while (table >> id >> r.interactable >> r.conductor >> r.chest >> r.direction) {
            if (id != int(t.rules.size()) || r.direction < -1 || r.direction > 5) throw std::runtime_error("블록 테두리 번호 오류");
            t.rules.push_back(r);
        }
        t.props.reserve(t.rules.size());
        for (std::string line; getline(states,line);) {
            auto i = line.find('\t');
            if (i != line.npos && (i = line.find('\t',i+1)) != line.npos) t.props.push_back(line.substr(i+1));
        }
        if (!table.eof() || t.rules.empty() || t.props.size() != t.rules.size()) throw std::runtime_error("블록 테두리 표 오류");
        return t;
    }();
    return all;
}

bool BlockOutline::spectator(const Game& g, BlockPos p, int state) const {
    const auto& [rules, props] = table;
    const auto& rule = rules[state];
    if (!rule.interactable || !rule.chest) return rule.interactable;
    BlockPos other = p;
    if (rule.direction >= 0) {
        const auto& d = kSteps[rule.direction];
        const BlockPos q{p.x+d[0],p.y,p.z+d[2]};
        const int n = g.world.block(q.x,q.y,q.z);
        if (g.blocks[n].block == g.blocks[state].block && rules[n].direction == opposite(rule.direction)
            && property(props[n],"facing") == property(props[state],"facing")) other = q;
    }
    if (rules[g.world.block(p.x,p.y+1,p.z)].conductor) return false;
    if ((p.x != other.x || p.z != other.z) && rules[g.world.block(other.x,p.y+1,other.z)].conductor) return false;
    static const int cat = g.registries.id("minecraft:entity_type","minecraft:cat"), pose = entityField("TamableAnimal.DATA_FLAGS_ID");
    bool blocked = false;
    g.entities.each([&](const Entity& e) {
        if (e.type != cat || !(motion::value<int>(e,pose)&1)) return;
        const auto size = motion::size(e);
        const double radius = size.width*0.5;
        if (e.pos[1] < p.y+2 && e.pos[1]+size.height > p.y+1 &&
            e.pos[0]+radius > std::min(p.x,other.x) && e.pos[0]-radius < std::max(p.x,other.x)+1 &&
            e.pos[2]+radius > std::min(p.z,other.z) && e.pos[2]-radius < std::max(p.z,other.z)+1) blocked = true;
    });
    return !blocked;
}

bool BlockOutline::allowed(const Game& g, const HitResult& hit, const ItemStack& hand, bool hidden) const {
    if (hidden || hit.type != HitResult::Block) return false;
    const auto* player = cameraPlayer(g);
    if (!player) return false;
    const auto p = hit.pos;
    const auto border = g.border.edges(1);
    if (p.x < border[0] || p.x >= border[1] || p.z < border[2] || p.z >= border[3]) return false;
    const int state = g.world.block(p.x,p.y,p.z);
    if (g.blocks[state].is(BlockFacts::Air)) return false;
    // 게임 모드가 mayBuild를 바꾸는 대상은 내 플레이어뿐이다.
    if (player->id != g.playerId) return true;
    if (g.spectator()) return spectator(g,p,state);
    if (g.gameMode != 2) return true;
    if (hand.empty()) return false;
    const auto& type = g.blocks.type(state);
    auto matches = [&](const Nbt& id) {
        if (id.type != Nbt::String || id.text.empty()) return false;
        const std::string_view name = id.text;
        if (name.front() == '#') return g.registries.tagged("minecraft:block",name.substr(1),g.blocks[state].block);
        return type.name == name || (name.find(':') == name.npos && std::string_view(type.name).substr(10) == name);
    };
    auto test = [&](const Nbt& filter) {
        if (filter.type != Nbt::Compound) return false;
        if (const auto* ids = filter.find("blocks")) {
            if (ids->type == Nbt::List ? std::none_of(ids->list.begin(),ids->list.end(),matches) : !matches(*ids)) return false;
        }
        if (const auto* range = filter.find("state"))
            for (const auto& [key,v] : range->fields)
                if (!propertyMatches(table.props,type,state,key,v)) return false;
        // BlockInWorld 경로는 components와 predicates를 건너뛴다.
        const auto* tag = filter.find("nbt");
        if (!tag) return true;
        if (tag->type == Nbt::String) {
            if (tagText != tag->text) {
                tagText = tag->text;
                try { parsedTag = parseSnbt(tagText); }
                catch (const std::runtime_error&) { parsedTag = {}; }
            }
            tag = &parsedTag;
        }
        return blockTag(g,p,*tag);
    };
    for (const auto key : {"minecraft:can_break","minecraft:can_place_on"})
        if (const auto* f = hand.component(key))
            if (f->type == Nbt::List ? std::any_of(f->list.begin(),f->list.end(),test) : test(*f)) return true;
    return false;
}

void BlockOutline::draw(Features& out, const Blocks& blocks, int shapeId, const Float3& origin, const Double3& shift,
                        float width, bool afterTerrain, bool highContrast, bool improvedTransparency, std::uint32_t tint, float wide) {
    if (shape != shapeId) {
        collectEdges(blocks.shape(shapeId),edges);
        shape = shapeId;
    }
    if (edges.empty()) return;
    auto stroke = [&](PipelineName pipeline, std::uint32_t color, float thickness) {
        RenderType type;
        type.pipeline = pipeline;
        type.vertexSize = 24;
        auto& bytes = out.submit(afterTerrain ? Features::AfterTerrain : Features::ShapeOutlines, Features::ShapeOutline).vertices(type);
        struct Vertex { Float3 pos; std::uint32_t rgba, normal; float width; };
        static_assert(sizeof(Vertex) == 24);
        const auto base = bytes.size();
        bytes.resize(base+edges.size()*4*sizeof(Vertex));
        auto* dest = bytes.data()+base;
        const auto rgba = (color&0xff00ff00u) | ((color&255u)<<16) | ((color>>16)&255u);
        for (const auto& edge : edges) {
            const int axis = edge[0]!=edge[3] ? 0 : edge[1]!=edge[4] ? 1 : 2;
            const float length = float(edge[axis+3]-edge[axis]);
            const auto normal = std::uint32_t(std::min(1.f,length*(1.f/std::sqrt(length*length)))*127.f) << (axis*8);
            for (int side : {0,3}) {
                Vertex v{{},rgba,normal,thickness};
                for (int j = 0; j < 3; ++j) v.pos[j] = origin[j]+float(edge[side+j]+shift[j]);
                std::memcpy(dest,&v,sizeof v); std::memcpy(dest+sizeof v,&v,sizeof v);
                dest += 2*sizeof v;
            }
        }
    };
    static const PipelineName secondary(MC >= 260400 ? "lines" : "secondary_block_outline"), biased("lines_depth_bias"),
                              clear("lines_translucent"), noWrite("lines_translucent_no_depth_write");
    if (highContrast) stroke(secondary,0xff000000u,7.f);
    stroke(highContrast ? biased : improvedTransparency ? noWrite : clear, tint ? tint : highContrast ? std::uint32_t(-11010079) : 102u<<24,
           std::max(2.5f,width/1920.f*2.5f)*wide);
}

bool BlockOutline::submit(Features& out, ModelDrawer& drawer, const Game& g, const Interaction& interaction,
                          const Camera& camera, float width, const HitResult& hit, bool hidden, bool highContrast, bool improvedTransparency) {
    if (hidden) return false;
    const auto* player = cameraPlayer(g);
    if (!player) return false;
    const ItemStack* held = &interaction.inventory.hand();
    if (player->id != g.playerId) {
        static const ItemStack empty;
        const auto it = player->equipment.find("mainhand");
        held = it == player->equipment.end() ? &empty : &it->second;
    } else if (g.gameMode == 2 && (held->empty() || (!held->component("minecraft:can_break") && !held->component("minecraft:can_place_on")))) return false;
    if (!allowed(g,hit,*held)) return false;
    const auto p = hit.pos;
    const int state = g.world.block(p.x,p.y,p.z);
    const auto& f = g.blocks[state];
    const auto& eye = camera.position;
    const bool full = (held->item == "minecraft:light" || held->item == "minecraft:scaffolding") && held->item == g.blocks.type(state).name;
    draw(out,g.blocks,full ? 1 : f.outline,{float(p.x-eye[0]),float(p.y-eye[1]),float(p.z-eye[2])},
         f.shapeOffset ? blockOffset(f,p.x,p.y,p.z) : Double3{},width,drawer.translucent(state),highContrast,improvedTransparency,g.tweaks.outline,g.tweaks.outlineWidth);
    return !edges.empty();
}
}  // namespace mc
