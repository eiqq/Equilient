#include "../block_entity_render.h"
#include "../item_codec.h"
#include <algorithm>
#include <set>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {
using namespace mc;
std::vector<std::string> submitted;

// 표지판 검사
void bytes(const std::string&, const std::string&, int, int, bool, int, const Bytes&, int order = 0);

void signSetup(BlockEntityView& v, BlockEntityCallbacks& cb, int n) {
    static const Resources resources({Pack::open("dev/ref/vanilla")});
    static FontManager fonts(resources, "dev/natives/freetype.dll");
    static Font font(fonts);
    static const Language language = Language::load(resources, "en_us");
    v.cameraEntity = std::array<double, 3>{v.pos.x + 16.0 + (n & 3) * 0.5, v.pos.y + 0.5, v.pos.z + 0.5};
    v.scoping = (n & 3) == 2;
    cb.font = &font;
    cb.language = &language;
    cb.text = [](const PreparedText& text, const EntityPose& pose, int light, TextMode mode, bool solid) {
        std::vector<std::pair<int, Bytes>> batches;
        for (const auto& q : text.quads) {
            auto it = std::find_if(batches.begin(), batches.end(), [&](const auto& b) { return b.first == q.page; });
            auto& batch = it == batches.end() ? batches.emplace_back(q.page, Bytes{}) : *it;
            q.write(batch.second, pose.pose, light, mode);
        }
        for (const auto& [index, data] : batches) {
            const auto& page = *fonts.pages().at(std::size_t(index));
            bytes(textPipeline(mode, page.colored), page.font + "/" + std::to_string(page.index), solid ? Features::Solid : Features::Texts,
                  Features::Text, textSorted(mode, page.colored), 28, data);
        }
    };
}
void animationTest(int n, const std::string& type) {
    Bytes data;
    auto put = [&](auto value) {
        static_assert(sizeof(value) == 4);
        const auto p = reinterpret_cast<const std::uint8_t*>(&value);
        data.insert(data.end(), p, p+4);
    };
    BlockEntityView v;
    v.pos = {4,7,-2};
    v.type = type;
    if (n == 64) {
        BlockEntityAnimations animation;
        animation.seed(2026);
        auto& a = animation.at(v.pos, type);
        if (type == "bell" || type == "end_gateway") animation.event(v.pos,1,5);
        for (int t = 0; t < n; ++t) {
            const bool lid = type == "chest" || type == "trapped_chest" || type == "ender_chest";
            if (lid && (t%27 == 0 || t%27 == 12)) animation.event(v.pos,1,t%27 == 0 ? 2 : 0);
            a.powered = t%7 < 4;
            a.playerDelta = std::array<double, 3>{double(t%13-6),.5,double(t%9-4)};
            animation.tick();
            if (lid) put(mth::lerp(.375f,a.prevOpen,a.open));
            else if (type == "bell") put(a.ticks), put(a.direction);
            else if (type == "skull") put(float(a.ticks) + (a.powered ? .625f : 0.0f));
            else if (type == "vault") put(float(a.prevSpin)), put(float(a.spin));
            else if (type == "end_gateway") {
                put((float(a.ticks)+.5f)/200.0f);
                put(1.0f-std::clamp((float(a.cooldown)-.5f)/40.0f,0.0f,1.0f));
            } else if (type == "enchanting_table") {
                for (float f : {a.prevOpen,a.open,a.prevRot,a.rot,a.prevFlip,a.flip}) put(f);
            }
        }
    } else {
        v.renderDistance = n;
        const int r = blockEntityViewDistance(type,n);
        put(r);
        put(int(blockEntityOffScreen(type)));
        for (double x : {0.0,80.0,r-.125,double(r),r+.125}) for (int y : {0,300}) {
            v.camera = {v.pos.x + .5 + x,v.pos.y + .5 + y,v.pos.z + .5};
            put(int(shouldRenderBlockEntity(v)));
        }
    }
    bytes("tick","",-1,-1,false,4,data);
}

