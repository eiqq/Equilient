#include "../hands.h"
#include "../blocks.h"
#include "../item_codec.h"

#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {
using namespace mc;
using Hands = FirstPersonHands;

ItemStack stack(const std::string& id) {
    if (id == "air") return {};
    if (id == "pair") return newItemStack("minecraft:apple", 2);
    if (id == "charged") {
        auto item = newItemStack("minecraft:crossbow");
        item.components["minecraft:charged_projectiles"] = parseSnbt("[{id:\"minecraft:arrow\"}]");
        return item;
    }
    if (id == "worn" || id == "guard") {
        auto item = newItemStack("minecraft:iron_sword");
        if (id == "worn") item.components["minecraft:damage"] = parseSnbt("8");
        else item.components["minecraft:blocks_attacks"] = newItemStack("minecraft:shield").components.at("minecraft:blocks_attacks");
        return item;
    }
    auto item = newItemStack("minecraft:" + id);
    if (id == "filled_map") item.components["minecraft:map_id"] = parseSnbt("7");
    return item;
}

bool equal(const ItemStack& a, const ItemStack& b) {
    if (a.item != b.item || a.count != b.count || a.components.size() != b.components.size()) return false;
    for (const auto& [key, value] : a.components) {
        auto other = b.component(key);
        if (!other || snbt(value) != snbt(*other)) return false;
    }
    return true;
}

struct Draw {
    std::string key;
    Bytes bytes;
};

struct Checks {
    EntityModels models = EntityModels::load("data/entity_models.bin");
    Blocks blocks{"data/blocks.tsv"};
    Hud3d::Callbacks cb;
    Hands equipped, swinging;
    ScreenEffects activation;
    LegacyRandom random{1234};
    std::vector<Draw> draws;
    int line = 0, problems = 0, passed = 0, batches = 0, matched = 0, vertices = 0, exact = 0;
    int ticks = 0, poses = 0, overlays = 0, views = 0, swings = 0, layers = 0, blocking = 0;
    std::string inputs;
    bool ok = true;

    Checks() {
        cb.observe = [&](Features::Phase phase, Features::Kind kind, const RenderType& type, std::string texture, const Bytes& bytes, int order) {
            if (texture.compare(0,10,"minecraft:") == 0) texture.erase(0,10);
            std::ostringstream key;
            key << phase << ',' << kind << ',' << type.pipeline.str() << ',' << texture << ',' << type.sort << ',' << type.vertexSize;
            if (order != 0) fail("order=" + std::to_string(order));
            draws.push_back({key.str(),bytes});
        };
        cb.item = [&](const ItemStack& item, ItemDisplayContext context, const EntityPose& p, int light, int overlay) {
            const std::string where = kItemDisplayContexts[int(context)];
            // 같은 모델을 세 문맥에 넣어 자세와 법선을 따로 본다.
            Bytes bytes;
            auto local = p;
            local.translate(-.5f,-.5f,-.5f);
            models.bake("arrow").render(bytes,local,light,overlay);
            RenderType type;
            type.pipeline = "entity_cutout";
            cb.observe(Features::Solid, Features::Model, type, "probe/"+where, bytes, 0);
            ItemGeometry model = probe();
            ItemRender result;
            result.context = where == "fixed" ? ItemDisplayContext::Fixed : where == "firstperson_lefthand" ?
                ItemDisplayContext::FirstPersonLeftHand : ItemDisplayContext::FirstPersonRightHand;
            JomlMatrix identity;
            auto& layer = result.layers.emplace_back();
            layer.model = &model;
            layer.display = &model.display[std::size_t(result.context)];
            layer.local = &identity;
            cb.submitItem(item,result,p,light,overlay,nullptr);
        };
    }

