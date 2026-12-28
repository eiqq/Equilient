// dev/tools/oracle.sh EntityModels data/entity_models.bin build/entity_layers.tsv
// dev/tools/oracle.sh EntityRender build/entity_render.tsv
#include "../entity_render.h"
#include "../entities.h"
#include "../gpu.h"
#include "../bytes.h"
#include "../pack.h"

#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace mc;
namespace {
std::uint64_t fnv(const Bytes& bytes) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (auto byte : bytes) h = (h ^ byte) * 0x100000001b3ull;
    return h;
}

int geometry(const EntityModels& models, const std::filesystem::path& path) {
    std::ifstream in(path);
    std::string layer, animation;
    int test, bad = 0, total[3]{}, same[3]{};
    std::size_t layers = 0, animations = 0, length, vertices = 0;
    std::uint64_t expected;
    std::set<std::pair<std::string, int>> tested;
    while (in >> layer) {
        if (layer == "end") {
            in >> layers >> animations;
            break;
        }
        if (!(in >> animation >> test >> length >> std::hex >> expected >> std::dec)) break;
        const int kind = animation == "-" ? test : 2;
        if (kind < 0 || kind > 2 || !tested.emplace(kind == 2 ? animation : layer, test).second) throw std::runtime_error("중복 검사");
        EntityPose p;
        if (kind == 1) p.translate(0.125f,-1.25f,3.5f).rotateY(137*kDegToRad).scale(-0.8f,-1.25f,0.875f).rotateX(0.37f);
        auto model = models.bake(layer);
        if (kind == 2) models.animate(model, animation, float(test) / 1000, 0.73f);
        Bytes bytes;
        model.render(bytes, p, 0xb00060, 0x30009, 0xb357c194);
        ++total[kind];
        if (!kind) vertices += bytes.size() / 36;
        const auto actual = fnv(bytes);
        if (bytes.size() == length && actual == expected) ++same[kind];
        else if (++bad <= 12) {
            std::printf("다름 %s %s %d 바닐라 %zu/%016llx C++ %zu/%016llx\n", layer.c_str(), animation.c_str(), test, length, expected, bytes.size(), actual);
        }
    }
    if (!in || layers != models.size() || !layers || !animations || layers != std::size_t(total[0]) || total[0] != total[1] ||
        animations * 2 != std::size_t(total[2])) throw std::runtime_error("레이어 정답지 누락");
    std::printf("기본 %d/%d (%zu 정점), 변환 %d/%d, 키프레임 %d/%d\n", same[0],total[0],vertices,same[1],total[1],same[2],total[2]);
    return bad;
}

Nbt value(const std::string& text) {
    Nbt n;
    char* end = nullptr;
    n.real = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end) n.type = Nbt::String, n.text = text;
    else if (text.find('.') == text.npos) n.type = Nbt::Long, n.integer = std::stoll(text);
    else n.type = Nbt::Double;
    return n;
}

void equip(EntityView& v, const std::string& slot, const std::string& item, const std::string& asset) {
    auto& stack = v.equipment[slot];
    stack.item = "minecraft:" + item;
    stack.count = 1;
    auto& eq = stack.components["minecraft:equippable"];
    eq.type = Nbt::Compound;
    eq.fields = {{"slot",value(slot)}, {"asset_id",value("minecraft:" + asset)}};
}

