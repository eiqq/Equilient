#include "../block_entity_render.h"
#include "../entity_scene.h"
#include "../hands.h"
#include "../gui.h"
#include "../model_drawer.h"
#include "../interaction.h"
#include "../raycast.h"
#include <fstream>
#include <iostream>
#include <sstream>
#include "../maps.h"
#include "../third_person.h"
#include "../gen/packet_ids.h"
#include <iomanip>
#include "../gizmos.h"
#include "../encode.h"
#include "../http.h"
#include "../skins.h"
#include <thread>

namespace {
using namespace mc;
// 다시 보기의 스킨: 받아 둔 것만 쓰고 묻지 않는다. 없던 것은 서버로 돌아온 다음에 다시 찾는다 (여기서는 그때 생긴 파일로 본다)
int verifySkins(gpu::Device& device) {
    namespace fs = std::filesystem;
    const auto vanilla = Pack::open("dev/ref/vanilla");
    Resources resources({vanilla});
    Textures textures(device, resources);
    Skins skins(textures);
    const fs::path had = std::exchange(Skins::folder, fs::path("build/skins_check"));
    fs::remove_all(Skins::folder);
    const std::string hash(64, 'e'), text = R"({"textures":{"SKIN":{"url":"http://textures.minecraft.net/texture/)" + hash + "\"}}}";
    const Nbt profile = parseSnbt("{name:\"A\",properties:[{name:\"textures\",value:\"" + base64(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()) + "\",signature:\"x\"}]}");
    const int calls = httpRequests;
    const auto shown = [&] {  // 뒤의 일이 끝난 다음에 무엇이 보이나
        std::string id;
        for (int i = 0; i < 40 && id.rfind("skin:", 0) != 0; i++) id = skins.get(profile, {}, true).bodyId, std::this_thread::sleep_for(std::chrono::milliseconds(5)), skins.poll();
        return id;
    };
    int failed = 0;
    skins.offline = true;
    failed += shown().rfind("skin:", 0) == 0 || httpRequests != calls;
    const auto png = vanilla->read("assets/minecraft/textures/entity/player/wide/steve.png");
    fs::create_directories(Skins::folder / "ee"), std::ofstream(Skins::folder / "ee" / hash, std::ios::binary) << png.value();
    skins.offline = false;
    failed += shown().rfind("skin:", 0) != 0 || httpRequests != calls;
    fs::remove_all(std::exchange(Skins::folder, had));
    std::cout << "다시 보기의 스킨: 실패 " << failed << ", 물은 수 " << httpRequests - calls << '\n';
    return failed;
}
int verifyMaps(const std::filesystem::path& dir, gpu::Device& device) {
    std::ifstream input(dir / "maps.bin",std::ios::binary);
    if (!input) throw std::runtime_error("maps.bin을 열 수 없음");
    const Bytes data{std::istreambuf_iterator<char>(input),{}};
    Reader r(data);
    Resources resources({Pack::open("dev/ref/vanilla")});
    Textures textures(device,resources);
    Atlas icons(resources,"map_decorations"), gui(resources,"gui");
    FontManager fonts(resources,"dev/natives/freetype.dll");
    Font font(fonts);
    Language language;
    Maps maps;
    maps.reload({device,textures,icons,fonts,font,language});
    const auto models = EntityModels::load("data/entity_models.bin");
    EntityCallbacks frame;
    FirstPersonHands::Callbacks hand;
    maps.bind(frame);
    maps.bind(hand);
    Features features(device);
    GuiRenderer renderer;
    ItemStack stack = newItemStack("minecraft:filled_map");
    stack.components["minecraft:map_id"] = parseSnbt("321");
    int failed = 0, packets = 0, pixels = 0, vertices = 0, batches = 0, fast = 0;
    auto check = [&](bool ok, const char* name) {
        if (!ok) ++failed, std::cerr << "지도 " << name << " 실패\n";
    };
    auto compare = [&](const Bytes& actual, int stride, int scene, const char* kind) {
        const auto size = std::size_t(r.i32());
        const auto* wanted = r.take(size);
        std::size_t i = 0;
        while (i < size && i < actual.size() && wanted[i] == actual[i]) ++i;
        if (i != size || actual.size() != size) {
            ++failed;
            std::cerr << "지도 " << scene << ' ' << kind << " 바이트 " << i << " 크기 " << actual.size() << '/' << size;
            if (i < size && i < actual.size()) std::cerr << " 값 " << int(actual[i]) << '/' << int(wanted[i]);
            std::cerr << '\n';
        } else ++batches, vertices += int(size)/stride;
    };
    auto draws = [&] {
        for (int i=0; i<16; ++i) {
            features.clear();
            Bytes surface, labels;
            if (i<12) {
                EntityView v;
                v.type = i&1 ? "glow_item_frame" : "item_frame";
                v.invisible = (i&2) != 0;
                v.light = 0xb00030;
                v.pos = v.prevPos = {2.75,-3.125,.75};
                v.data.set("direction",i%6);
                v.data.set("rotation",i%8);
                v.equipment["item"] = stack;
                check(renderEntity(models,v,&features,frame),"액자");
            } else if (i==12) {
                FirstPersonHands hands;
                auto& slot = hands.slots[0];
                slot.visible = stack;
                slot.previous = slot.height = 1;
                FirstPersonHands::Frame f;
                f.invisible = true;
                f.xRot = 33;
                f.light = 0xb00030;
                hands.submit(f,models,&features,hand);
            } else {
                GuiGraphics g(854,480,1,gui,fonts,font,language);
                maps.picture(g,stack,{71,17,0,0},i==13?.226f:i==14?.34f:.45f);
                for (const auto& draw : renderer.prepare(g).draws) {
                    auto& list = draw.lightmap ? labels : surface;
                    check(draw.pipeline == (draw.lightmap ? "gui_text" : "gui_textured"),"제작대 파이프라인");
                    list.insert(list.end(),draw.vertices.begin(),draw.vertices.end());
                }
            }
            auto collect = [&](int order, Features::Phase phase, Features::Kind kind, float, const RenderType& t, const Bytes& bytes) {
                const bool label = kind == Features::Text;
                check(t.vertexSize == 28 && t.pipeline == "text" && !t.sort &&
                    (label ? order == 1 && phase == Features::Texts && t.texture : order == 0 && phase == Features::TranslucentCustom &&
                            kind == Features::Custom),"제출 차례");
                auto& list = label ? labels : surface;
                list.insert(list.end(),bytes.begin(),bytes.end());
            };
            features.inspect(collect);
            if (i < 12) {
                EntityPose p;
                for (auto& n : p.pose.m) n = r.f32();
                auto reference = std::make_pair(std::move(surface),std::move(labels));
                surface.clear(), labels.clear(), features.clear();
                check(Maps::submitFrame(&features,frame,321,p,i&1 ? 15728850 : 0xb00030),"직접 제출");
                features.inspect(collect);
                if (reference.first == surface && reference.second == labels) ++fast;
                else check(false,"두 액자 경로의 정점");
            }
            const int stride = i < 13 ? 28 : 24;
            compare(surface,stride,i,"그림");
            compare(labels,stride,i,"글자");
        }
    };
    check(!maps.info(321) && frame.map(321).texture.empty() && hand.map(321).texture.empty(),"미수신");
    const int count = r.i32();
    if (count != 12) throw std::runtime_error("지도 패킷 수");
    for (int i=0; i<count; ++i) {
        const auto size = std::size_t(r.i32());
        const auto* packet = r.take(size);
        maps.beginFrame(features);
        const auto before = maps.uploads();
        check(maps.handle({packets::play_in::MAP_ITEM_DATA,Bytes(packet,packet+size)}),"패킷 종류");
        check(maps.uploads()==before,"보이지 않는 지도");
        // 폭을 재는 순서대로 글꼴 페이지가 채워진다. 오라클과 같이 액자를 손보다 먼저 본다.
        const auto& texture = textures.get(fullId(maps.frame(321).texture));
        const auto actual = device.read(*texture.texture);
        const auto* expected = r.take(65536);
        if (actual.size()==65536 && !std::memcmp(expected,actual.data(),65536)) pixels += 16384;
        else check(false,"RGBA");
        const int scale = r.u8();
        const bool locked = r.boolean();
        const int decorations = r.i32();
        if (i==0) draws();
        const auto& map = maps.hand(321);
        check(maps.info(321)==std::pair{scale,locked} && map.texture=="map/321","축척·잠금");
        check(int(map.decorations.size())==decorations,"장식 교체");
        check(maps.uploads()==before+(i==0 || i==4 || i>=6 ? 1 : 0),"픽셀 변경 횟수");
        ++packets;
    }
    check(!r.remaining() && batches==32 && fast==12,"정답지");
    auto patch = [&](int id, int c) {
        Writer w;
        w.varint(id).u8(0).boolean(false).boolean(false).u8(1).u8(1).u8(123).u8(45).varint(1).u8(c);
        maps.apply(Reader(w.data));
    };
    // 보이지 않을 때 두 패치, 한 화면에서 두 번, 다음 화면에 같은 색과 투명색 별칭을 시험한다.
    const auto start = maps.uploads();
    for (int id=0; id<200; ++id) patch(id,10), patch(id,11);
    check(start==maps.uploads(),"벽 업로드 지연");
    for (int i=0; i<3; ++i) {
        maps.beginFrame(features);
        features.clear();
        for (int id=0; id<200; ++id) {
            if (i==1) patch(id,12), patch(id,11);
            if (i==2) patch(id,11);
            const auto& m = maps.frame(id);
            check(!m.texture.empty() && m.texture==frame.map(id).texture,"액자 재사용");
            if (!i) patch(id,12);
            check(maps.frame(id).texture==m.texture,"같은 프레임");
            check(Maps::submitFrame(&features,frame,id,{},kFullBright),"벽 제출");
        }
        int quads = 0;
        features.inspect([&](int, Features::Phase, Features::Kind, float, const RenderType& t, const Bytes& bytes) {
            if (t.texture && t.texture->width==128 && t.texture->height==128 && bytes.size()==112) ++quads;
        });
        check(quads==200,"벽 정점");
        check(maps.uploads()==start+200,"벽 중복 업로드");
    }
    maps.beginFrame(features);
    patch(123,0);
    maps.frame(123);
    patch(123,9);
    maps.frame(123);
    check(maps.uploads()==start+201,"프레임 중간 패치");
    maps.beginFrame(features);
    maps.frame(123);
    const auto bytes = device.read(*textures.get("minecraft:map/123").texture);
    check(maps.uploads()==start+202 && !std::memcmp(&bytes[4*(45*128+123)],&Maps::rgba[9],4),"다음 프레임 업로드");
    patch(201,1);
    maps.frame(201);
    maps.beginFrame(features);
    patch(201,2);
    maps.frame(201);
    check(maps.uploads()==start+203,"같은 투명색");
    for (const Bytes& b : {Bytes{0,0,0,0,2,2,127,0,4,1,2,3,4},Bytes{0,0,0,0,2,2,0,0,3,1,2,3},Bytes{0,0,0,1,1,123,0,0,0,0,0}}) {
        try { maps.apply(Reader(b)); check(false,"잘못된 패킷"); } catch (const ProtocolError&) {}
    }
    maps.handle({packets::play_in::RESPAWN,{}});
    check(maps.info(321).has_value(),"차원 이동 지도 유지");
    maps.handle({packets::play_in::LOGIN,{}});
    check(!maps.info(321),"접속 초기화");
    patch(321,11);
    check(maps.info(321)==std::pair{0,false},"지도 번호 재사용");
    maps.clear();
    check(!maps.info(321),"지도 지우기");
    std::cout << "지도 " << packets << "패킷 " << pixels << "/" << 16384*count << "픽셀, "
              << batches << "/32묶음 " << vertices << "정점, 직접 제출 " << fast << "/12, 액자 200개, 실패 " << failed << '\n';
    return failed;
}
int verifyGlow(const std::filesystem::path& dir, gpu::Device& device, const Registries& reg) {
    std::ifstream file(dir / "glow.bin", std::ios::binary);
    if (!file) throw std::runtime_error("glow.bin을 열 수 없음");
    const std::string input((std::istreambuf_iterator<char>(file)), {});
    Reader r(reinterpret_cast<const std::uint8_t*>(input.data()), input.size());
    Scoreboard board;
    Entity e;
    e.type = reg.id("minecraft:entity_type", "item_display");
    e.display = std::make_unique<DisplayState>();
    e.data = newEntityData(e.type, reg);
    const auto flags = std::size_t(entityField("Entity.DATA_SHARED_FLAGS_ID"));
    const auto glow = std::size_t(entityField("Display.DATA_GLOW_COLOR_OVERRIDE_ID"));
    int failed = 0, checks = 0;
    auto check = [&](bool ok) {
        ++checks;
        if (!ok) ++failed, std::cerr << "발광 검사 " << checks << " 실패\n";
    };
    check(!ModelGlow::color(e, board));
    e.data[flags] = 64;
    check(ModelGlow::color(e, board) == 0xffffffffu);
    Writer team;
    team.utf("A").u8(0);
    for (int i = 0; i < 3; ++i) team.u8(Nbt::String).u16(0);
    team.varint(0).varint(0).boolean(true).varint(6).u8(0).varint(1).utf("00000000-0000-0000-0000-000000000000");
    board.handle(packets::play_in::SET_PLAYER_TEAM, Reader(team.data), reg);
    check(ModelGlow::color(e, board) == 0xffffaa00u);
    e.data[glow] = 0;
    check(ModelGlow::color(e, board) == 0xff000000u);
    e.data[glow] = 0x123456;
    const auto color = ModelGlow::color(e, board);
    check(color == 0xff123456u);
    e.type = reg.id("minecraft:entity_type", "block_display");
    check(ModelGlow::color(e, board) == color);
    e.type = reg.id("minecraft:entity_type", "text_display");
    check(!ModelGlow::color(e, board));
    e.display.reset();
    e.type = reg.id("minecraft:entity_type", "item");
    check(ModelGlow::color(e, board) == 0xffffaa00u);

    Features features(device);
    EntityCallbacks callbacks;
    int observed = 0;
    callbacks.observe = [&](auto&&...) { ++observed; };
    ItemGeometry model;
    Mat4 pose;
    pose.translate(3.5f, -9.25f, 7);
    QuadMesh solid, clear, empty;
    for (int layer = 0; layer < 2; ++layer) {
        Quad& q = model.quads.emplace_back();
        q.layer = layer ? Layer::Translucent : Layer::Solid;
        q.tintIndex = 1;
        q.lightEmission = 3;
        for (int j = 0; j < 4; ++j) {
            q.pos[j][0] = float(j & 1), q.pos[j][1] = float(j >> 1), q.pos[j][2] = float(layer);
            q.uv[j][0] = .125f * float(j), q.uv[j][1] = .75f - .25f * float(j);
        }
        (layer ? clear : solid).add(q);
    }
    {
        ModelGlow scope(callbacks, features, color);
        const auto* active = ModelGlow::active(callbacks);
        if (active != &scope) throw std::runtime_error("외곽선 연결 실패");
        ItemGeometry single;
        single.quads.push_back(model.quads[0]);
        active->item(pose, single, nullptr, solid, empty);
        active->item(pose, single, nullptr, empty, solid);
        active->item(pose, model, nullptr, solid, clear);
        MeshInstance instance;
        instance.mesh = &solid;
        instance.pose = pose;
        instance.tints[0] = 0xfeedface;
        RenderType type;
        type.pipeline = "item_translucent";
        active->block(type, instance);
        Bytes data(solid.bytes());
        instance.write(data.data(), false);
        for (const auto* pipeline : {"entity_cutout", "entity_solid_glint", "banner_pattern"}) {
            type.pipeline = pipeline;
            callbacks.observe(Features::Solid, Features::Model, type, {}, data, 0);
        }
        Bytes portal;
        for (std::size_t i = 0; i < data.size(); i += 36) portal.insert(portal.end(), &data[i], &data[i+12]);
        type.pipeline = "end_portal";
        type.vertexSize = 12;
        callbacks.observe(Features::Solid, Features::Custom, type, {}, portal, 0);
    }
    check(!ModelGlow::active(callbacks) && callbacks.observe && observed == 4);
    int submissions = 0, vertices = 0;
    features.inspect([&](int order, Features::Phase phase, Features::Kind kind, float, const RenderType& type, const Bytes& data) {
        const auto pipeline = r.utf();
        const auto size = std::size_t(r.i32());
        const auto* expected = r.take(size);
        const auto want = submissions < 3 ? Features::Item : submissions == 3 ? Features::BlockModel : submissions < 6 ? Features::Model : Features::Custom;
        const bool ok = order == 0 && phase == Features::Outline && kind == want && type.pipeline.str() == pipeline &&
            !type.glint && !type.sort && type.vertexSize == 24 && size == data.size() && std::memcmp(expected, data.data(), size) == 0;
        check(ok);
        if (ok) vertices += int(size) / 24;
        ++submissions;
    });
    check(!r.remaining() && submissions == 7 && vertices == 32);
    std::cout << "발광 " << checks - failed << '/' << checks << " 검사, 정점 " << vertices << "/32\n";
    return failed;
}
// 코드가 그리는 모델도 손에 들거나 머리에 쓴 채로 발광하면 제 면 그대로 테두리를 두른다. 깃발과 방패의 무늬, 따로 얹는 광택에는 없다 (각 SpecialModelRenderer.submit)
int verifySpecialGlow(gpu::Device& device) {
    const auto& models = EntityModels::shared("data/entity_models.bin");
    const BlockEntityRenderer renderer(models);
    ItemStack plain = newItemStack("minecraft:stick"), patterned = plain;
    patterned.components["minecraft:base_color"] = parseSnbt("\"red\"");
    patterned.components["minecraft:banner_patterns"] = parseSnbt("[{pattern:{asset_id:\"minecraft:creeper\",translation_key:\"x\"},color:\"blue\"}]");
    const std::pair<const char*, const char*> kinds[] = {{"chest", "{\"texture\":\"normal\"}"}, {"shulker_box", "{\"texture\":\"shulker\"}"}, {"bell", "{}"}, {"book", "{\"open_angle\":30}"}, {"conduit", "{}"},
        {"copper_golem_statue", "{\"pose\":\"sitting\",\"texture\":\"a\"}"}, {"decorated_pot", "{}"}, {"end_cube", "{\"effect\":\"portal\"}"}, {"trident", "{}"}, {"banner", "{\"color\":\"white\"}"}, {"shield", "{}"},
        {"head", "{\"kind\":\"dragon\"}"}, {"player_head", "{}"}};
    Features features(device);
    EntityPose pose;
    pose.translate(3.5f, -9.25f, 7).rotateY(.7f);
    int failed = 0, vertices = 0;
    for (const auto& [kind, data] : kinds) for (const bool foil : {false, true}) for (const ItemStack* stack : {&plain, &patterned}) for (const std::uint32_t edge : {0u, 0xff123456u}) {
        const SpecialModel model{std::string("minecraft:") + kind, Json::parse(data)};
        const bool cube = model.type == "minecraft:end_cube";
        features.clear();
        renderer.special(model, *stack, pose, ItemDisplayContext::ThirdPersonRightHand, 0xb00030, kNoOverlay, foil, &features, {}, edge);
        Bytes faces, around;  // 자리와 무늬의 자리
        bool painted = true;
        features.inspect([&](int, Features::Phase phase, Features::Kind, float, const RenderType& type, const Bytes& bytes) {
            const bool outline = phase == Features::Outline;
            if (!outline && (type.pipeline.str() == "glint" || type.pipeline.str() == "banner_pattern")) return;
            Bytes& to = outline ? around : faces;
            for (std::size_t i = 0; i < bytes.size(); i += std::size_t(type.vertexSize)) {
                to.insert(to.end(), &bytes[i], &bytes[i] + 12);
                if (!cube) to.insert(to.end(), &bytes[i + (outline ? 12 : 16)], &bytes[i + (outline ? 12 : 16)] + 8);
                if (outline) painted = painted && type.vertexSize == 24 && !std::memcmp(&bytes[i + 20], "\x12\x34\x56\xff", 4);
            }
        });
        if (faces.empty() || !painted || (edge ? around != faces : !around.empty())) ++failed, std::cerr << "테두리 " << kind << (foil ? " 광택" : "") << (stack == &patterned ? " 무늬" : "") << ' ' << around.size() << '/' << faces.size() << '\n';
        vertices += int(around.size()) / (cube ? 12 : 20);
    }
    std::cout << "코드 모델의 테두리 " << std::size(kinds) << "종류 " << vertices << "정점, 실패 " << failed << '\n';
    return failed;
}

// 이름표에 뜨는 이름(Entity.getName, getTypeName, ItemFrameRenderer.getNameTag)과 뜨는 때, 뜨는 자리
int verifyNames(const Game& game) {
    int failed = 0, checks = 0;
    const auto check = [&](const std::string& got, const std::string& want) { if (++checks; got != want) ++failed, std::cerr << "이름표 [" << got << "] 대신 [" << want << "]\n"; };
    const Resources resources({Pack::open("dev/ref/vanilla")});
    const Language language = Language::load(resources, "en_us");
    const auto name = [&](const char* type, std::initializer_list<std::pair<const char*, EntityValue>> data, int spawnData = 0, const std::string* player = nullptr) {
        Entity e;
        e.type = game.registries.id("minecraft:entity_type", type), e.data = newEntityData(e.type, game.registries), e.spawnData = spawnData;
        for (const auto& [field, value] : data) e.data[std::size_t(entityField(field))] = value;
        const auto c = nameOf(e, game.blocks, player);
        return c ? plainText(*c, language) : "-";
    };
    const std::pair<const char*, EntityValue> shown{"Entity.DATA_CUSTOM_NAME_VISIBLE", true}, custom{"Entity.DATA_CUSTOM_NAME", parseSnbt("\"Bob\"")};
    ItemStack gem = newItemStack("minecraft:diamond"), book = newItemStack("minecraft:written_book");
    gem.components["minecraft:custom_name"] = parseSnbt("\"Gem\"");
    book.components["minecraft:written_book_content"] = parseSnbt("{title:{raw:\"Tale\"},author:\"a\",pages:[]}");
    const std::string alex = "Alex";
    check(name("zombie", {}), "-");
    check(name("zombie", {shown}), "Zombie");
    check(name("zombie", {custom}), "Bob");
    check(name("villager", {shown, {"Villager.DATA_VILLAGER_DATA", VillagerData{"minecraft:plains", "minecraft:farmer", 2}}}), "Farmer");
    check(name("falling_block", {shown}, game.blocks.defaultState("minecraft:sand")), "Falling Sand");
    check(name("item", {shown, {"ItemEntity.DATA_ITEM", gem}}), "Diamond");  // 아이템에 붙인 이름은 보지 않는다
    check(name("text_display", {shown}), "Text Display");
    check(name("player", {shown, custom}, 0, &alex), "Alex");
    for (const char* frame : {"item_frame", "glow_item_frame"}) {
        check(name(frame, {shown, custom, {"ItemFrame.DATA_ITEM", newItemStack("minecraft:diamond")}}), "-");
        check(name(frame, {{"ItemFrame.DATA_ITEM", gem}}), "Gem");
        check(name(frame, {{"ItemFrame.DATA_ITEM", book}}), "Tale");
    }

    const auto& models = EntityModels::shared("data/entity_models.bin");
    EntityCallbacks cb;
    std::string got;
    cb.nameTag = [&](const std::string& text, const EntityPose& p, int, bool, int) {
        char at[96];
        std::snprintf(at, sizeof at, "%s %.2f %.2f %.2f", text.c_str(), double(p.pose.m[12]), double(p.pose.m[13]), double(p.pose.m[14]));
        got = at;
    };
    const auto tag = [&](const char* type, float height, std::initializer_list<const char*> flags, int direction = 0) {
        EntityView v;
        v.type = type, v.name = "x", v.width = v.height = height, v.pos = v.prevPos = {1, 2, 3}, v.data.set("direction", direction);
        for (const char* flag : flags) v.data.set(flag, 1);
        got = "-";
        renderEntity(models, v, nullptr, cb);
        return got;
    };
    check(tag("item_frame", .5f, {"DATA_CUSTOM_NAME_VISIBLE"}), "-");
    check(tag("item_frame", .5f, {"crosshairPick"}, 3), "x 1.00 2.75 3.30");
    check(tag("glow_item_frame", .5f, {"crosshairPick"}, 4), "x 0.70 2.75 3.00");
    check(tag("item_frame", .5f, {"crosshairPick"}, 1), "x 1.00 2.75 3.00");
    check(tag("item_frame", .5f, {"crosshairPick", "hideHud"}, 1), "-");
    check(tag("minecart", .7f, {"DATA_CUSTOM_NAME_VISIBLE", "hideHud"}), "x 1.00 3.20 3.00");  // 살아 있지 않은 것의 이름은 F1 에도 남는다
    check(tag("lightning_bolt", 0, {"DATA_CUSTOM_NAME_VISIBLE"}), "-");  // LightningBoltRenderer 는 이름표를 부르지 않는다
    check(tag("zombie", 2, {"DATA_CUSTOM_NAME_VISIBLE", "DATA_HEALTH_ID"}), "x 1.00 4.50 3.00");
    check(tag("zombie", 2, {"DATA_CUSTOM_NAME_VISIBLE", "DATA_HEALTH_ID", "hideHud"}), "-");
    std::cout << "이름표 " << checks - failed << '/' << checks << '\n';
    return failed;
}
int verifyRemoteCamera(const std::filesystem::path& dir, Game& g, Entity& me) {
    std::ifstream file(dir / "camera_remote.bin",std::ios::binary);
    if (!file) throw std::runtime_error("camera_remote.bin을 열 수 없음");
    const std::string input((std::istreambuf_iterator<char>(file)),{});
    Reader r(reinterpret_cast<const std::uint8_t*>(input.data()),input.size());
    const int count = r.i32();
    if (count!=20) throw std::runtime_error("관전 장면 수 오류");
    auto& remote = g.entities.add(2,me.type);
    auto& item = g.entities.add(3,g.registries.id("minecraft:entity_type","item"));
    remote.attributes={{"minecraft:scale",.625},{"minecraft:camera_distance",5.25}};
    remote.data[entityField("Entity.DATA_POSE")]=std::string("crouching");
    me.attributes["minecraft:scale"]=1.75;
    ThirdPerson tp;
    int failed=0, moves=0, frames=0;
    const auto checkPos = [&](const Camera& c) {
        const Double3 expected{r.f64(),r.f64(),r.f64()};
        return std::memcmp(c.position.data(),expected.data(),3*sizeof(double))==0;
    };
    for (int i=0;i<count;++i) {
        Entity& e=r.boolean()?item:remote;
        remote.vehicle=r.boolean()?1:-1;
        me.attributes["minecraft:camera_distance"]=r.f32();
        e.pos={-135.5,82.25,100.375}, e.old={-135,82,99.625};
        e.xRot=r.f32(), e.oldXRot=-12, e.yRot=198.25f, e.oldYRot=174;
        remote.oldHeadYRot=162, remote.headYRot=r.f32();
        g.handle(State::Play,{packets::play_in::SET_CAMERA,Writer().varint(e.id).data});
        tp.tick(g);
        for (float partial : {0.0f,.3f,1.0f}) for (int kind=0;kind<3;++kind,tp.cycle()) {
            auto camera=tp.setup(g,partial);
            const bool position=checkPos(camera);
            const float yaw=r.f32(), pitch=r.f32();
            if (!position || yaw!=camera.yaw || pitch!=camera.pitch || tp.shouldRender(g,me,camera) || tp.shouldRender(g,e,camera)!=(kind!=0)) {
                if (!failed++) std::cerr << "관전 카메라 불일치 " << i << ' ' << kind << ' ' << partial << '\n';
            }
            ThirdPerson::move(camera,.125f,-.75f,.5f);
            if (!checkPos(camera)) ++moves;
            ++frames;
        }
    }
    if (r.remaining()) throw std::runtime_error("관전 정답지에 남는 데이터");
    std::cout << "관전 " << frames-failed << '/' << frames << ", 이동 " << frames-moves << '/' << frames << '\n';
    return failed + moves;
}

int verifyCameras(const std::filesystem::path& dir, Game& g) {
    std::ifstream file(dir / "camera.bin",std::ios::binary);
    if (!file) throw std::runtime_error("camera.bin을 열 수 없음");
    const std::string input((std::istreambuf_iterator<char>(file)),{});
    Reader r(reinterpret_cast<const std::uint8_t*>(input.data()),input.size());
    const auto readText = [&] {
        const auto n = r.u16();
        return std::string(reinterpret_cast<const char*>(r.take(n)),n);
    };
    const int count = r.i32();
    if (count != 132) throw std::runtime_error("카메라 장면 수 오류");
    // 실제 블록 조회 경로를 쓰도록 16칸짜리 빈 청크 하나를 받는다.
    Writer dim, biome, login, chunk;
    dim.utf("dimension_type").varint(1).utf("overworld").boolean(true).u8(Nbt::Compound)
        .u8(Nbt::Int).u16(5).raw("min_y",5).i32(0).u8(Nbt::Int).u16(6).raw("height",6).i32(16).u8(0);
    biome.utf("worldgen/biome").varint(1).utf("plains").boolean(true).u8(Nbt::Compound).u8(0);
    g.registries.readRegistryData(Reader(dim.data));
    g.registries.readRegistryData(Reader(biome.data));
    login.i32(1).boolean(false).varint(0).varint(1).varint(2).varint(2).u8(0).u8(0).u8(0).varint(0).utf("overworld").i64(0);
    g.world.handle(packets::play_in::LOGIN,Reader(login.data));
    chunk.i32(0).i32(0).varint(0).varint(8).i64(0);
    for (int i=0; i<7; ++i) chunk.varint(0);
    g.world.handle(packets::play_in::LEVEL_CHUNK_WITH_LIGHT,Reader(chunk.data));
    g.playerId = g.entities.playerId = g.gameMode = 1;
    auto& me = g.entities.add(1,g.registries.id("minecraft:entity_type","player"));
    g.handle(State::Play,{packets::play_in::SET_CAMERA,Writer().varint(1).data});
    if (g.cameraEntity()!=&me || !g.world.loaded(0,0)) throw std::runtime_error("카메라 월드 생성 실패");
    Interaction play(g);
    BlockPhysics blocks;
    PlayerPhysics p(blocks);
    ThirdPerson tp;
    EntityView v;
    int positions=0, bodies=0, wrongPosition=0, wrongBody=0;
    for (int i=0; i<count; ++i) {
        const int wall = r.i32(), bed = r.i32(), pose = r.i32();
        for (int x=2; x<15; ++x) for (int y=1; y<11; ++y) for (int z : {6,10}) g.world.setBlock({x,y,z},wall);
        if (pose==2) {
            g.world.setBlock({8,4,8},bed);
            me.data[entityField("LivingEntity.SLEEPING_POS_ID")] = Int3{8,4,8};
            me.data[entityField("Entity.DATA_POSE")] = std::string("sleeping");
        }
        me.attributes["minecraft:scale"] = r.f32();
        me.attributes["minecraft:camera_distance"] = r.f32();
        me.old = {8.375,4,8.6};
        for (auto& n:me.pos) n=r.f64();
        for (auto& n:me.motion) n=r.f64();
        me.oldYRot=r.f32(), me.yRot=r.f32(), me.xRot=r.f32();
        me.data[entityField("Entity.DATA_SHARED_FLAGS_ID")] = r.boolean()?32:0;
        ++me.age, ++me.revision, ++me.looks;
        p.pose=pose, p.crouching=pose==PlayerPhysics::Crouching, p.swimming=pose==PlayerPhysics::Swimming;
        p.fallFlying=pose==PlayerPhysics::FallFlying, p.autoSpinAttack=pose==PlayerPhysics::SpinAttack;
        // p.spin은 DATA_LIVING_ENTITY_FLAGS 갱신이다. 같은 패킷을 사용 중단 처리에도 보낸다.
        const int livingFlags = entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS");
        const int bits = p.autoSpinAttack ? 4 : 0;
        if (*me.get<int>(livingFlags) != bits) {
            Writer w;
            w.varint(me.id).u8(livingFlags).varint(entityType(me.type).fields[livingFlags].serializer).u8(bits).u8(255);
            const Packet update{packets::play_in::SET_ENTITY_DATA,w.data};
            play.handle(update);
            g.handle(State::Play,update);
        }
        if (r.boolean()) me.startSwing(i%2 != 0,"whack",6);
        me.tickSwing();
        const auto send = [](int,const Writer&){};
        const int use = r.i32();
        InteractionInput keys{};
        keys.hit=HitResult{}, keys.submerged=false;
        if (i%8==0) {
            if (play.usingItem()) play.tick(send,keys);
            play.inventory.hand()=use==1?newItemStack("minecraft:bow"):use==3?newItemStack("minecraft:spyglass"):ItemStack{};
            play.inventory.hand(1)=use==2?newItemStack("minecraft:shield"):ItemStack{};
            keys.use = use!=0;
        }
        // 원본 대본은 8틱마다 한 번만 사용을 시작한다.
        keys.useHeld=keys.use!=0 || play.usingItem();
        play.tick(send,keys);
        tp.tick(g,&p);
        tp.moved(p);
        tp.tickBody(v,g,play);
        const float w=r.f32(), h=r.f32(), eye=r.f32();
        const bool invisible=r.boolean(), swim=r.boolean(), fly=r.boolean(), spin=r.boolean(), crouch=r.boolean();
        const auto right=readText(), left=readText();
        for (int frame=0; frame<4; ++frame) {
            const float partial = r.f32();
            for (int kind=0; kind<3; ++kind,tp.cycle()) {
                const auto camera = tp.setup(g,partial);
                const Double3 expected{r.f64(),r.f64(),r.f64()};
                const float yaw=r.f32(), pitch=r.f32();
                const bool shown = r.boolean() && (kind!=0 || pose==2);
                ++positions;
                if (std::memcmp(camera.position.data(),expected.data(),3*sizeof(double)) || camera.yaw!=yaw || camera.pitch!=pitch ||
                    tp.shouldRender(g,me,camera)!=shown) {
                    if (!wrongPosition++) std::cerr << std::setprecision(17) << "카메라 " << i << ' ' << kind << ' ' << partial
                        << " 기대 " << expected[0] << ' ' << expected[1] << ' ' << expected[2] << ' ' << yaw << ' ' << pitch << ' ' << shown
                        << " 실제 " << camera.position[0] << ' ' << camera.position[1] << ' ' << camera.position[2] << ' ' << camera.yaw << ' ' << camera.pitch << ' ' << tp.shouldRender(g,me,camera) << '\n';
                }
                if (kind==1) tp.frame(v,g,play,camera,partial);
            }
            const entity::Hands hands(v);
            const char* names[]={"EMPTY","ITEM","BRUSH","THROW_TRIDENT","BLOCK","BOW_AND_ARROW","CROSSBOW_HOLD","CROSSBOW_CHARGE","SPYGLASS","TOOT_HORN","SPEAR"};
            const auto mix = [partial](float a,float b){ return mth::lerp(partial,a,b); };
            const float actual[]={mix(v.prevSwim,v.swim),mix(v.prevAttack,v.attack<v.prevAttack?v.attack+1:v.attack),hands.useTicks,
                mix(v.prevWing[0],v.wing[0]),mix(v.prevWing[1],v.wing[1]),mix(v.prevWing[2],v.wing[2])};
            float expected[6];
            for (float& f:expected) f=r.f32();
            ++bodies;
            if (v.width!=w || v.height!=h || v.eyeHeight!=eye || (v.invisible && !v.seeInvisible)!=invisible ||
                v.visuallySwimming()!=swim || v.flying()!=fly || v.spin!=spin || v.crouching!=crouch || v.i("showName",1) ||
                right!=names[int(hands.right)] || left!=names[int(hands.left)] || std::memcmp(actual,expected,sizeof(actual))) {
                if (!wrongBody++) {
                    std::cerr << std::setprecision(9) << "자세 " << i << ' ' << partial << " 기대 " << w << ' ' << h << ' ' << eye << ' '
                        << invisible << swim << fly << spin << crouch << ' ' << right << ' ' << left;
                    for (float f:expected) std::cerr << ' ' << f;
                    std::cerr << " 실제 " << v.width << ' ' << v.height << ' ' << v.eyeHeight << ' ' << (v.invisible && !v.seeInvisible)
                        << v.visuallySwimming() << v.flying() << v.spin << v.crouching << ' ' << names[int(hands.right)] << ' ' << names[int(hands.left)];
                    for (float f:actual) std::cerr << ' ' << f;
                    std::cerr << '\n';
                }
            }
        }
    }
    if (r.remaining()) throw std::runtime_error("카메라 정답지에 남는 데이터");
    std::cout << "카메라 " << positions-wrongPosition << '/' << positions << ", 자세 " << bodies-wrongBody << '/' << bodies << '\n';
    return wrongPosition + wrongBody + verifyRemoteCamera(dir,g,me);
}
int verifyGizmos(const std::filesystem::path& dir, gpu::Device& device, Game& game) {
    std::ifstream file(dir / "gizmos.bin", std::ios::binary);
    if (!file) throw std::runtime_error("gizmos.bin을 열 수 없음");
    const std::string input((std::istreambuf_iterator<char>(file)), {});
    Reader r(reinterpret_cast<const std::uint8_t*>(input.data()), input.size());
    const int count = r.i32();
    if (count != 8) throw std::runtime_error("기즈모 장면 수 오류");
    Dimension overworld;
    overworld.minY = -64;
    overworld.height = 384;
    Gizmos shapes(device);
    Entity player;
    player.id = game.playerId;
    player.type = game.registries.id("minecraft:entity_type", "player");
    player.data = newEntityData(player.type, game.registries);
    auto& boat = game.entities.add(1200300, game.registries.id("minecraft:entity_type", "oak_boat"));
    boat.passengers = {player.id};
    boat.yRot = 75, boat.oldYRot = -30;
    int failed = 0, vertices = 0;
    for (int i = 0; i < count; ++i) {
        Camera camera;
        for (double& n : player.pos) n = r.f64();
        player.old = {player.pos[0] + 0.25, player.pos[1] - 0.5, player.pos[2] + 0.125};
        player.yRot = r.f32(), player.xRot = r.f32(), player.oldYRot = 17, player.oldXRot = -9;
        const float partial = r.f32();
        for (double& n : camera.position) n = r.f64();
        for (float& n : camera.view.m) n = r.f32();
        boat.pos = {player.pos[0],player.pos[1]+0.4125,player.pos[2]};
        boat.old = {boat.pos[0]+0.25,boat.pos[1]-0.5,boat.pos[2]+0.125};
        if (i >= 4) player.vehicle = boat.id;
        shapes.begin(camera, &player, false, true, &overworld);
        shapes.entity(game, player, partial);
        if (i >= 4) shapes.entity(game, boat, partial);
        if (i == 3 || i == 6) {
            auto& dragon = game.entities.add(1200301, game.registries.id("minecraft:entity_type", "ender_dragon"));
            EntityView body;
            for (int k = 0; k < 20; ++k) {
                dragon.old = dragon.pos, dragon.oldYRot = dragon.yRot;
                dragon.pos = {player.pos[0]+0.125*k,player.pos[1]+0.25*k,player.pos[2]-12};
                dragon.yRot = mth::wrapDegrees(float(13*k));
                ++dragon.age;
                dragon.dragon->tick(dragon);
                tick(body, dragon);
            }
            dragon.oldHeadYRot = 18, dragon.headYRot = 32;
            shapes.entity(game, dragon, partial, &body);
        }
        std::array<Bytes, 4> groups;
        shapes.inspect([&](int, Features::Phase phase, Features::Kind, float, const RenderType& type, const Bytes& bytes) {
            int index = -1;
            if (type.pipeline == "lines" && type.vertexSize == 24) index = phase == Features::Solid ? 0 : phase == Features::SeeThrough ? 3 : -1;
            if (type.pipeline == "debug_points" && phase == Features::Solid && type.vertexSize == 20) index = 1;
            if (type.pipeline == "lines_translucent_no_depth_write" && phase == Features::ShapeOutlines && type.vertexSize == 24) index = 2;
            if (index < 0) throw std::runtime_error("기즈모 파이프라인 오류");
            auto& group = groups[std::size_t(index)];
            group.insert(group.end(), bytes.begin(), bytes.end());
        });
        for (int j = 0; j < 4; ++j) {
            const auto& data = groups[std::size_t(j)];
            const auto size = std::size_t(r.i32());
            const auto* expected = r.take(size);
            std::size_t at = 0;
            while (at < size && at < data.size() && expected[at] == data[at]) ++at;
            if (at != size || at != data.size()) {
                ++failed;
                std::cerr << "기즈모 장면 " << i << " 묶음 " << j << " 바이트 " << at << " 크기 " << data.size() << '/' << size;
                if (at < size && at < data.size()) std::cerr << " 값 " << int(data[at]) << '/' << int(expected[at]);
                std::cerr << '\n';
            } else vertices += int(size) / (j == 1 ? 20 : 24);
        }
        for (int mode = 0; mode < 3; ++mode) {
            player.data[std::size_t(entityField("Entity.DATA_SHARED_FLAGS_ID"))] = mode == 2 ? 32 : 0;
            shapes.begin(camera, &player, mode == 1, mode != 0, nullptr);
            shapes.entity(game, player, partial);
            shapes.inspect([&](auto&&...) { ++failed; });
        }
        player.data[std::size_t(entityField("Entity.DATA_SHARED_FLAGS_ID"))] = 0;
    }
    if (r.remaining()) throw std::runtime_error("기즈모 정답지에 남는 데이터");
    std::cout << "기즈모 " << count << "장면 " << vertices << "정점 일치, 실패 " << failed << '\n';
    return failed;
}
}

int main(int argc, char** argv) try {
    const std::filesystem::path dir = argc > 1 ? argv[1] : "build/maps";
    int failures = 0;
    mc::gpu::Device device(false);
    mc::Game game("data", nullptr);
    const mc::Registries& reg = game.registries;
    failures += verifyGlow(dir, device, reg);
    failures += verifySpecialGlow(device);
    failures += verifyNames(game);
    failures += verifySkins(device);
    failures += verifyMaps(dir,device);
    failures += verifyCameras(dir,game);
    failures += verifyGizmos(dir, device, game);
    return failures ? 1 : 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