    ItemGeometry probe() const {
        static const Sprite sprite = [] { Sprite s; s.atlas = "minecraft:items"; return s; }();
        ItemGeometry model;
        auto& q = model.quads.emplace_back();
        q.direction = Direction::South;
        q.sprite = &sprite;
        for (int i = 0; i < 4; ++i) {
            q.pos[i][0] = q.uv[i][0] = i == 1 || i == 2 ? 1.f : 0.f;
            q.pos[i][1] = q.uv[i][1] = i >= 2 ? 1.f : 0.f;
            q.pos[i][2] = .25f;
        }
        return model;
    }
    void layerCase(std::istream& in) {
        ++layers;
        std::string foil;
        int direction;
        bool left,clear;
        in >> foil >> direction >> left >> clear;
        if (!in || direction < 0 || direction >= 6) throw std::runtime_error("Q 형식 오류");
        auto model = probe();
        auto& q = model.quads.front();
        q.direction = Direction(direction);
        q.layer = clear ? Layer::Translucent : Layer::Cutout;
        q.tintIndex = 0;
        q.lightEmission = 9;
        ItemRender result;
        result.context = left ? ItemDisplayContext::FirstPersonLeftHand : ItemDisplayContext::FirstPersonRightHand;
        JomlMatrix identity;
        const ItemTransform display{true,{12,83,-23},{.25f,-.125f,.5f},{.75f,.5f,1.25f}};
        auto& l = result.layers.emplace_back();
        l.model = &model;
        l.display = &display;
        l.local = &identity;
        l.foil = foil == "SPECIAL" ? FoilType::Special : foil == "STANDARD" ? FoilType::Standard : FoilType::None;
        l.tints = {0xff32ab7cu};
        EntityPose p;
        p.translate(.5625f,-.375f,-.75f);
        cb.submitItem({},result,p,0xb00030,kNoOverlay,nullptr);
    }

