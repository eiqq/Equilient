// dev/tools/oracle.sh Pictures build/pictures/oracle.tsv
// OUT=build/pictures ./build.sh verify_pictures
// build/pictures/verify_pictures.exe [build/pictures/oracle.tsv] [dev/packs.txt]
#include "../gui_pictures.h"
#include "../container_screen.h"
#include "../entity_motion.h"
#include "../item_codec.h"
#include <fstream>
#include <iostream>
#include <sstream>
#include <set>

using namespace mc;
namespace {
std::string hex(const void* data, std::size_t length) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    const char* digits = "0123456789abcdef";
    std::string result;
    result.reserve(length * 2);
    for (std::size_t i = 0; i < length; i++) {
        result.push_back(digits[bytes[i] >> 4]);
        result.push_back(digits[bytes[i] & 15]);
    }
    return result;
}
std::string hex(const Bytes& data) { return hex(data.data(), data.size()); }
template<class T> std::string bits(const T& t) { return hex(&t, sizeof t); }

struct Counts {
    int cases = 0, draws = 0, vertices = 0, cubes = 0, faces = 0, gui = 0, spins = 0, hooks = 0, failed = 0;
    std::string label;
    void check(bool pass, const std::string& field) {
        if (!pass && ++failed <= 22) std::cerr << label << " " << field << "\n";
    }
    void compare(const std::string& actual, const std::string& expected, const std::string& field) {
        if (actual != expected) check(false, field + " C++ " + actual + " Java " + expected);
    }
};

struct Assets {
    Atlas atlas;
    FontManager fonts;
    Font font;
    Language language;
    GuiRenderer renderer;
    explicit Assets(const Resources& r) : atlas(r, "minecraft:gui"), fonts(r, "dev/natives/freetype.dll"),
        font(fonts), language(Language::load(r, "en_us")) {}
};

struct Fixture {
    gpu::Device device{false};
    Features out{device};
    EntityModels models = EntityModels::load("data/entity_models.bin");
    std::map<std::string, gpu::Texture> handles;
    BlockEntityCallbacks cb, recording;
    GuiPictures pics, traced;
    std::vector<std::string> submissions;
    bool trace = false;

    explicit Fixture(const Resources& resources) : pics(models, cb), traced(models, recording) {
        cb.resources = &resources;
        cb.texture = [this](const std::string& id) { return &handles[splitId(id).second]; };
        cb.sprite = [](const std::string&) { return Float4{.25f,.5f,.625f,.75f}; };
        cb.paletted = [](const std::string& base, const std::string& palette) {
            return std::make_pair(splitId(base).second + "/" + splitId(palette).second, Float4{.25f,.5f,.625f,.75f});
        };
        cb.map = [](int id) {
            return EntityMap{"minecraft:map/" + std::to_string(id), {
                {-35, 19, 3, true, "minecraft:map_decorations", {}, {.25f,.5f,.625f,.75f}},
                {0, 0, 0, false, "hidden"}}};
        };
        cb.item = [this](const ItemStack&, ItemDisplayContext context, const EntityPose& at, int light, int overlay) {
            auto pose = at;
            pose.translate(-.5f, -.5f, -.5f);
            RenderType type;
            type.pipeline = "entity_cutout";
            type.texture = cb.texture(std::string("probe/") + kItemDisplayContexts[int(context)]);
            auto& bytes = out.submit(Features::Solid, Features::Model).vertices(type);
            models.bake("arrow").render(bytes, pose, light, overlay);
            if (trace) submissions.push_back(record(0, 0, Features::Model, type, bytes));
        };
        recording = cb;
        recording.observe = [this](Features::Phase phase, Features::Kind kind, const RenderType& type,
                                   const std::string&, const Bytes& data, int order) {
            submissions.push_back(record(order, phase, kind, type, data));
        };
    }

    std::string texture(const gpu::Texture* handle) const {
        if (!handle) return "-";
        for (const auto& [id, t] : handles) if (handle == &t) return id;
        throw std::runtime_error("등록 안 된 그림");
    }