EntityView fixture(const std::string& name, int sample, const std::string& options) {
    EntityView v;
    v.id = 19;
    v.type = name;
    v.light = 0xb00060;
    if (name == "item_frame" || name == "glow_item_frame") v.data["frameModel"] = value("1");
    if (name == "tnt" || name == "falling_block") v.data["blockState"] = value("1");
    if (name == "painting") {
        v.data["width"] = value("3");
        v.data["height"] = value("2");
        v.data["assetId"] = value("front");
    }
    if (name == "fishing_bobber") {
        v.data["appropriateLineWidth"] = value("2");
        auto& line = v.data["lineOriginOffset"];
        line.type = Nbt::List;
        line.list = {value("1.125"), value("2.25"), value("-3.5")};
    }
    v.prevPos = v.pos = {1.25, -0.125, 2.75};
    if (sample) {
        v.tickCount = sample == 1 ? 37 : 86;
        v.partialTick = sample == 1 ? .375f : .75f;
        v.prevPitch = v.pitch = -17;
        v.prevYaw = v.yaw = v.prevHeadYaw = v.headYaw = 53;
        v.prevBodyYaw = v.bodyYaw = 31;
        v.prevWalkSpeed = v.walkSpeed = .625f;
        v.walkPos = 4.75f + v.walkSpeed * (1 - v.partialTick);
        v.hurtTime = sample == 2;
    }
    std::istringstream fields(options);
    for (std::string kv; std::getline(fields, kv, ',');) {
        if (kv == "-") continue;
        const auto eq = kv.find('=');
        std::string k = kv.substr(0, eq), s = kv.substr(eq + 1);
        auto& field = v.data[k];
        field = value(s);
        if (k == "slim") v.slim = true;
        if (k == "pose") v.pose = s;
        if (k == "variant") v.variant = s;
        if (k == "isBaby") v.baby = field.i32() != 0;
        if (k == "isCrouching") v.crouching = true;
        if (k == "isPassenger") v.riding = true;
        if (k == "isFullyFrozen") v.frozen = true;
        if (k == "isAutoSpinAttack") v.spin = true;
        if (k == "isInWater") v.inWater = true;
        if (k == "isInvisible") v.invisible = v.seeInvisible = true;
        if (k == "outlineColor") v.glowing = field.i32() != 0;
        if (k == "leash") v.leashes.push_back({{.25,.375,-.75},{-1,field.number(),1},0xf00020,0x8000b0,true});
        if (k == "ticks") {
            const int n = field.i32();
            v.tickCount -= n;
            v.prevPos[0] -= .125;
            v.startSwing(false, "whack", 6);
            v.prevWalkSpeed = v.walkSpeed = v.walkPos = 0;
            for (int i = 0; i < n; ++i) tick(v);
            v.prevPos = v.pos;
        }
        if (k == "isUpsideDown") v.name = "Dinnerbone";
        if (k == "deathTime") v.deathTime = field.i32();
        if (k == "swimAmount") v.prevSwim = v.swim = float(field.number());
        if (k == "swingAnimation") v.prevAttack = v.attack = float(field.number());
        if (k.find("AnimationState") != k.npos) v.animations[k] = field.i32();
        if (k == "armor") {
            equip(v,"head","iron_helmet","iron");
            equip(v,"chest","diamond_chestplate","diamond");
            equip(v,"legs","iron_leggings","iron");
            equip(v,"feet","leather_boots","leather");
        }
        if (k == "elytra") equip(v,"chest","elytra","elytra");
        if (k == "dye") {
            equip(v,"head","leather_helmet","leather");
            v.equipment["head"].components["minecraft:dyed_color"] = field;
        }
        if (k == "foil") v.equipment["head"].components["minecraft:enchantment_glint_override"] = field;
        if (k == "trim") {
            auto& trim = v.equipment["head"].components["minecraft:trim"];
            trim.type = Nbt::Compound;
            trim.fields = {{"material",value("minecraft:gold")},{"pattern",value("minecraft:sentry")}};
        }
        if (k == "profession") {
            v.variant = "plains";
            v.data["level"] = value("4");
        }
        if (k == "horseGear") {
            equip(v,"body","iron_horse_armor","iron");
            equip(v,"saddle","saddle","saddle");
        }
        if (k == "wolfGear") {
            equip(v,"body","wolf_armor","armadillo_scute");
            auto& stack = v.equipment["body"];
            stack.components["minecraft:damage"] = field;
            stack.components["minecraft:max_damage"] = value("64");
        }
        if (k == "held") {
            v.equipment["mainhand"] = v.equipment["offhand"] = {"minecraft:stick",1,{}};
            if (name == "zombie") v.data["rightArmPose"] = v.data["leftArmPose"] = value("ITEM");
        }
        if (k == "flat") v.data["modelDepth"] = value("0.0625");
        if (k == "itemCount") {
            v.data["minY"] = value("-0.5");
            v.data["modelDepth"] = value("1");
            v.equipment["item"] = {"minecraft:stick",field.i32(),{}};
        }
    }
    // 정답지는 보간된 보행 위상을 사용한다.
    v.data["walkPositionScale"] = value("1");
    return v;
}

struct Count { int cases = 0, same = 0; };

