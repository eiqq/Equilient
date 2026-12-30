// dev/tools/oracle.sh Gui dev/packs.txt build/gui/oracle.tsv
// OUT=build/gui ./build.sh verify_gui
// ./build/gui/verify_gui.exe dev/packs.txt build/gui/oracle.tsv
// dev/tools/gpu.sh ./build/gui/verify_gui.exe dev/packs.txt --gpu
#include "../hud.h"
#include "../item_codec.h"
#include "../model_drawer.h"
#include "../post.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <limits>
#include <thread>

namespace mc {
int guiPipelineOrder(std::string_view name);
bool hudFixture(GuiGraphics& g, const std::string& name, const Resources& resources) {
    Hud h;
    HudInput in;
    if (name == "offhand") {
        in.selected = 3, in.leftHanded = true, in.partial = .25f, in.attack = HudInput::Attack::Hotbar, in.strength = .55f;
        auto sword = newItemStack("minecraft:iron_sword", 4);
        sword.components["minecraft:damage"] = parseSnbt("77");
        in.hotbar[2] = {sword, {}, 3, .375f};
        sword.count = 2;
        in.offhand = {sword, {}, 0, .375f};
        g.resolveItem = [](const ItemStack&, const ItemContext&, ItemRender&) {};
        h.draw(g, in, Hud::Hotbar);
        return true;
    }
    if (name == "gear") {
        in.vignette = false;
        in.equipment.emplace_back("head", newItemStack("minecraft:carved_pumpkin"));
        Sprite s;
        s.atlas = "minecraft:blocks";
        s.u0 = .125f, s.u1 = .25f, s.v0 = .5f, s.v1 = .625f;
        in.portalSprite = &s;
        in.partial = .25f, in.portalOld = .25f, in.portal = .75f, in.nausea = .5f;
        h.draw(g, in, Hud::Camera);
    } else if (name == "held") {
        auto& sword = in.hotbar[0].stack;
        sword = newItemStack("minecraft:iron_sword");
        sword.components["minecraft:custom_name"] = parseSnbt("\"Bright\"");
        sword.components["minecraft:rarity"] = parseSnbt("\"rare\"");
        in.backgroundForChatOnly = false, in.cameraPlayer = false;
        for (int i = 0; i < 35; ++i) h.tick(in);
        h.draw(g, in, Hud::Hotbar);
    } else if (name == "scroll") {
        in.chat.focused = true, in.chat.focusedHeight = .2;
        for (int i = 0; i < 12; ++i) {
            std::optional<HudInput::Tag> tag;
            if (i == 9) tag = HudInput::Tag{0x606060, true};
            h.addChat(Component::literal("Line " + std::to_string(i)), tag, 0, Hud::ChatSource::Player);  // 막대가 없는 것은 플레이어의 말뿐이다
        }
        h.prepareChat(g, in);
        h.scrollChat(2);
        h.addChat(Component::literal("Line 12"), {}, 0, Hud::ChatSource::Player);
        h.prepareChat(g, in);
        in.chat.mouseX = g.font.width(visualOrder({{{}, u"Line 9"}})) + 9, in.chat.mouseY = g.height() - 47;
        h.draw(g, in, Hud::Chat);
    } else if (name == "jump") {
        in.health = 13, in.armor = 11, in.absorption = 5, in.air = 137;
        in.jumpable = true, in.jump = .625f, in.mountHealth = 23, in.mountMaxHealth = 26;
        h.draw(g, in, Hud::Health | Hud::Bars);
        in.jumpCooldown = 5;
        h.draw(g, in, Hud::Bars);
    } else if (name == "blink") {
        in.food = 15, in.saturation = 1, in.armor = 11;
        for (int t : {0, 1, 4, 5, 8, 26}) {
            in.millis = 2000 + t * 50;
            in.damageCooldown = t ? 8 : 0;
            in.underwater = t > 0 && t < 5;
            in.health = in.underwater ? 3.f : 13.f;
            in.absorption = in.underwater ? 0.f : 5.f;
            in.air = in.underwater ? 0 : 137;
            while (h.guiTicks() < t) h.tick(in);
#if MC >= 260400  // 정답은 0틱에도 tickPlayerHealth 를 부른다
            if (!t) h.tickHealth(in);
#endif
            h.draw(g, in, Hud::Health);
        }
    } else if (name == "spectator") {
        in.spectator = true;
        h.selectSpectator(in, 0);
        h.selectSpectator(in, 8);
        in.millis = 3750;
        h.draw(g, in, Hud::Hotbar);
    } else if (name == "locator") {
        h.loadWaypoints(resources);
        HudInput::Waypoint p;
        p.distanceSq = std::numeric_limits<double>::infinity();
        p.yaw = .5f * (180.f / kPi), p.pitch = 1, p.idHash = 0x123456;
        in.waypoints.push_back(p);
        h.draw(g, in, Hud::Bars);
    } else if (name == "camera") {
        in.scoping = true;
        in.frozen = .4375f;
        in.nausea = .75f;
        in.screenEffectScale = .5f;
        h.draw(g, in, Hud::Camera);
    } else if (name == "tab") {
        in.tab = true;
        in.header = Component::literal("Scores\nRound 1");
        in.footer = Component::literal("Finish");
        for (int i = 0; i < 22; ++i) {
            HudInput::Player p;
            p.name = "P" + std::to_string(i);
            p.uuid[15] = std::uint8_t(i + 1);
            p.order = i % 3;
            p.ping = i * 55 - 1;
            p.spectator = i == 2;
            p.score = 73 - i * 7;
            in.players.push_back(std::move(p));
        }
        in.objective = HudInput::Objective::Number;
        h.draw(g, in, Hud::Tab);
        in.objective = HudInput::Objective::Hearts;
        in.players.resize(5);
        const int health[] = {19, 27, 0, 7, 64};
        for (int i = 0; i < 5; ++i) in.players[i].score = health[i];
        h.draw(g, in, Hud::Tab);
    } else if (name == "subtitles") {
        in.showSubtitles = true;
        h.onSound(Component::literal("Rain"), {4, 0, 3}, 10, true, 0);
        h.onSound(Component::literal("Splash"), {-3, 0, 1}, 10, false, 0);
        h.onSound(Component::literal("Bell"), {0, 0, -6}, 10, false, 0);
        in.millis = 1750;
        h.draw(g, in, Hud::Subtitles);
    } else return false;
    return true;
}
std::vector<GuiRenderer::Draw> guiItemFixture(int scale, int foil) {
    Sprite sprite;
    sprite.atlas = "minecraft:items";
    ItemGeometry model;
    for (int d = 0; d < 6; ++d) {
        Quad q{{{.125f,.9375f,.3125f}, {.125f,.25f,.3125f}, {.875f,.25f,.3125f}, {.875f,.9375f,.3125f}},
               {{.25f,0}, {.25f,.875f}, {.5f,.875f}, {.5f,0}}};
        q.direction = Direction(d);
        q.sprite = &sprite;
        q.tintIndex = 0;
        model.quads.push_back(q);
    }
    const ItemTransform transform{true, {23,-37,14}, {.125f,-.25f,.0625f}, {.75f,.5f,.625f}};
    const JomlMatrix local;
    ItemRender item;
    item.context = ItemDisplayContext::Gui;
    item.layers.push_back({&model, nullptr, {}, &transform, &local, {0x90a1b2c3u}, FoilType(foil)});
    const float s = float(scale * 16);
    JomlMatrix pose;
    pose.translate(2.5f * s, 1.5f * s, 0).scale(s, -s, s);
    return GuiRenderer::itemDraws(item, pose);
}

// 바닐라 팩 전용. 장치에서 다시 읽어 같은 그림의 네 경로를 원본 알파와 대조한다.
int guiGpuCheck(const Resources& resources) {
    const ShaderCompiler compiler("dev/natives/shaderc.dll");
    gpu::Device device(true);
    RenderContext gfx(device, compiler, resources);
    loadItems("data/item_components.tsv");
    const Blocks states("data/blocks.tsv");
    const Registries registries("data/registries.tsv", nullptr);
    const Atlases atlases(gfx, resources, 0, 0);
    const AtlasTexture &gui = atlases.at("minecraft:gui"), &blocks = atlases.at("minecraft:blocks"), &items = atlases.at("minecraft:items");
    const Models models(resources, blocks.atlas, items.atlas);
    const BlockModels blockModels(resources, models, "data/block_states.tsv");
    const ItemModels itemModels(resources, models, registries);
    Textures textures(device, resources);
    FontManager fonts(resources, "dev/natives/freetype.dll");
    Font font(fonts);
    const Language language = Language::load(resources, "en_us");
    ModelDrawer drawer(device, {resources, registries, states, blockModels, itemModels, atlases, textures, fonts, font, language, "data"});
    const auto overlay = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 16, 16, 0);
    device.clear(*overlay, 1, 1, 1, 1);
    int checked = 0, errors = 0, frames = 0, callbacks = 0, blurs = 0;
    auto atlas = [&](const std::string& name) {
        const auto* a = name == "minecraft:blocks" ? &blocks : name == "minecraft:items" ? &items : nullptr;
        return a ? LoadedTexture{a->pointer(), {}} : LoadedTexture{};
    };
    GuiRenderer renderer;
    GuiGpu gpuRenderer({gfx, drawer, textures, fonts, gui, *overlay, atlas, [&] { ++blurs; }, {}});
    ItemRender diamond;
    const ItemStack stack = newItemStack("minecraft:diamond");
    itemModels.resolve(stack, ItemDisplayContext::Gui, {}, diamond);
    const Sprite* icon = items.atlas.get("minecraft:item/diamond");
    if (!icon || icon->width != 16 || icon->height != 16 || diamond.layers.size() != 1) throw std::runtime_error("바닐라 다이아몬드가 필요함");
    ItemRender big = diamond, foil = diamond;
    foil.animated = true;
    foil.layers[0].foil = FoilType::Special;
    big.oversizedInGui = true;
    const ItemTransform display{true, {}, {}, {2, 2, 2}};
    big.layers[0].display = &display;
    big.layers[0].transform = Mat4{}.scale(2, 2, 2).translate(-0.5f, -0.5f, -0.5f);
    int previous = 0;
    for (const int scale : {1, 1, 2, 3, 4, 4}) {
        const int w = 128 * scale, h = 60 * scale;
        const auto color = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, w, h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        const auto depth = device.createTexture(VK_FORMAT_D32_SFLOAT, w, h, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        device.clear(*color, 0, 0, 0, 0);
        GuiGraphics g(w, h, scale, gui.atlas, fonts, font, language, &itemModels);
        g.item(stack, 4, 10);
        g.resolvedItem(big, 40, 10);
        g.picture({72, 10, 16, 16}, 16, [&](Features& f, Mat4 pose) {
            ++callbacks;
            drawer.item(f, stack, diamond, poseOf(pose.translate(0, -0.5f, 0).scale(1, -1, -1)), kFullBright);
        });
        g.resolvedItem(foil, 100, 10);
        g.text("Test", 4, 42, 0xffffffff);
        g.sprite("hud/heart/full", 38, 42, 9, 9);
        g.nextStratum();
        g.blurBeforeThisStratum();
        g.enableScissor(75, 42, 82, 49);
        g.fill(70, 38, 90, 54, 0xff00ff00);
        g.disableScissor();
        const auto frame = renderer.prepare(g);
        const int old = errors;
        if (frame.pictures.size() != 2 || int(frame.slots.size()) != (previous == scale ? 1 : 2)) ++errors;
        if (previous == scale && (frame.slots.empty() || !frame.slots[0].clear)) ++errors;
        previous = scale;
        gpuRenderer.render(frame, color, depth);
        const auto pixels = device.read(*color);
        auto channel = [&](int x, int y, int c) { return pixels[std::size_t(((h - 1 - y) * w + x) * 4 + c)]; };
        auto check = [&](int x, int y, bool opaque, int c = 3) {
            ++checked;
            if (channel(x, y, c) != (opaque ? 255 : 0) && errors++ < 4)
                std::printf("GUI GPU 차이 %dx (%d,%d) 채널 %d 기대 %d 실제 %d\n", scale, x, y, c, opaque ? 255 : 0, int(channel(x, y, c)));
        };
        auto compare = [&](int left, int top, int s) {
            for (int y = 0; y < 16*s; ++y) for (int x = 0; x < 16*s; ++x)
                check(left * scale + x, top * scale + y, !icon->clearAt(0, x/s, y/s));
        };
        compare(4, 10, scale);
        compare(32, 2, scale * 2);
        compare(72, 10, scale);
        compare(100, 10, scale);
        for (int y = 38 * scale; y < 54 * scale; ++y) for (int x = 70 * scale; x < 90 * scale; ++x)
            check(x, y, x/scale >= 75 && x/scale < 82 && y/scale >= 42 && y/scale < 49, 1);
        int letters = 0, heart = 0;
        for (int y = 42 * scale; y < 51 * scale; ++y) {
            for (int x = 4 * scale; x < 32 * scale; ++x) letters += channel(x, y, 3) != 0;
            for (int x = 38 * scale; x < 47 * scale; ++x) heart += channel(x, y, 3) != 0;
        }
        ++frames;
        if (!letters || !heart || callbacks != frames || blurs != frames) ++errors;
        if (old != errors) std::printf("GUI GPU %dx 프레임 %d 오류 %d, 글자 %d, 하트 %d\n", scale, frames, errors - old, letters, heart);
    }
    device.waitIdle();
    // 개선된 투명도에서 짝 셰이더가 없는 것(고대비 블록 테두리의 검은 선)이 맨 앞에 와도 뒤의 것을 그린다. 전에는 "Missing uniform" 으로 게임이 꺼졌다
    {
        Features lines(device);
        for (const char* name : {"secondary_block_outline", "lines_depth_bias"}) {
            RenderType type;
            type.pipeline = name, type.vertexSize = 24;
            lines.submit(Features::ShapeOutlines, Features::ShapeOutline).vertices(type).resize(24 * 4);
        }
        lines.prepare(true);
        const auto bounds = device.createTexture(VK_FORMAT_R32G32B32A32_SFLOAT, 32, 32, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT), deep = device.createTexture(VK_FORMAT_D32_SFLOAT, 32, 32, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        device.clearDepth(*deep, 0);
        gfx.projection = gfx.uniform(Std140().mat4(Mat4{})), gfx.globals = gfx.uniform(Std140().ivec3(0, 0, 0).f(1).vec3({}).f(0).vec2(32, 32).i(0).i(0));
        gfx.fog = gfx.uniform(Std140().vec4({}).f(1).f(2).f(3).f(4).f(5).f(6)), gfx.lighting = gfx.uniform(Std140().vec3({0, 1, 0}).vec3({0, 1, 0}));
        gpu::RenderPass pass(device, {{bounds.get(), std::array<float, 4>{0, 0, 0, 0}}}, {deep.get(), {}});
        checked++;
        try {
            lines.draw(Features::Mixed, pass, gfx, Mat4{}, "depth_bounds");
        } catch (const std::exception& e) {
            errors++, std::printf("GUI GPU 짝 없는 테두리 다음 것을 그리다 멈춤: %s\n", e.what());
        }
    }
    // 화면 효과는 처음 쓸 때 마저 만든다 (PostEffects::ready). 바닐라의 것이 모두 되고, 팩의 그림을 읽고, 못 읽는 것은 그 효과만 조용히 빠지는가
    {
        const auto home = std::filesystem::temp_directory_path() / ("mc_verify_effects_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())), files = home / "assets/t";
        std::filesystem::remove_all(home), std::filesystem::create_directories(files / "post_effect"), std::filesystem::create_directories(files / "textures/effect");
        Image dot;
        dot.width = dot.height = 1, dot.rgba = {10, 200, 60, 255};
        dot.save(files / "textures/effect/dot.png");
        for (const std::string name : {"dot", "missing"})
            std::ofstream(files / "post_effect" / (name + ".json")) << R"({"passes": [{"vertex_shader": "minecraft:core/)" << (MC >= 260400 ? "screentriangle" : "screenquad")
                << R"(", "fragment_shader": "minecraft:post/blit", "output": "minecraft:main", "inputs": [{"sampler_name": "In", "location": "t:)" << name
                << R"(", "width": 1, "height": 1, "bilinear": false}], "uniforms": {"BlitConfig": [{"name": "ColorModulate", "type": "vec4", "value": [1, 1, 1, 1]}]}}]})";
        const Resources with({Pack::open(home, true)});
        const auto color = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 32, 32, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT), depth = device.createTexture(VK_FORMAT_D32_SFLOAT, 32, 32, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        device.clear(*color, 1, 1, 1, 1), device.clearDepth(*depth, 0);
        const auto expect = [&](bool ok, const std::string& what) { checked++; if (!ok) errors++, std::printf("GUI GPU 화면 효과가 다름: %s\n", what.c_str()); };
        PostEffects vanilla(gfx, resources), pack(gfx, with);
        int all = 0;
        for (const std::string& file : resources.list("post_effect", ".json")) {
            const std::string name = splitId(file).second, id = name.substr(name.find('/') + 1, name.size() - name.find('/') - 6);
            expect(vanilla.apply(id, color, depth, {{"minecraft:entity_outline", {color, depth}}}), id), all++;
        }
        const auto hider = home / "hider";
        std::filesystem::create_directories(hider / "assets/minecraft/shaders/post");
        std::ofstream(hider / "pack.mcmeta") << R"({"pack": {"description": "", "min_format": 97, "max_format": 999}, "filter": {"block": [{"namespace": "minecraft", "path": "shaders/post/blit\\.fsh"}]}})";
        std::ofstream(hider / "assets/minecraft/shaders/post/blit.fsh", std::ios::binary) << *resources.read("minecraft:shaders/post/blit.fsh") << "// other\n";
        const Resources both({Pack::open("dev/ref/vanilla"), Pack::open(hider)});
        const RenderContext changed(device, compiler, both);
        expect(gfx.untouched({"post/blit.fsh"}) && !changed.untouched({"post/blit.fsh"}) && changed.untouched({"post/invert.fsh"}), "가리고 바꾼 셰이더");
        expect(all >= 5 && vanilla.problems.empty() && pack.problems.empty(), "효과의 수 " + std::to_string(all));
        expect(!pack.apply("t:missing", color, depth) && !pack.apply("t:missing", color, depth) && !pack.apply("t:none", color, depth), "그림이 없는 것");
        expect(pack.apply("t:dot", color, depth), "그림을 쓰는 것");
        const auto pixels = device.read(*color);
        expect(std::equal(dot.rgba.begin(), dot.rgba.end(), pixels.begin()), "그린 색 " + std::to_string(pixels[0]) + " " + std::to_string(pixels[1]) + " " + std::to_string(pixels[2]));
        // 만드는 데 몇 초 걸리는 셰이더를 뒤에서 만드는 동안 팩을 버려도(서버를 나갔다) 기다리지 않는가
        const auto slow = home / "slow/assets/t";
        std::filesystem::create_directories(slow / "post_effect"), std::filesystem::create_directories(slow / "shaders/post");
        {
            std::ofstream json(slow / "post_effect/slow.json"), code(slow / "shaders/post/slow.fsh", std::ios::binary);
            json << R"({"passes": [{"vertex_shader": "minecraft:core/)" << (MC >= 260400 ? "screentriangle" : "screenquad") << R"(", "fragment_shader": "t:post/slow", "output": "minecraft:main", "inputs": [{"sampler_name": "In", "target": "minecraft:main"}]}]})";
            code << "#version 330\n#extension GL_ARB_separate_shader_objects : require\nuniform sampler2D InSampler;\nlayout(location = 0) in vec2 texCoord;\nlayout(location = 0) out vec4 fragColor;\nvoid main() {\n    vec4 c = vec4(" << std::chrono::steady_clock::now().time_since_epoch().count() % 1000003 << ".0);\n";
            for (int i = 0; i < 1500; i++) code << "    c = sin(c * " << i % 97 << ".5 + texture(InSampler, c.xy + texCoord * " << i << ".0)) + cos(c.wzyx);\n";
            code << "    fragColor = c;\n}\n";
        }
        const Resources heavy({Pack::open("dev/ref/vanilla"), Pack::open(home / "slow", true)});
        auto slowGfx = std::make_unique<RenderContext>(device, compiler, heavy);
        auto dropped = std::make_unique<PostEffects>(*slowGfx, heavy);
        const auto now = [] { return std::chrono::steady_clock::now(); };
        for (const auto until = now() + std::chrono::milliseconds(300); now() < until;) std::this_thread::yield();
        const auto leaving = now();
        dropped.reset(), slowGfx.reset();
        const double waited = std::chrono::duration<double>(now() - leaving).count();
        expect(waited < 0.3, "버릴 때 기다린 시간 " + std::to_string(waited));
        device.waitIdle(), std::filesystem::remove_all(home);
    }
    std::printf("GUI GPU %d프레임, 픽셀 채널 %d개, 오류 %d개, Vulkan 지적 %d개\n", frames, checked, errors, device.validationMessages());
    return errors || device.validationMessages() ? 1 : 0;
}
}
namespace {
using namespace mc;

using Row = std::vector<std::string>;

void fixture(GuiGraphics& g, const Row& header, const Resources& resources) {
    const auto& name = header.at(1);
    if (name == "pip") {
        static const ItemGeometry model = [] {
            ItemGeometry result;
            result.quads.push_back(Quad{{{-.75f, -.625f, 0}, {-.75f, .875f, 0}, {1.125f, .875f, 0}, {1.125f, -.625f, 0}}});
            return result;
        }();
        ItemRender item;
        item.context = ItemDisplayContext::Gui;
        item.oversizedInGui = true;
        item.layers.push_back({&model});
        g.enableScissor(14, 9, 70, 61);
        g.picture({10, 10, 32, 28}, 3, [](Features&, const Mat4&) {});
        g.resolvedItem(item, 34, 19);
        g.disableScissor();
        return;
    }
    if (name == "font") {
        auto font = std::make_shared<FontDescription>();
        font->id = header.at(5);
        StyledRun glyph;
        glyph.style.font = font;
        glyph.text.push_back(char32_t(std::stoul(header.at(6))));
        g.text(StyledText{glyph}, g.width() / 2, g.height() / 2, 0xffffffff);
        return;
    }
    if (name == "gui") {
        g.fill(46, 35, 8, 5, 0x80123456);
        g.fillGradient(6, 12, 37, 45, 0xff102030, 0x70506070);
        g.outline(0, 0, 71, 43, 0xffabcdef);
        g.sprite("hud/hotbar", 5, 70, 182, 22);
        g.sprite("widget/button", 84, 10, 73, 31, 0xd01b42fa);
        g.spritePart("widget/button", 92, 20, 11, 4, 111, 45, 54, 15);
        g.push();
        g.translate(13.25f, 6.75f);
        g.scale(1.25f, .75f);
        g.enableScissor(3, 7, 101, 59);
        g.fill(-3, 15, 100, 62, 0xff765432);
        g.enableScissor(6, 4, 19, 38);
        g.sprite("hud/crosshair", 4, 3, 21, 21);
        g.disableScissor();
        g.disableScissor();
        g.pop();
        g.push();
        g.translate(180.25f, 50.5f);
        g.rotate(.375f);
        g.fill(-8, -6, 18, 14, 0x69ef1059);
        g.pop();
        g.nextStratum();
        g.blurBeforeThisStratum();
        g.text("Test 123", 8, 9, 0xb0fedcba);
        g.centeredText("Hello!", g.width() / 2, 28, 0xffffffff);
        g.wrappedText(Component::literal("red blue green white"), 30, 43, 43, 0xffcc3355, false);
        return;
    }
    if (name == "items") {
        auto sword = newItemStack("minecraft:iron_sword", 4);
        sword.components["minecraft:damage"] = parseSnbt("77");
        g.resolvedItem({}, 11, 22);
        g.itemDecorations(sword, 11, 22, .375f);
        g.deferTooltip({visualOrder({{{}, u"Sword"}}), visualOrder({{{}, u"Ready"}})}, g.width() - 3, g.height() - 1);
        g.extractDeferredElements();
        return;
    }
    Hud h;
    HudInput in;
    if (name == "score") {
        HudInput::Sidebar board;
        board.title = Component::literal("Points");
        board.scores = {{"Bob", "", 8}, {"amy", "", 8}, {"Zed", "", -13}, {"Anna", "", 15}, {"#hide", "", 77}};
        in.sidebar = board;
        h.draw(g, in, Hud::Sidebar);
        return;
    }
    if (name == "chat") {
        in.chat.width = .2, in.chat.scale = .75, in.chat.spacing = .25, in.chat.opacity = .625f;
        h.addChat(Component::literal("Old note"), HudInput::Tag{0xd0d0d0}, 0, Hud::ChatSource::Player);
        for (int i = 0; i < 162; ++i) h.tick(in);
        h.addChat(Component::literal("One two three four five six seven eight nine ten"), HudInput::Tag{0x606060, true}, 0, Hud::ChatSource::Player);
        for (int i = 162; i < 188; ++i) h.tick(in);
        h.addChat(Component::literal("Last!"), {}, 0, Hud::ChatSource::Player);
        h.draw(g, in, Hud::Chat);
        return;
    }
    in.partial = .25f, in.vignette = false, in.attack = HudInput::Attack::Off;
    in.selected = 3, in.health = 13, in.absorption = 5, in.armor = 11, in.food = 15, in.saturation = 1, in.air = 137;
    in.experience = .375f, in.level = 42;
    int ticks = 6;
    if (name == "hurt") {
        ticks = 46;
        in.attack = HudInput::Attack::Crosshair, in.strength = .55f;
        in.hardcore = true, in.health = 3, in.absorption = 0, in.food = 5, in.saturation = 0, in.air = 0, in.underwater = true;
        in.effects = {HudInput::effect("minecraft:poison", 77), HudInput::effect("minecraft:hunger", 260), HudInput::effect("minecraft:speed", 120, true)};
        in.sleepTimer = 35;
    } else if (name == "boss") {
        ticks = 94;
        in.attack = HudInput::Attack::Hotbar, in.strength = .55f;
        in.effects = {HudInput::effect("minecraft:wither", 50), HudInput::effect("minecraft:regeneration", 80)};
        in.bosses = {{Component::literal("King"), .625f, "purple", 10}, {Component::literal("Queen"), .375f, "blue", 0}};
    } else if (name != "hud") {
        if (hudFixture(g, name, resources)) return;
        throw std::runtime_error("unknown fixture " + name);
    }
    h.setTitle(Component::literal("Hello!"));
    h.setSubtitle(Component::literal("Test"));
    h.setOverlayMessage(Component::literal("Ready"), name != "hud");
    for (int i = 0; i < ticks; ++i) h.tick(in);
    h.draw(g, in, Hud::Crosshair | Hud::Hotbar | Hud::Health | Hud::Bars | Hud::Effects | Hud::Boss | Hud::Sleep | Hud::Sidebar | Hud::Action | Hud::Titles);
}

Row splitRow(const std::string& line) {
    Row out;
    std::size_t pos = 0;
    do {
        const auto end = line.find('\t', pos);
        out.push_back(line.substr(pos, end - pos));
        if (end == std::string::npos) break;
        pos = end + 1;
    } while (pos <= line.size());
    return out;
}
GuiRect box(const Row& row) { return {std::stoi(row.at(4)), std::stoi(row.at(5)), std::stoi(row.at(6)), std::stoi(row.at(7))}; }
std::string show(const GuiRect& b) {
    return std::to_string(b.x) + "," + std::to_string(b.y) + " " + std::to_string(b.w) + "x" + std::to_string(b.h);
}
std::string hex(const std::vector<std::uint8_t>& vertices) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string s;
    s.reserve(vertices.size() * 2);
    for (auto c : vertices) s += digits[c >> 4], s += digits[c & 15];
    return s;
}