    std::string record(int order, int phase, int kind, const RenderType& t, const Bytes& data) const {
        std::uint64_t h = 0xcbf29ce484222325ull;
        for (auto byte : data) h = (h ^ byte) * 0x100000001b3ull;
        std::ostringstream s;
        s << order << ':' << phase << ':' << kind << ':' << t.pipeline.str() << ':';
        if (t.glint) s << "GlintSampler=" << texture(t.glint) << ',';
        s << texture(t.texture) << ':' << int(t.sort) << ':' << t.vertexSize << ':' << data.size() << ':' << std::hex << h;
        return s.str();
    }

    EntityView state(const std::string& type, const std::string& options, float height) {
        EntityView v;
        v.type = type;
        v.height = height;
        v.light = 0xb00060;
        v.skin = cb.texture("skin");
        if (type == "armor_stand") {
            v.data.set("showBasePlate", 0);
            v.data.set("showArms", 1);
            v.data.set("wiggle", 0);
        }
        auto equip = [&](const char* slot, const char* item) {
            v.equipment[slot] = newItemStack(std::string("minecraft:") + item);
        };
        std::istringstream fields(options);
        for (std::string entry; std::getline(fields, entry, ',');) {
            if (entry == "-") continue;
            const auto eq = entry.find('=');
            auto key = entry.substr(0, eq), value = entry.substr(eq + 1);
            if (key == "pose") { v.pose = value; continue; }
            auto tag = parseSnbt(value.find('.') == value.npos ? value : value + "f");
            v.data[key] = tag;
            if (key == "slim") v.slim = true;
            if (key == "scale") v.scale = float(tag.number());
            if (key == "isBaby") v.baby = true;
            if (key == "isPassenger") v.riding = true;
            if (key == "isCrouching") v.crouching = true;
            if (key == "walkAnimationPos") v.walkPos = float(tag.number());
            if (key == "walkAnimationSpeed") v.walkSpeed = float(tag.number());
            if (key == "cape") v.cape = cb.texture("cape");
            if (key == "armor") {
                equip("head", "iron_helmet");
                equip("chest", "diamond_chestplate");
                equip("legs", "iron_leggings");
                equip("feet", "leather_boots");
            }
            if (key == "elytra") equip("chest", "elytra");
            if (key == "dye") {
                equip("head", "leather_helmet");
                v.equipment["head"].components["minecraft:dyed_color"] = tag;
            }
            if (key == "trim") v.equipment["head"].components["minecraft:trim"] =
                parseSnbt(R"({material:"minecraft:gold",pattern:"minecraft:sentry"})");
            if (key == "foil") v.equipment["head"].components["minecraft:enchantment_glint_override"] = tag;
            if (key == "held") equip("mainhand", "stick"), equip("offhand", "stick");
            if (key == "horseGear") equip("body", "iron_horse_armor"), equip("saddle", "saddle");
        }
        return v;
    }
};

void compare(Counts& counts, const std::vector<std::string>& actual, const std::vector<std::string>& expected, const std::string& part) {
    counts.check(actual.size() == expected.size(), part + " 개수 " + std::to_string(actual.size()) + "/" + std::to_string(expected.size()));
    for (std::size_t i = 0; i < std::min(actual.size(), expected.size()); ++i)
        counts.compare(actual[i], expected[i], part + " #" + std::to_string(i));
}

// 같은 모델을 실제 메뉴의 칸과 메타데이터에서 꺼냈을 때도 검사한다.
struct ScreenInput {
    Game game{"data", nullptr};
    Interaction interaction{game};
    Options options;
    ScreenHost host{game, interaction, options};
    int packets = 0;