// 렌더 상태를 직접 채우는 경로와 별도로 실제 메타데이터 표를 거친 결과도 대조한다.
EntityView synced(const EntityView& source, const Registries& reg) {
    Entity e;
    e.id = source.id;
    e.type = reg.id("minecraft:entity_type", source.type);
    e.pos = e.old = source.pos;
    e.equipment.insert(source.equipment.begin(), source.equipment.end());
    for (const auto& f : entityType(e.type).fields) {
        if (f.name == "Avatar.DATA_PLAYER_MODE_CUSTOMISATION") e.data.emplace_back(127);
        else e.data.push_back(f.value);
    }
    EntityView v;
    tick(v, e);
    v.light = source.light;
    v.skin = source.skin;
    return v;
}

// 게임에서 쓰는 길(GPU 가 편다, 갑옷은 되풀이한다)이 위에서 바닐라와 견준 길(observe)과 같은가. 같은 개체를 자세를 바꿔 가며 세 번 그린다
struct Direct {
    gpu::Device device{false};
    Features features{device};
    int cases = 0, same = 0;
    std::size_t draws = 0, items = 0;

    void check(const EntityModels& models, EntityView v, EntityCallbacks cb, const std::string& name) {
        struct Seen { int kind; RenderType type; Bytes bytes; };
        using Lists = std::map<std::pair<int, int>, std::vector<Seen>>;
        cb.block = nullptr, cb.mapLabel = nullptr;
        for (int round = 0; round < 3; round++) {
            Lists want, got;
            std::vector<Bytes> wantItems, gotItems;
            auto keep = [](std::vector<Bytes>& to) {
                return [&to](const ItemStack& s, ItemDisplayContext c, const EntityPose& p, int light, int overlay) {
                    Bytes b(s.item.begin(), s.item.end());
                    auto put = [&](const auto& x) { b.insert(b.end(), reinterpret_cast<const std::uint8_t*>(&x), reinterpret_cast<const std::uint8_t*>(&x) + sizeof x); };
                    put(c), put(p.pose), put(p.normal), put(p.trusted), put(light), put(overlay);
                    to.push_back(std::move(b));
                };
            };
            EntityView plain = v;  // 베낀 것은 기억이 없어 처음부터 고른다
            cb.observe = [&](Features::Phase phase, Features::Kind kind, const RenderType& rt, const std::string&, const Bytes& data, int order) {
                if (!data.empty()) want[{order, int(phase)}].push_back({int(kind), rt, data});
            };
            cb.item = keep(wantItems);
            renderEntity(models, plain, nullptr, cb);
            cb.observe = nullptr, cb.item = keep(gotItems);
            features.clear();
            renderEntity(models, v, &features, cb);
            features.inspect([&](int order, Features::Phase phase, Features::Kind kind, float, const RenderType& rt, const Bytes& data) {
                if (!data.empty()) got[{order, int(phase)}].push_back({int(kind), rt, data});
            });
            std::string wrong;
            if (wantItems != gotItems) wrong = "손에 든 것";
            for (const auto& [at, list] : want) {
                const auto& other = got[at];
                if (other.size() != list.size()) wrong += " 수 " + std::to_string(at.first) + ":" + std::to_string(at.second) + " " + std::to_string(list.size()) + "/" + std::to_string(other.size());
                else for (std::size_t i = 0; i < list.size(); i++) {
                    const Seen &a = list[i], &b = other[i];
                    if (a.kind != b.kind || !(a.type == b.type) || a.type.sort != b.type.sort || a.type.vertexSize != b.type.vertexSize) wrong += " 종류 " + a.type.pipeline.str() + "/" + b.type.pipeline.str();
                    else if (a.bytes != b.bytes) wrong += " 정점 " + a.type.pipeline.str();
                }
                draws += list.size();
            }
            if (got.size() != want.size()) wrong += " 단계 수";
            items += wantItems.size(), cases++;
            if (wrong.empty()) same++;
            else if (cases - same <= 12) std::printf("게임 길이 다름 %s %d번째:%s\n", name.c_str(), round + 1, wrong.c_str());
            v.walkPos += 3.1f, v.walkSpeed = 0.7f, v.prevWalkSpeed = 0.4f, v.headYaw += 25, v.bodyYaw += 11, v.pitch -= 20, v.tickCount += 3, v.light = 0x700030;
        }
    }
};