    void fail(const std::string& why) {
        if (ok && problems++ < 12) std::cerr << line << "행 " << inputs << "\n  " << why << '\n';
        ok = false;
    }
    void compare(float actual, float expected, const std::string& label) {
        if (std::memcmp(&actual,&expected,sizeof actual)) {
            std::ostringstream s;
            s << label << std::hexfloat << " java=" << expected << " cpp=" << actual;
            fail(s.str());
        }
    }
    void tick(std::istream& in) {
        ++ticks;
        Hands::Input input;
        std::string a,b;
        int use, used;
        in >> a >> b >> input.busy >> use >> used >> input.swapScale >> input.properties[0].handAnimationOnSwap >> input.properties[1].handAnimationOnSwap;
        if (!in || use < -1 || use > 1 || used < -1 || used > 1) throw std::runtime_error("T 형식 오류");
        input.items[0] = stack(a);
        input.items[1] = stack(b);
        equipped.itemUsed(Hands::Hand(used));
        equipped.tick(input);
        for (const auto& slot : equipped.slots) {
            float before, now;
            in >> before >> now;
            if (!in) throw std::runtime_error("장비 높이 오류");
            compare(slot.previous,before,"oldHeight");
            compare(slot.height,now,"height");
        }
        bool main,off;
        in >> a >> b >> main >> off;
        if (!equal(equipped.slots[0].visible,stack(a)) || !equal(equipped.slots[1].visible,stack(b))) fail("visible");
        if (equipped.selection(Hands::Hand(use)) != std::array<bool,2>{main,off}) fail("selection");
    }
    static Hands::Swing swingType(const std::string& type) {
        if (type == "none" || type == "null") return Hands::Swing::None;
        if (type == "whack") return Hands::Swing::Whack;
        if (type == "stab") return Hands::Swing::Stab;
        throw std::runtime_error("알 수 없는 동작 " + type);
    }
    void swingTick(std::istream& in) {
        ++swings;
        int request,duration,active;
        std::string type,current;
        bool accepted;
        float previous,value,partial,animation;
        in >> request >> type >> duration >> accepted >> active >> current >> previous >> value >> partial >> animation;
        if (!in) throw std::runtime_error("A 형식 오류");
        if ((request >= 0 && swinging.startSwing(Hands::Hand(request),swingType(type),duration)) != accepted) fail("startSwing");
        swinging.tick({});
        if (swinging.attack.hand != active || (active >= 0 && swinging.attack.type != swingType(current))) fail("currentSwing");
        compare(swinging.attack.previous,previous,"oldAnimation");
        compare(swinging.attack.value,value,"animation");
        compare(swinging.swingAnimation(partial),animation,"swingAnimation");
    }
    void pose(std::istream& in) {
        ++poses;
        Hands::Frame f;
        Hands hands;
        Hands::Input tickInput;
        std::string a,b,swing;
        int hand,use;
        bool map,rotated;
        in >> a >> b;
        tickInput.items[0] = stack(a);
        tickInput.items[1] = stack(b);
        hands.tick(tickInput);
        in >> f.leftHanded >> f.slim >> f.leftSleeve >> f.rightSleeve >> f.invisible >> f.spin >> f.scoping
           >> f.partialTick >> f.viewX >> f.viewY >> hands.xBob >> hands.yBob >> f.xRot >> hands.attack.value >> swing
           >> hand >> use >> f.remaining >> f.feedback >> f.duration[0] >> f.duration[1] >> f.charge[0] >> f.charge[1];
        for (auto& s : hands.slots) in >> s.previous >> s.height >> s.scale;
        in >> map >> f.light >> rotated;
        if (!in || use < -1 || use > 1 || hand < 0 || hand > 1) throw std::runtime_error("H 형식 오류");
        f.use = Hands::Hand(use);
        hands.oldXBob = hands.xBob;
        hands.oldYBob = hands.yBob;
        hands.attack.previous = hands.attack.value;
        hands.attack.hand = swing == "null" ? Hands::Neither : Hands::Hand(hand);
        hands.attack.type = swingType(swing);
        cb.map = [map](int id) {
            Hands::Map data;
            if (map) {
                data.texture = "map_"+std::to_string(id);
                for (int i = 0; i < 2; ++i) data.decorations.push_back({i*50-33,66-i*71,i*7+3,
                    "textures/atlas/map_decorations.png","",{.125f,.25f,.375f,.5f},0});
            }
            return data;
        };
        Camera c;
        if (rotated) c.look({},f.viewY,f.viewX);
        FirstPersonView view;
        view.player = false;
        const auto base = view.handPose(c.view,Options{});
        hands.submit(f,models,nullptr,cb,base);
        // 자바가 추출한 값과 스택에서 직접 구한 값이 같은 자세를 만드는지 확인한다.
        auto extracted = std::move(draws);
        draws.clear();
        f.scoping = false;
        for (int& duration : f.duration) duration = -1;
        hands.submit(f,models,nullptr,cb,base);
        if (draws.size() != extracted.size()) fail("사용 동작의 제출 수");
        for (std::size_t i = 0; i < draws.size() && i < extracted.size(); ++i)
            if (draws[i].key != extracted[i].key || draws[i].bytes != extracted[i].bytes) fail("사용 동작의 기본 자세");
        draws = std::move(extracted);
    }
    void screen(std::istream& in) {
        ++overlays;
        ScreenEffects::Input s;
        in >> s.hasPlayer >> s.sleeping >> s.firstPerson >> s.spectator >> s.hideGui >> s.block >> s.eyeInWater >> s.onFire;
        for (float& x : s.blockUv) in >> x;
        for (float& x : s.fireUv) in >> x;
        int remaining;
        float x,y,w,h;
        in >> s.brightness >> s.yaw >> s.pitch >> remaining >> x >> y >> w >> h >> s.partialTick;
        if (!in || h <= 0) throw std::runtime_error("S 형식 오류");
        s.aspect = w/h;
        if (remaining == 40) activation.activate(stack("totem_of_undying"),random);
        if (remaining != activation.ticks) fail("activation ticks");
        if (remaining) {
            compare(activation.offX,x,"offX");
            compare(activation.offY,y,"offY");
        }
        activation.submit(s,nullptr,cb);
        activation.tick();
    }
    void blockCase(std::istream& in) {
        ++blocking;
        ScreenEffects::Head head;
        float yaw,pitch,aspect;
        int expected;
        std::array<int,8> cells;
        in >> head.eye[0] >> head.eye[1] >> head.eye[2] >> yaw >> pitch >> head.cullFov >> aspect >> head.noPhysics;
        for (auto& id : cells)
            if (!(in >> id) || id < 0 || id >= blocks.size()) throw std::runtime_error("블록 번호 오류");
        in >> expected;
        if (!in) throw std::runtime_error("B 형식 오류");
        Camera camera;
        camera.look(head.eye,yaw,pitch);
        head.view = camera.view;
        head.depthFar = 1024;
#if MC >= 260400
        head.camera = head.eye;
#endif
        const int state = head.blockingState(blocks,aspect,[&](int x,int y,int z) { return cells.at(x+2*y+4*z); });
        if (state != expected) fail("가림 블록 java="+std::to_string(expected)+" cpp="+std::to_string(state));
    }
    void view(std::istream& in) {
        ++views;
        FirstPersonView v;
        Options o;
        float fov,w,h;
        in >> v.living >> v.player >> v.dead >> v.hurtTime >> v.hurtDuration >> v.deathTime >> v.hurtDir >> v.walk >> v.bob
           >> o.bobView >> o.damageTiltStrength >> v.portal >> v.nausea >> o.screenEffectScale >> v.angle >> fov >> w >> h >> v.depthFar >> v.fluid >> o.fovEffectScale;
        if (!in || h <= 0) throw std::runtime_error("V 형식 오류");
        const auto base = Mat4::perspective(fov,w/h,.05f,v.depthFar);
        for (const auto& m : {v.hudProjection(w/h,o),v.levelProjection(base,o)}) {
            for (int i = 0; i < 16; ++i) {
                float expected;
                if (!(in >> expected)) throw std::runtime_error("행렬 형식 오류");
                compare(m.m[i],expected, "matrix["+std::to_string(i)+"]");
            }
        }
    }
    void batch(std::size_t index, const std::string& token) {
        const auto pos = token.rfind(',');
        const auto key = token.substr(0,pos);
        const int stride = std::stoi(key.substr(key.rfind(',')+1));
        const auto hex = token.substr(pos+1);
        if (pos == token.npos || stride <= 0 || hex.empty() || hex.size() % (stride*2)) throw std::runtime_error("정점 형식 오류");
        const int count = int(hex.size()/2)/stride;
        ++batches;
        vertices += count;
        if (index >= draws.size()) return fail("누락 " + key);
        const auto& draw = draws[index];
        if (draw.key != key) return fail("java=" + key + " cpp=" + draw.key);
        if (draw.bytes.size()*2 != hex.size()) return fail(key+" 정점 수 java="+std::to_string(count)+" cpp="+std::to_string(draw.bytes.size()/stride));
        constexpr char digits[] = "0123456789abcdef";
        bool same = true;
        for (int i = 0; i < count; ++i) {
            bool match = true;
            for (int j = 0; j < stride; ++j) {
                const auto k = std::size_t(i*stride+j);
                const auto actual = draw.bytes[k];
                if (digits[actual/16] != hex[2*k] || digits[actual%16] != hex[2*k+1]) {
                    if (same) {
                        std::ostringstream message;
                        message << key << " 정점 " << i << " 바이트 " << j << " java=" << hex.substr(2*k,2) << " cpp=" << std::hex << int(actual);
                        fail(message.str());
                    }
                    same = match = false;
                    break;
                }
            }
            if (match) ++exact;
        }
        if (same) ++matched;
    }