    ScreenInput() {
        host.send = [this](int, const Writer&) { ++packets; };
        game.playerId = 19;
        game.entities.add(19, game.registries.id("minecraft:entity_type", "player"));
        for (const char* type : {"horse", "camel", "nautilus"}) {
            int id = game.registries.id("minecraft:entity_type", type);
            game.entities.add(1000 + id, id);
        }
    }
#if MC >= 260400
    float eye(const std::string& kind, float height) {  // Pictures.eye: 그 높이를 가진 자세나 새끼의 눈높이. 시험하려고 줄인 크기는 같은 비율로
        const int id = game.registries.id("minecraft:entity_type", kind);
        const auto& type = entityType(id);
        for (const auto& [pose, size] : type.poses) if (size.height == height) return size.eyeHeight;
        if (auto* e = game.entities.find(1000 + id)) {
            e->data[entityField("AgeableMob.DATA_BABY_ID")] = true;
            if (const auto size = motion::size(*e); size.height == height) return size.eyeHeight;
        }
        return type.eyeHeight * (height / type.height);
    }
#endif
    bool setup(const EntityView& src, const std::string& opt) {
        auto& inv = interaction.inventory;
        if (src.type == "armor_stand") {
            inv.open(1, "smithing");
            inv.slot(3) = src.item("head").empty() ? src.item("chest") : src.item("head");
        } else if (src.type == "player") {
            if (src.slim || src.cape || src.walkSpeed || src.flying()) return false;
            inv.open(0, "player");
            inv.hand() = src.item("mainhand"), inv.hand(1) = src.item("offhand");
            inv.item(39) = src.item("head"), inv.item(38) = src.item("chest");
            inv.item(37) = src.item("legs"), inv.item(36) = src.item("feet");
            auto& e = *game.entities.find(19);
            e.vehicle = src.riding ? 20 : Entity::kNobody;
            e.data[entityField("Entity.DATA_POSE")] = std::string(src.crouching ? "crouching" : "standing");
            e.attributes["minecraft:scale"] = src.scale;
            ++e.revision;
            ++e.looks;
        } else {
            int id = game.registries.id("minecraft:entity_type", src.type);
            // 일반 배율 실험에 쓴 가상 새끼 크기는 월드에 존재하지 않는다.
            if (src.baby && (src.type == "horse" || src.type == "camel") && src.height == entityType(id).height * .5f) return false;
            auto& e = *game.entities.find(1000 + id);
            e.data[entityField("AgeableMob.DATA_BABY_ID")] = opt.find("isBaby=1") != opt.npos;
            ++e.revision;
            containers::hooks(host).mountEntity = e.id;
            inv.openMount(1, 0, id);
            inv.slot(0) = src.item("saddle");
            inv.slot(1) = src.item("body");
        }
        return true;
    }
};