int renderers(const EntityModels& models, const std::filesystem::path& path, bool debug) {
    Direct direct;
    std::ifstream in(path);
    auto vanilla = Pack::open("dev/ref/vanilla");
    Resources resources({vanilla});
    Registries reg("data/registries.tsv", vanilla);
    loadItems("data/item_components.tsv");
    loadEntityTypes("data/entities.tsv", reg);
    std::map<std::string, gpu::Texture> handles;
    EntityCallbacks cb;
    cb.resources = &resources;
    cb.texture = [&](const std::string& key) { return &handles[key]; };
    cb.sprite = [](const std::string& name) {
        return name == "front" || name == "block/fire_0" ? Float4{.25f,.5f,.625f,.75f} : Float4{.125f,.25f,.25f,.375f};
    };
    cb.paletted = [](const std::string& base, const std::string& palette) {
        return std::make_pair(splitId(base).second + "/" + splitId(palette).second, Float4{.25f,.5f,.625f,.75f});
    };
    cb.map = [](int id) {
        return EntityMap{"map/" + std::to_string(id), {{-35,19,3,true,"textures/atlas/map_decorations.png","map label",{.25f,.5f,.625f,.75f},48}}};
    };
    std::map<std::string, Count> counts;
    std::set<std::string> pending;
    std::size_t checked = 0, draws = 0, vertices = 0, total = 0, expectedDraws = 0, expectedVertices = 0;
    int bad = 0, syncCount = 0, syncSame = 0;
    std::size_t orderSame = 0, outlines = 0, water = 0, dissolve = 0;
    std::map<int, int> orders;
    bool replay = false;
    for (std::string line; std::getline(in, line);) {
        std::istringstream row(line);
        std::string type, options;
        int sample;
        row >> type;
        if (type == "types") {
            for (std::string id; row >> id;) if (!pending.insert(id).second) throw std::runtime_error("중복 엔티티 종류");
            continue;
        }
        if (type == "end") {
            row >> total >> expectedDraws >> expectedVertices;
            break;
        }
        if (!pending.count(type) || !(row >> sample >> options)) throw std::runtime_error("렌더러 정답지 형식 오류");
        auto v = fixture(type, sample, options);
        v.skin = &handles["skin"];
        if (v.i("cape")) v.cape = &handles["cape"];
        std::vector<std::string> want, actual;
        for (std::string part; row >> part;) want.push_back(part);
        if (want.empty()) throw std::runtime_error("제출 정답 누락");
        if (want.size() == 1 && want.front() == "empty") want.clear();
        cb.observe = [&](Features::Phase phase, Features::Kind kind, const RenderType& rt, const std::string& texture, const Bytes& data, int order) {
            std::ostringstream record;
            record << order << ':' << int(phase) << ':' << int(kind) << ':' << rt.pipeline.str() << ':';
            auto binding = [&](const char* key, const gpu::Texture* tex) {
                if (!tex) return;
                for (const auto& [name, handle] : handles) if (&handle == tex) {
                    record << key << '=' << name << ',';
                    return;
                }
                throw std::runtime_error("바인딩 텍스처 누락");
            };
            binding("DissolveMaskSampler", rt.mask);
            binding("GlintSampler", rt.glint);
            if (rt.texture != (texture.empty() ? nullptr : &handles[texture])) record << "handle?";
            record << (texture.empty() ? "-" : texture) << ':' << int(rt.sort) << ':' << rt.vertexSize << ':' << data.size() << ':' << std::hex << fnv(data);
            actual.push_back(record.str());
            if (replay) return;
            ++orders[order];
            if (actual.size() <= want.size() && want[actual.size()-1].find(std::to_string(order) + ":") == 0) ++orderSame;
            if (phase == Features::Outline) ++outlines;
            if (phase == Features::WaterMask) ++water;
            if (rt.mask) ++dissolve;
            vertices += data.size() / rt.vertexSize;
            ++draws;
            if (debug && actual.size() <= want.size() && want[actual.size()-1] != actual.back()) {
                std::ifstream file("build/entity_models/r"+std::to_string(checked)+"_"+std::to_string(actual.size())+".raw", std::ios::binary);
                Bytes reference{std::istreambuf_iterator<char>(file), {}};
                for (std::size_t k = 0; k < data.size() && k < reference.size(); ++k) if (data[k] != reference[k]) {
                    if (k%rt.vertexSize < 12) {
                        float ref, got;
                        std::memcpy(&ref, &reference[k & ~std::size_t(3)], 4);
                        std::memcpy(&got, &data[k & ~std::size_t(3)], 4);
                        std::printf("%.9g != %.9g ",ref,got);
                    }
                    std::printf("  #%zu.%zu 정점 %zu+%zu 바닐라 %02x C++ %02x\n",checked,actual.size(),k/rt.vertexSize,k%rt.vertexSize,reference[k],data[k]);
                    break;
                }
            }
        };
        cb.shadowBlock = [&](int x, int y, int z) { return EntityShadowBlock{v.i("shadow") && x == 1 && y == -2 && z == 2 ? 15 : 0}; };
        auto probe = [&](const std::string& id, const EntityPose& pose, int light, int overlay, int order = 0) {
            Bytes data;
            models.bake("arrow").render(data, pose, light, overlay);
            RenderType rt;
            rt.pipeline = "entity_cutout";
            rt.texture = cb.texture("probe/" + id);
            cb.observe(Features::Solid, Features::Model, rt, "probe/" + id, data, order);
        };
        cb.item = [&](const ItemStack&, ItemDisplayContext context, const EntityPose& p, int light, int overlay) {
            EntityPose pose = p;
            pose.translate(-.5f, -.5f, -.5f);
            probe(kItemDisplayContexts[int(context)], pose, light, overlay);
        };
        cb.block = [&](int, const EntityPose& pose, int light, int overlay) { probe("block", pose, light, overlay); };
        cb.mapLabel = [&](const std::string&, const EntityPose& pose, int light, int order) { probe("map_label", pose, light, kNoOverlay, order); };
        try {
            if (!renderEntity(models, v, nullptr, cb)) actual.emplace_back("미구현");
        } catch (const std::exception& e) { actual.emplace_back(e.what()); }
        if (sample == 0 && (options == "-" || options == "held=1" || options == "armor=1" || options == "variant=temperate") &&
            (type == "player" || type == "mannequin" || type == "armor_stand" || type == "skeleton" || type == "zombie" ||
             type == "cow" || type == "pig" || type == "chicken")) {
            std::vector<std::string> first;
            first.swap(actual);
            replay = true;
            ++syncCount;
            if (renderEntity(models, synced(v, reg), nullptr, cb) && actual == want) ++syncSame;
            else std::printf("동기화 다름 %s %s\n", type.c_str(), options.c_str());
            replay = false;
            first.swap(actual);
        }
        direct.check(models, v, cb, type + " " + options);
        ++checked;
        auto& c = counts[type];
        ++c.cases;
        if (actual == want) ++c.same;
        else if (++bad <= 10 || debug) {
            std::size_t i = 0;
            while (i < want.size() && i < actual.size() && want[i] == actual[i]) ++i;
            std::printf("다름 #%zu %s %d %s [%zu] 바닐라 %s / C++ %s\n",checked-1,type.c_str(),sample,options.c_str(),i+1,
                i < want.size() ? want[i].c_str() : "-", i < actual.size() ? actual[i].c_str() : "-");
        }
    }
    for (const auto& [name, c] : counts) {
        std::printf("%s %d/%d\n",name.c_str(),c.same,c.cases);
        if (c.same == c.cases) pending.erase(name);
    }
    std::printf("순서 %zu/%zu", orderSame, expectedDraws);
    for (const auto& [order, count] : orders) std::printf(" %d번 %d개", order, count);
    std::printf("\n외곽선 %zu, 물 가림판 %zu, 소멸 마스크 %zu\n", outlines, water, dissolve);
    std::printf("메타데이터 경유 %d/%d\n미검증 또는 불일치 %zu종",syncSame,syncCount,pending.size());
    for (const auto& id : pending) std::printf(" %s",id.c_str());
    std::printf("\n렌더러 %zu종, 상태 %zu/%zu, 제출 %zu/%zu, 정점 %zu/%zu\n",counts.size(),checked-bad,checked,draws,expectedDraws,vertices,expectedVertices);
    std::printf("게임 길 %d/%d, 제출 %zu개, 손에 든 것 %zu개\n", direct.same, direct.cases, direct.draws, direct.items);
    if (!total || total != checked || !expectedDraws || !expectedVertices) throw std::runtime_error("렌더러 정답지 누락");
    return bad || direct.same != direct.cases || !syncCount || syncSame != syncCount || orderSame != expectedDraws || draws != expectedDraws || vertices != expectedVertices;
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    auto models = EntityModels::load(argc > 1 ? argv[1] : L"data/entity_models.bin");
    int bad = geometry(models, argc > 2 ? argv[2] : L"build/entity_layers.tsv");
    bad += renderers(models, argc > 3 ? argv[3] : L"build/entity_render.tsv", argc > 4);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("오류 %s\n", e.what());
    return 2;
}