    int run(std::istream& file) {
        std::string row;
        while (std::getline(file,row)) {
            ++line;
            draws.clear();
            ok = true;
            std::istringstream fields(row);
            std::getline(fields,inputs,'\t');
            std::istringstream in(inputs);
            std::string type,extra;
            in >> type;
            if (type == "end") {
                int total,batchCount,vertexCount;
                if (!(in >> total >> batchCount >> vertexCount) || in >> extra || total != line-1 || batchCount != batches || vertexCount != vertices ||
                    ticks == 0 || poses == 0 || overlays == 0 || views == 0 || swings == 0 || layers == 0 || !blocking || !vertices ||
                    std::getline(file,row)) throw std::runtime_error("정답지 합계 오류");
                if (activation.ticks != 0 || !activation.item.empty()) throw std::runtime_error("발동 아이템이 남아 있음");
                std::cout << "장비 틱 " << ticks << ", 휘두르기 틱 " << swings << ", 손 " << poses << ", 화면 " << overlays << ", 시점 " << views
                          << ", 아이템 층 " << layers << ", 가림 " << blocking << "\n상태 " << passed << "/" << total
                          << ", 제출 " << matched << "/" << batches << ", 정점 " << exact << "/" << vertices << '\n'
                          << "미검증: 실제 팩의 아이템·특수 모델, 지도 픽셀과 이름, 월드 밝기·열린 셜커 상자, GPU 합성\n";
                return problems ? 1 : 0;
            }
            if (type == "H") pose(in);
            else if (type == "S") screen(in);
            else if (type == "T") tick(in);
            else if (type == "V") view(in);
            else if (type == "A") swingTick(in);
            else if (type == "Q") layerCase(in);
            else if (type == "B") blockCase(in);
            else throw std::runtime_error("알 수 없는 검사 " + type);
            if (!in || in >> extra) throw std::runtime_error("정답지 형식 오류 " + inputs);
            std::size_t index = 0;
            while (std::getline(fields,extra,'\t')) batch(index++,extra);
            if (index < draws.size()) fail("추가 제출 " + draws[index].key);
            if (ok) ++passed;
        }
        throw std::runtime_error("정답지 끝 표시 없음");
    }
};
}  // namespace

int main(int argc, char** argv) try {
    std::ifstream file(argc > 1 ? argv[1] : "build/hands/hands.tsv");
    if (!file) throw std::runtime_error("dev/tools/oracle.sh Hands build/hands/hands.tsv");
    mc::loadItems("data/item_components.tsv");
    return Checks{}.run(file);
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