void checkPicture(Fixture& f, Assets& a, const std::string& kind, std::istream& in, Counts& counts, ScreenInput& screen) {
    std::string opt, lightName, lights, projection, view, blit;
    GuiRect box;
    int k, w, h;
    float scale, x, y, height, pivot;
    if (!(in >> opt >> k >> box.x >> box.y >> box.w >> box.h >> scale >> x >> y >> height >> pivot
             >> w >> h >> lightName >> lights >> projection >> view >> blit)) throw std::runtime_error("그림 행 오류");
    counts.label = std::to_string(counts.cases++) + " " + kind + " " + opt;
    std::vector<std::string> expected;
    for (std::string part; in >> part;) expected.push_back(part);
    if (expected.empty()) throw std::runtime_error("정점 누락");
    GuiGraphics g(320*k, 240*k, k, a.atlas, a.fonts, a.font, a.language);
    EntityView actor;
    if (kind == "book") {
        containers::picture(screen.host, g, kind, box, scale, x, y, .375f);
        ++counts.hooks;
    } else if (kind == "banner") {
        auto stack = newItemStack("minecraft:blue_banner");
        if (opt == "layers=2") stack.components["minecraft:banner_patterns"] =
            parseSnbt(R"([{pattern:"minecraft:creeper",color:"red"},{pattern:"minecraft:stripe_left",color:"lime"}])");
        screen.interaction.inventory.open(1, "loom");
        screen.interaction.inventory.slot(3) = std::move(stack);
        containers::picture(screen.host, g, kind, box, 1, 0, 0, .375f);
        ++counts.hooks;
    } else if (kind == "skin") {
        float rx = -5, ry = 30;
        if (y == 68.75f) GuiPictures::dragSkin(rx, ry, 15.5, -47);
        if (y == -35.625f) GuiPictures::dragSkin(rx, ry, -26.25, 16);
        counts.check(x == rx && y == ry && pivot == -1.0625f, "드래그");
        f.pics.skin(g, box, {f.cb.texture("skin"), nullptr, nullptr, opt == "slim=1"}, rx, ry);
    } else {
        actor = f.state(kind, opt, height);
#if MC >= 260400
        actor.eyeHeight = screen.eye(kind, height);
#endif
        f.pics.entity(g, box, scale, actor, x, y);
    }
    auto frame = a.renderer.prepare(g);
    if (frame.pictures.size() != 1 || frame.draws.size() != 1) throw std::runtime_error("그림 또는 합성 횟수 오류");
    const auto& p = frame.pictures.front();
    const auto& d = frame.draws.front();
    counts.check(p.width == w && p.height == h && p.scale == scale && frame.scale == k, "표적 크기");
    counts.check(d.pipeline == "gui_textured_premultiplied_alpha" && d.texture == p.texture && d.quads == 1, "합성 종류");
    counts.compare(hex(d.vertices), blit, "합성");
    counts.compare(bits(Mat4::ortho(float(p.width), float(p.height), -1000, 1000, true)), projection, "투영");
    const float s = p.scale * float(frame.scale);
    JomlMatrix base;
    base.translate(float(p.width) / 2, float(p.height), 0).scale(s, s, -s);
    f.out.clear();
    const auto matrix = GuiPictures::submit(p.submit, f.out, base.mat4());
    counts.compare(bits(matrix), view, "시점");
    const auto entry = f.pics.lastLight();
    counts.compare(entry == GuiPictures::Light::Skin ? "PLAYER_SKIN" : entry == GuiPictures::Light::Flat ? "ITEMS_FLAT" : "ENTITY_IN_UI",
                   lightName, "조명 종류");
    counts.compare(hex(GuiPictures::lighting(entry).data), lights, "조명");
    std::vector<std::string> direct;
    f.out.inspect([&](int order, Features::Phase phase, Features::Kind feature, float, const RenderType& type, const Bytes& data) {
        direct.push_back(f.record(order, phase, feature, type, data));
        ++counts.draws;
        counts.vertices += int(data.size() / type.vertexSize);
    });
    if (!actor.type.empty()) {
        counts.check(actor.light == 0xb00060 && actor.height == height, "월드 상태 복원");
        GuiGraphics trace(320*k, 240*k, k, a.atlas, a.fonts, a.font, a.language);
        f.traced.entity(trace, box, scale, actor, x, y);
        f.out.clear();
        f.trace = true;
        f.submissions.clear();
        a.renderer.prepare(trace).pictures.at(0).submit(f.out, base.mat4());
        f.trace = false;
        compare(counts, f.submissions, expected, "제출 순서");
    }
    // inspect는 제출을 order와 단계로 나눈 뒤의 순서다. 위에서는 나누기 전의 순서도 검사한다.
    auto key = [](const std::string& record) {
        auto colon = record.find(':');
        return std::make_pair(std::stoi(record), std::stoi(record.substr(colon + 1)));
    };
    std::stable_sort(expected.begin(), expected.end(), [&](const auto& l, const auto& r) { return key(l) < key(r); });
    compare(counts, direct, expected, "실제 그리기");
    if (!actor.type.empty() && screen.setup(actor, opt)) {
        GuiGraphics gui(320*k, 240*k, k, a.atlas, a.fonts, a.font, a.language);
        containers::picture(screen.host, gui, kind == "player" || kind == "armor_stand" ? kind : "mount", box, scale, x, y, .375f);
        const auto viaMenu = a.renderer.prepare(gui);
        f.out.clear();
        viaMenu.pictures.at(0).submit(f.out, base.mat4());
        direct.clear();
        f.out.inspect([&](int order, Features::Phase phase, Features::Kind feature, float, const RenderType& type, const Bytes& data) {
            direct.push_back(f.record(order, phase, feature, type, data));
        });
        compare(counts, direct, expected, "메뉴에서 읽은 상태");
        ++counts.hooks;
    }
}

void checkPanorama(std::istream& row, Counts& counts) {
    int w, h;
    float yaw;
    std::string projection, view, vertices;
    if (!(row >> w >> h >> yaw >> projection >> view >> vertices)) throw std::runtime_error("파노라마 누락");
    counts.label = "파노라마 " + std::to_string(counts.cubes++);
    counts.compare(bits(GuiPictures::panoramaProjection(w, h)), projection, "투영");
    counts.compare(bits(GuiPictures::panoramaView(yaw)), view, "시점");
    counts.compare(bits(GuiPictures::panoramaVertices()), vertices, "정점");
}