void dynamicSetup(BlockEntityView& v, BlockEntityCallbacks& cb, int n) {
    if (v.type == "vault") {
        v.anim.prevSpin = 177;
        v.anim.spin = -173;
        cb.itemBounds = [n](const ItemStack&, ItemDisplayContext, const ItemContext&) {
            return Box{{-.5, -.5, -.5}, {.5, .5, n < 5 ? -.4375 : .5}};
        };
    } else if (v.type == "mob_spawner" || v.type == "trial_spawner") {
        v.anim.prevSpin = 4.75;
        v.anim.spin = 17.125;
        cb.spawnSize = [](const Nbt& tag) {
            return std::array<float, 2>{.9f, tag.string("id") == "minecraft:zombie" ? 1.95f : .9f};
        };
    } else if (v.type == "piston") {
        v.anim.prevProgress = n >= 12 ? .5f : .125f;
        v.anim.progress = n >= 12 ? 1.f : .625f;
        cb.moving = [probe = cb.moving](int id, BlockPos p, const EntityPose& pose) {
            submitted.push_back("moving," + std::to_string(id) + "," + std::to_string(World::packed(p)));
            probe(id, p, pose);
        };
    } else if (v.type == "beacon") {
        v.beamSections.emplace_back(0xffabcdefu, 7);
        if (n > 0) v.beamSections.emplace_back(0xff13579bu, 12);
        if (n > 1) v.beamSections.emplace_back(0xff304050u, 1);
        v.camera = {v.pos.x + .5 + (n > 1 ? 144 : 0), v.pos.y + .5, v.pos.z + .5};
        v.scoping = n == 3;
    } else if (v.type == "end_gateway") {
        v.anim.cooldown = n == 3 ? 28 : 0;
    } else if (v.type == "structure_block" || v.type == "test_instance_block") {
        v.gameMaster = true;
        cb.state = [](BlockPos) { return 0; };
        cb.cuboid = [](const Box& box, std::uint32_t color, bool fill, bool corner) {
            std::ostringstream line;
            line << std::hex << "box";
            for (const double* side : {box.min, box.max}) for (int i = 0; i < 3; ++i) {
                std::uint64_t bits;
                std::memcpy(&bits, side + i, sizeof(bits));
                line << ',' << bits;
            }
            line << ',' << color << ',' << fill << ',' << corner;
            submitted.push_back(line.str());
        };
        cb.marker = [](BlockPos p, const Component& text) {
            std::ostringstream line;
            line << std::hex << "marker";
            for (double d : {p.x+.5,p.y+1.2,p.z+.5}) {
                std::uint64_t bits;
                std::memcpy(&bits,&d,sizeof(bits));
                line << ',' << bits;
            }
            submitted.push_back(line.str()+","+text.text);
        };
    }
}
struct Count { int ok = 0, total = 0; };
std::size_t records = 0, vertices = 0, extents = 0, samples = 0;
std::vector<Bytes> raw;

void bytes(const std::string& pipeline, const std::string& textures, int phase, int kind, bool sort, int stride, const Bytes& data, int order) {
    if (stride <= 0 || data.size()%stride) throw std::runtime_error("잘못된 정점 길이");
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (auto b : data) h = (h^b)*0x100000001b3ull;
    std::ostringstream record;
    record << order << ':' << phase << ':' << kind << ':' << pipeline << ':' << textures << ':' << sort << ':' << stride << ':' << data.size() << ':' << std::hex << h;
    submitted.push_back(record.str());
    raw.resize(submitted.size());
    raw.back() = data;
    ++records;
    (pipeline == "tick" ? samples : pipeline == "extents" ? extents : vertices) += data.size()/stride;
}

std::vector<std::string> split(const std::string& s, char c) {
    std::vector<std::string> result;
    for (std::size_t start = 0; ; ) {
        const auto end = s.find(c,start);
        result.push_back(s.substr(start,end-start));
        if (end == s.npos) return result;
        start = end+1;
    }
}

constexpr int light = 0xb00060, overlay = 0x30004;
void worldSetup(BlockEntityView& v, BlockEntityCallbacks& cb, int n) {
    v.light = light;
    v.pos = {4,7,-2};
    v.origin = {1.25f,-.125f,2.75f};
    v.camera = {2.75,7.125,-4.75};
    v.partialTick = float(n%4)*.25f;
    v.gameTime = 111;
    auto& a = v.anim;
    a.prevOpen = float(n)*.1f;
    a.open = a.prevOpen+.1f;
    a.ticks = 33*n;
    cb.christmas = n%2 != 0;
    if (v.type == "bell") a.direction = n<6 ? n : -1, a.ticks = n;
    if (v.type == "skull") a.powered = true;
    if (v.type == "decorated_pot") a.ticks = n, a.wobble = n%2;
    if (v.type == "enchanting_table") {
        a.prevFlip = a.flip = float(n)*.75f-2.125f;
        a.prevRot = a.rot = float(n)*.375f;
    }
    if (v.type == "conduit") {
        a.hunting = n%2 != 0, a.active = n > 0, a.activeRotation = float(17*n);
        if (n >= 4) v.cameraRotation = {0,.6f,0,.8f};
    }
    if (v.type == "sign" || v.type == "hanging_sign") signSetup(v,cb,n);
    if (v.type == "end_gateway") a.ticks = 0;
    dynamicSetup(v,cb,n);
}