struct Counts {
    int total = 0, passed = 0;
    void check(bool ok) { ++total; if (ok) ++passed; }
    void print(const std::string& name) const { std::cout << name << " " << passed << "/" << total << "\n"; }
};
struct Verify {
    std::map<std::string, Counts> kinds;
    Counts frames, draws, bytes;
    int errors = 0;
    std::map<std::string, int> reported;
    std::string label;
    void fail(const std::string& why) {
        if (++reported[label] <= 3 && reported.size() <= 12) std::cerr << label << " " << why << "\n";
        ++errors;
    }

    void compare(const GuiGraphics& g, const GuiRenderer::Frame& frame, const std::vector<Row>& ee, const std::vector<Row>& dd) {
        const int before = errors;
        auto elements = g.elements();
        if (ee.size() != elements.size()) fail("elements " + std::to_string(ee.size()) + " vs " + std::to_string(elements.size()));
        for (std::size_t i = 0; i < ee.size(); ++i) {
            const auto& r = ee[i];
            bool ok = i < elements.size();
            if (ok) {
                const auto& e = elements[i];
                ok = r[3] == e.kind && std::stoi(r[1]) == e.stratum && std::stoi(r[2]) == e.layer && box(r) == e.bounds;
                if (!ok) fail("element #" + std::to_string(i) + " " + r[1] + "/" + r[2] + " " + r[3] + " " + show(box(r)) +
                              " vs " + std::to_string(e.stratum) + "/" + std::to_string(e.layer) + " " + e.kind + " " + show(e.bounds));
            }
            kinds[r[3]].check(ok);
        }
        if (dd.size() != frame.draws.size()) fail("draws " + std::to_string(dd.size()) + " vs " + std::to_string(frame.draws.size()));
        for (std::size_t i = 0; i < dd.size(); ++i) {
            const auto& r = dd[i];
            const std::string prefix = "draw #" + std::to_string(i) + " " + r[2] + " " + r[3] + " ";
            const auto& expected = r.at(8);
            bytes.total += int(expected.size() / 2);
            bool ok = i < frame.draws.size();
            if (ok) {
                const auto& d = frame.draws[i];
                const auto texture = d.texture.empty() ? "-" : d.texture;
                const auto scissor = d.scissor.value_or(GuiRect{});
                const std::string light = d.lightmap ? "UI Lightmap" : "-";
                const int blur = int(i) >= frame.firstAfterBlur;
                ok = std::stoi(r[1]) == blur && r[2] == d.pipeline && r[3] == texture && box(r) == scissor && light == r.at(9);
                if (!ok) fail(prefix + r.at(9) + " " + show(box(r)) + " blur=" + r[1] + " vs " + d.pipeline + " " + texture +
                              " " + light + " " + show(scissor) + " blur=" + std::to_string(blur));
                const auto actual = hex(d.vertices);
                if (expected != actual) {
                    const auto stop = std::mismatch(expected.begin(), expected.end(), actual.begin(), actual.end()).first;
                    const auto pos = std::size_t(stop - expected.begin()) / 2;
                    fail(prefix + "byte " + std::to_string(pos) + " of " + std::to_string(expected.size() / 2) + " " +
                         expected.substr(pos * 2, 40) + " vs " + actual.substr(pos * 2, 40));
                    ok = false;
                } else bytes.passed += int(d.vertices.size());
            }
            draws.check(ok);
        }
        frames.check(before == errors);
    }
};