void flat(Fixture& f, Assets& a, std::istream& row, Counts& counts, bool spin, ScreenInput& screen) {
    std::string kind = "spin", option;
    int k = 1;
    if (spin) ++counts.spins;
    else {
        if (!(row >> kind >> k >> option)) throw std::runtime_error("GUI 형식");
        ++counts.gui;
    }
    GuiGraphics g(320*k, 240*k, k, a.atlas, a.fonts, a.font, a.language);
    std::vector<std::string> got, want;
    counts.label = kind + " " + option;
    if (spin) {
        float dt, angle;
        double speed;
        if (!(row >> dt >> speed >> angle)) throw std::runtime_error("속도 누락");
        f.pics.background(g, dt, speed);
        counts.compare(bits(f.pics.panoramaAngle()), bits(angle), "회전");
    } else if (kind == "face") {
        int flags = std::stoi(option);
        f.pics.face(g, "minecraft:skin", 17, 21, 24, (flags & 1) != 0, (flags & 2) != 0, 0xcab27453);
    } else if (kind == "sign") {
        g.translate(160, option == "hanging" ? 125.f : 90.f);
        f.pics.sign(g, "oak", option == "hanging", option == "wall");
    } else if (kind == "portal") {
        f.pics.portal(g);
        auto p = f.pics.portalQuad(320*k, 240*k);
        got.push_back(std::string(p.pipeline) + " " + p.sky + "," + p.gate + " " + bits(p.vertices));
    } else if (kind == "map") {
        auto item = newItemStack("minecraft:filled_map");
        item.components["minecraft:map_id"] = parseSnbt("42");
        screen.interaction.inventory.open(1, "cartography_table");
        screen.interaction.inventory.slot(0) = std::move(item);
        const auto scale = std::stof(option);
        const int size = int(std::ceil(scale * 128));
        containers::picture(screen.host, g, kind, {71,17,size,size}, scale, 0, 0, .375f);
        ++counts.hooks;
    } else throw std::runtime_error("알 수 없는 그림 " + kind);
    for (std::string pipeline, texture, data; row >> pipeline >> texture >> data;) want.push_back(pipeline + " " + texture + " " + data);
    if (want.empty()) throw std::runtime_error("GUI 정점 누락");
    for (const auto& d : a.renderer.prepare(g).draws) {
        counts.check(d.quads > 0 && d.vertices.size() == 96u * d.quads, "GUI 형식");
        for (std::size_t i = 0; i + 96 <= d.vertices.size(); i += 96)
            got.push_back(d.pipeline + " " + d.texture + " " + hex(d.vertices.data() + i, 96));
    }
    compare(counts, got, want, "화면");
}

void cubeFaces(const std::vector<NamedResources>& packs, const std::array<int, 6>& sides, const Bytes& zip, Counts& counts) {
    Resources extra({Pack::open("dev/ref/vanilla"), Pack::fromZip(zip)});
    for (int layer = 0; layer < 6; ++layer) {
        auto face = GuiPictures::panoramaFace(extra, layer);
        if (!face || face->width != 2 || face->height != 2) throw std::runtime_error("시험용 큐브 누락");
        Bytes pixels;
        for (int y : {2,1}) for (int x : {1,2})
            pixels.insert(pixels.end(), {std::uint8_t(sides[layer] + 1), std::uint8_t(x), std::uint8_t(y), 255});
        counts.check(face->rgba == pixels, "큐브 방향 " + std::to_string(layer));
        ++counts.faces;
        for (const auto& p : packs) {
            const auto img = GuiPictures::panoramaFace(p.resources, layer);
            const auto png = p.resources.read("minecraft:textures/gui/title/background/panorama_" + std::to_string(sides[layer]) + ".png");
            if (!img || !png) throw std::runtime_error("파노라마 누락 " + p.name);
            const auto src = Image::decode(png->data(), png->size());
            if (!src || img->width != src->width || img->height != src->height) throw std::runtime_error("큐브 크기 " + p.name);
            const auto stride = img->width * 4;
            for (int y = 0; y < img->height; ++y)
                counts.check(!std::memcmp(img->rgba.data() + y*stride, src->rgba.data() + (img->height-1-y)*stride, stride), p.name);
            ++counts.faces;
        }
    }
}