void difference(int index, const std::string& key, int state, int n, const std::vector<std::string>& expected, bool debug) {
    std::size_t i = 0;
    while (i < submitted.size() && i < expected.size() && submitted[i] == expected[i]) ++i;
    std::cout << "다름 #" << index << ' ' << key << ' ' << state << '/' << n << " [" << i+1 << "] 바닐라 "
              << (i < expected.size() ? expected[i] : "-") << " / C++ " << (i < submitted.size() ? submitted[i] : "-") << '\n';
    if (!debug || i >= raw.size()) return;
    std::ifstream file("build/block_entities/r"+std::to_string(index)+"_"+std::to_string(i+1)+".raw",std::ios::binary);
    Bytes ref{std::istreambuf_iterator<char>(file),{}};
    for (std::size_t j = 0; j < ref.size() && j < raw[i].size(); ++j) if (ref[j] != raw[i][j]) {
        float a = 0, b = 0;
        std::memcpy(&a,ref.data()+(j/4)*4,4);
        std::memcpy(&b,raw[i].data()+(j/4)*4,4);
        std::printf("  +%zu 바닐라 %02x (%.9g) / C++ %02x (%.9g)\n",j,ref[j],a,raw[i][j],b);
        break;
    }
}

int verify(int argc, char** argv) {
    std::ifstream in(argc > 1 ? argv[1] : "build/block_entities/oracle.tsv");
    if (!in) throw std::runtime_error("정답 파일 없음");
    const bool debug = argc > 2;
    const auto models = EntityModels::load("data/entity_models.bin");
    const BlockEntityRenderer renderer(models);
    const Blocks blocks("data/blocks.tsv");
    const Registries reg("data/registries.tsv",nullptr);
    loadItems("data/item_components.tsv");
    loadThreads = 2;
    const Resources resources({Pack::open("dev/ref/vanilla")});
    std::map<std::string, Atlas> atlases;
    std::map<std::string,gpu::Texture> handles;
    BlockEntityCallbacks base;
    base.blocks = &blocks;
    base.registries = &reg;
    base.texture = [&](const std::string& id) { return &handles[id]; };
    base.sprite = [](const std::string& sprite) {
        std::uint32_t code = 0;
        for (auto c : utf16(sprite)) code = 31*code + c;
        const float u = float(code&1023)/2048, v = float(code>>10&1023)/2048;
        return Float4{u,v,u+.375f,v+.25f};
    };
    base.observe = [&](Features::Phase phase, Features::Kind kind, const RenderType& rt, const std::string& id, const Bytes& data, int order) {
        std::string textures;
        if (rt.glint) for (auto& [name,handle] : handles) if (&handle == rt.glint) textures += "GlintSampler=" + name + ",";
        if (rt.texture != &handles[id.substr(0,id.find(','))]) throw std::runtime_error("텍스처 핸들 불일치");
        bytes(rt.pipeline,textures+id,phase,kind,rt.sort,rt.vertexSize,data,order);
    };
    base.portal = [&](const RenderType&, const gpu::Texture* tex, const Bytes&) {
        if (tex != &handles["minecraft:textures/entity/end_portal/end_portal.png"]) throw std::runtime_error("포털 Sampler1 오류");
    };
    const auto arrow = models.bake("arrow");
    auto probe = [&](const std::string& id, const EntityPose& p, int l, int o) {
        Bytes data;
        arrow.render(data,p,l,o);
        bytes("entity_cutout","minecraft:probe/"+id,Features::Solid,Features::Model,false,36,data);
    };
    base.item = [&](const ItemStack&,ItemDisplayContext context,const EntityPose& p,int l,int o) {
        auto copy = p;
        probe(kItemDisplayContexts[int(context)],copy.translate(-.5f,-.5f,-.5f),l,o);
    };
    base.block = [&](int,const EntityPose& p,int l,int o) { probe("block",p,l,o); };
    base.moving = [&](int,BlockPos,const EntityPose& p) { probe("moving",p,light,kNoOverlay); };
    base.spawn = [&](const Nbt&,const EntityPose& p,int l) { probe("spawn",p,l,kNoOverlay); };
    std::map<std::string,Count> counts;
    std::set<std::string> worldTypes, itemTypes;
    int checked = 0, bad = 0, wantCases = 0;
    std::size_t wantRecords = 0, wantPoints = 0;
    EntityPose pose;
    pose.translate(1.25f,-.125f,2.75f);
    for (std::string line; std::getline(in,line);) {
        auto fields = split(line,'\t');
        if (fields[0] == "end") {
            std::istringstream row(line.substr(4));
            if (!(row >> wantCases >> wantRecords >> wantPoints)) throw std::runtime_error("정답 집계 오류");
            break;
        }
        if (fields.size() != 7) throw std::runtime_error("정답 형식 오류 " + line.substr(0,90));
        const bool vanillaUV = fields[0].compare(0,6,"atlas/") == 0;
        const auto kind = vanillaUV ? fields[0].substr(6) : fields[0];
        auto& name = fields[1];
        const int state = std::stoi(fields[2]), n = std::stoi(fields[3]);
        const auto expected = fields[6].empty() ? std::vector<std::string>{} : split(fields[6],'|');
        submitted.clear();
        raw.clear();
        auto cb = base;
        const auto key = fields[0]+"/"+name;
        if (vanillaUV) cb.atlasSprite = [&](const std::string& atlas, const std::string& sprite) -> const Sprite& {
            return atlases.try_emplace(atlas,resources,atlas).first->second.find(sprite);
        };
        try {
            if (kind == "tick") animationTest(n,name);
            else if (kind == "world" || kind == "break") {
                worldTypes.insert(name);
                BlockEntityView v;
                v.state = state; v.type = name; v.data = parseSnbt(fields[5]);
                worldSetup(v,cb,n);
                if (kind == "break") {
                    v.breakStage = state % 10;
                    v.improvedTransparency = (n & 1) != 0;
                }
                if (!renderer.render(v,nullptr,cb)) throw std::runtime_error("렌더러 없음 또는 거리 초과");
            } else if (kind == "item") {
                itemTypes.insert(name);
                const auto spec = Json::parse(fields[4]);
                const SpecialModel model{spec.at("type").string(),spec};
                const auto ext = renderer.getExtents(model);
                Bytes data(ext.size()*sizeof(Float3));
                if (!ext.empty()) std::memcpy(data.data(),ext.data(),data.size());
                bytes("extents","",-1,-1,false,12,data);
                const auto stack = itemFromNbt(parseSnbt(fields[5]));
                if (!renderer.special(model,stack,pose,ItemDisplayContext::Gui,light,overlay,n!=0,nullptr,cb)) throw std::runtime_error("특수 모델 없음");
            } else if (kind == "block") {
                cb.christmas = fields[4] == "1";
                constexpr BlockDisplayContext contexts[] = {BlockDisplayContext::Display,BlockDisplayContext::CopperGolem,
                    BlockDisplayContext::Minecart,BlockDisplayContext::Enderman};
                if (n < 0 || n >= int(std::size(contexts))) throw std::runtime_error("블록 표시 문맥 오류");
                renderer.block(state,contexts[n],pose,light,overlay,nullptr,cb);
            } else throw std::runtime_error("검사 종류 오류");
        } catch (const std::exception& e) { submitted.push_back(std::string("오류 ")+e.what()); }
        auto& count = counts[key];
        ++count.total;
        if (expected == submitted) ++count.ok;
        else {
            if (debug || count.total-count.ok <= 2) difference(checked,key,state,n,expected,debug);
            ++bad;
        }
        ++checked;
    }
    for (const auto& [key,count] : counts) std::cout << key << ' ' << count.ok << '/' << count.total << '\n';
    std::cout << "전체 " << checked-bad << '/' << checked << " 블록 엔티티 " << worldTypes.size() << "종, 특수 모델 " << itemTypes.size()
              << "종, 정점 " << vertices << ", 범위 점 " << extents << ", 동작 표본 " << samples << ", 비교 묶음 " << records << '\n';
    std::cout << "바닐라 아틀라스 " << atlases.size() << "개. 미검증: GPU 결합, 외부 팩과 내려받은 스킨, 월드에서 상태 추출 전 과정. 일반 면·내부 아이템·몹은 기준 모델로, 기즈모는 도형으로 비교.\n";
    if (!wantCases || wantCases != checked || records != wantRecords || vertices+samples+extents != wantPoints ||
        worldTypes.size()!=26 || itemTypes.size()!=13 || atlases.size()!=6 || !counts.count("break/chest")) {
        std::cerr << "누락 또는 집계 불일치, 정답 " << wantCases << ' ' << wantRecords << ' ' << wantPoints << '\n';
        return 1;
    }
    return bad != 0;
}
}  // namespace

int main(int argc, char** argv) try {
    return verify(argc,argv);
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