struct Assets {
    Atlas atlas;
    FontManager fonts;
    Font font;
    Language language;
    GuiRenderer renderer;
    std::map<std::string, int> keys;
    explicit Assets(const Resources& r)
        : atlas(r, "minecraft:gui"), fonts(r, "dev/natives/freetype.dll"), font(fonts), language(Language::load(r, "en_us")) {
        renderer.textureSortKey = [this](const std::string& texture) {
            const auto found = keys.find(texture.empty() ? "-" : texture);
            if (found == keys.end()) throw std::runtime_error("no sort key for texture " + texture);
            return found->second;
        };
    }
};

int verify(const std::vector<NamedResources>& packs, const std::string& path, bool onlyItems = false) {
    std::ifstream file(std::filesystem::u8path(path));
    if (!file) throw std::runtime_error("cannot read " + path);
    Verify result;
    std::unique_ptr<Assets> a;
    std::vector<Row> elements, draws;
    Row header;
    int pack = -1;
    std::map<std::pair<int, std::string>, unsigned> scales;
    Counts pipelines, itemDraws, itemBytes;
    std::map<std::pair<int, int>, bool> itemCases;
    for (std::string line; std::getline(file, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto r = splitRow(line);
        if (r[0] == "K") {
            const bool ok = guiPipelineOrder(r.at(1)) == std::stoi(r.at(2));
            pipelines.check(ok);
            if (!ok) result.fail("pipeline order " + r.at(1));
        } else if (r[0] == "Q") {
            const int scale = std::stoi(r.at(1)), foil = std::stoi(r.at(2));
            const auto d = guiItemFixture(scale, foil);
            const bool ok = d.size() == 1 && d[0].pipeline == r.at(3) && d[0].texture == r.at(4) && hex(d[0].vertices) == r.at(5);
            itemDraws.check(ok);
            itemBytes.total += int(r.at(5).size() / 2);
            if (ok) itemBytes.passed += int(d[0].vertices.size());
            itemCases[{scale, foil}] = true;
            if (!ok) {
                const auto actual = d.empty() ? "" : hex(d[0].vertices);
                const auto& expected = r.at(5);
                const auto at = std::size_t(std::mismatch(expected.begin(), expected.end(), actual.begin(), actual.end()).first - expected.begin()) / 2;
                result.fail("item x" + r[1] + " foil=" + r[2] + " byte " + std::to_string(at) + " " +
                            expected.substr(at * 2, 40) + " vs " + actual.substr(at * 2, 40));
            }
        } else if (r[0] == "P") {
            if (!header.empty() || std::stoi(r.at(1)) != ++pack) throw std::runtime_error("missing pack or frame");
            a.reset();
            a = std::make_unique<Assets>(packs.at(pack).resources);
        } else if (!a) throw std::runtime_error("missing P");
        else if (r[0] == "T") a->keys[r.at(1)] = std::stoi(r.at(2));
        else if (r[0] == "F" && header.empty()) header = r;
        else if (r[0] == "E" && r.size() == 8) elements.push_back(std::move(r));
        else if (r[0] == "D" && r.size() == 10) draws.push_back(std::move(r));
        else if (r[0] == "Z" && ((!elements.empty() && !draws.empty()) || header.at(1) == "font")) {
            const auto& name = header.at(1);
            const int w = std::stoi(header.at(2)), h = std::stoi(header.at(3)), scale = std::stoi(header.at(4));
            if (scale < 1 || scale > 4) throw std::runtime_error("invalid scale");
            scales[{pack, name}] |= 1u << (scale - 1);
            result.label = packs[pack].name + " " + name + " x" + std::to_string(scale);
            GuiGraphics g(w, h, scale, a->atlas, a->fonts, a->font, a->language);
            fixture(g, header, packs[pack].resources);
            result.compare(g, a->renderer.prepare(g), elements, draws);
            header.clear(), elements.clear(), draws.clear(), a->keys.clear();
        } else throw std::runtime_error("invalid oracle row " + r[0]);
    }
    if (!header.empty() || !elements.empty() || !draws.empty() || pack + 1 != int(packs.size())) throw std::runtime_error("truncated oracle");
    for (int s = 1; s <= 4; ++s)
        for (int i = 0; i < 3; ++i)
            if (!itemCases[{s, i}]) throw std::runtime_error("missing item quad fixture");
    if (onlyItems) {
        itemDraws.print("3D item draws");
        return result.errors ? 1 : 0;
    }
    if (pipelines.total != (MC >= 260400 ? 13 : 14)) throw std::runtime_error("missing pipeline keys");
    for (int i = 0; i <= pack; ++i)
        for (const auto* name : {"gui", "items", "hud", "hurt", "boss", "score", "chat", "camera", "tab", "subtitles",
                                 "jump", "blink", "locator", "spectator", "pip", "offhand", "gear", "held", "scroll"})
            if (scales[{i, name}] != 15) throw std::runtime_error("missing scale " + packs[i].name + "/" + name);
    std::cout << packs.size() << " packs, GUI scales 1-4\n";
    pipelines.print("pipeline keys"), itemDraws.print("3D item draws"), itemBytes.print("3D item bytes");
    for (const auto& kind : result.kinds) kind.second.print(kind.first);
    result.frames.print("frames"), result.draws.print("draws"), result.bytes.print("bytes in identical buffers");
    std::cout << "Oracle excludes special models, atlas eviction, oversize/PIP contents, GPU pixels and UBOs, "
                 "nonempty spectator pages, obfuscation and player heads. The --gpu test checks vanilla output masks separately.\n";
    return result.errors ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) try {
    if (argc == 3 && std::string(argv[1]) == "--items") return verify({}, argv[2], true);
    auto packs = mc::loadPackList(argc > 1 ? argv[1] : "dev/packs.txt");
    if (argc > 2 && std::string(argv[2]) == "--gpu") return mc::guiGpuCheck(packs.at(0).resources);
    if (argc == 4 && std::string(argv[3]) == "--vanilla") packs.erase(packs.begin() + 1, packs.end());
    mc::loadItems("data/item_components.tsv");
    return verify(packs, argc > 2 ? argv[2] : "build/gui/oracle.tsv");
} catch (const std::exception& e) {
    std::cerr << "verify_gui: " << e.what() << "\n";
    return 1;
}