int verify(const char* path, const char* packList) {
    std::ifstream file(std::filesystem::u8path(path));
    if (!file) throw std::runtime_error(path);
    ScreenInput screen;
    auto packs = loadPackList(std::filesystem::u8path(packList));
    Counts counts;
    int cases = 0, draws = 0, vertices = 0, gui = 0, cubes = 0, spins = 0;
    std::array<int, 6> sides{};
    Bytes zip;
    std::vector<std::string> pictures;
    for (std::string line; std::getline(file, line);) {
        std::istringstream row(line);
        std::string kind;
        row >> kind;
        if (kind == "end") { row >> cases >> draws >> vertices >> gui >> cubes >> spins; break; }
        if (kind == "panorama") checkPanorama(row, counts);
        else if (kind == "faces") {
            for (int& side : sides) if (!(row >> side)) throw std::runtime_error("큐브 면 누락");
        } else if (kind == "cubePack") {
            std::string data;
            row >> data;
            for (std::size_t i = 0; i < data.size(); i += 2) zip.push_back(std::uint8_t(std::stoi(data.substr(i, 2), nullptr, 16)));
        } else pictures.push_back(std::move(line));
    }
    counts.check(cubes > 0 && counts.cubes == cubes && std::set<int>(sides.begin(), sides.end()).size() == 6, "큐브 누락");
    cubeFaces(packs, sides, zip, counts);
    auto lang = Pack::open("build/fonts/assets");
    lang->launcher = true;  // 게임에 든 것 (Pack::fromAssetIndex)
    if (!lang->has("assets/minecraft/lang/ko_kr.json")) throw std::runtime_error("한국어 파일 누락");
    Resources languages({Pack::open("dev/ref/vanilla"), lang});
    // Menus.java가 고른 GUI 그림을 교체하는 두 팩을 같은 순서로 쓴다.
    for (int i = 0; i < 3; ++i) {
        Assets a(packs.at(i).resources);
        Fixture f(packs.at(i).resources);
        containers::hooks(screen.host).picture = [&](ScreenHost& h, GuiGraphics& g, const std::string& kind, GuiRect box,
                                                     float scale, float x, float y, float t) {
            f.pics.picture(h, g, kind, box, scale, x, y, t);
        };
        for (const auto* locale : {"en_us", "ko_kr"}) {
            a.language = Language::load(languages, locale);
            for (const auto& line : pictures) {
                std::istringstream row(line);
                std::string kind;
                row >> kind;
                if (kind == "gui" || kind == "spin") flat(f, a, row, counts, kind == "spin", screen);
                else checkPicture(f, a, kind, row, counts, screen);
            }
            GuiGraphics reset(320, 240, 1, a.atlas, a.fonts, a.font, a.language);
            f.pics.panorama(reset, -0.f);
        }
        containers::hooks(screen.host).picture = {};
    }
    counts.check(cases > 0 && cases*6 == counts.cases && draws*6 == counts.draws && vertices*6 == counts.vertices, "정답지 합계");
    counts.check(gui > 0 && spins > 0 && gui*6 == counts.gui && spins*6 == counts.spins, "평면 합계");
    counts.check(counts.hooks > 0 && !screen.packets, "화면 콜백");
    std::cout << "그림 " << counts.cases << " 제출 " << counts.draws << " 정점 " << counts.vertices
              << " GUI " << counts.gui << " 파노라마 " << counts.cubes << " 면 " << counts.faces
              << " 회전 " << counts.spins << " 메뉴 " << counts.hooks << " 패킷 " << screen.packets << " 차이 " << counts.failed << "\n";
    return counts.failed ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) try {
    return verify(argc > 1 ? argv[1] : "build/pictures/oracle.tsv", argc > 2 ? argv[2] : "dev/packs.txt");
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
