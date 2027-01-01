#include "renderer.h"

#include "addons/addons.h"
#include "block_entity_scene.h"
#include "debug_screen.h"
#include "debug_shapes.h"
#include "entity_scene.h"
#include "profile.h"
#include "random.h"
#include "log.h"
#include "scene_look.h"

#include <algorithm>
#include <limits>

namespace mc {

// 언어 파일이 깨졌으면 팩은 그대로 쓰고 번역만 앞의 것을 둔다 (LanguageManager.onResourceManagerReload)
static Language words(const Resources& resources, const Baked::Packs& packs, const std::string& code) {
    static std::unordered_map<std::string, std::string> last;
    Language out;
    try {
        out = Language::load(resources, code);
        Language::rightToLeft = false;
        for (const auto& pack : packs) try {  // 언어의 목록은 팩마다의 pack.mcmeta 에 있다. 먼저 적힌 것이 이긴다
            auto meta = pack->read("assets/pack.mcmeta");
            if (!meta) meta = pack->read("pack.mcmeta");
            const Json json = meta ? Json::first(*meta) : Json();
            const Json *all = json.find("language"), *mine = all ? all->find(code) : nullptr;
            if (!mine) continue;
            Language::rightToLeft = mine->boolean("bidirectional", false);
            break;
        } catch (const JsonError&) {}
    } catch (const std::exception& e) {
        logWarn("Unable to load languages: %s (%s)", code.c_str(), e.what());
        if (last.empty()) out = Language::load(Resources({packs.front()}), "en_us");  // 켤 때부터 깨져 있었다
        else out.entries = last;
    }
    last = out.entries;
    return out;
}

Baked::Key Baked::key(const Options& o) { return {o.mipmapLevels, o.textureFiltering == 2 ? o.maxAnisotropyBit : 0, o.lang, o.forceUnicodeFont, o.japaneseGlyphVariants}; }

Baked::Baked(gpu::Device& device, const ShaderCompiler& compiler, Packs p, const Options& o, const std::filesystem::path& data, const std::filesystem::path& natives)
    : packs(std::move(p)), resources(packs), gfx(device, compiler, resources), post(gfx, resources), atlases(gfx, resources, o.mipmapLevels, o.textureFiltering == 2 ? o.maxAnisotropyBit : 0),
      models(resources, atlases.at("minecraft:blocks").atlas, atlases.at("minecraft:items").atlas), blockModels(resources, models, data / "block_states.tsv"), language(words(resources, packs, o.lang)),
      fonts(resources, natives / "freetype.dll", {o.forceUnicodeFont, o.japaneseGlyphVariants}), made(key(o)) {
    fonts.sprites = [this](const std::string& id, const std::string& name) -> std::optional<FontManager::Uv> {
        const AtlasTexture* a = atlases.find(id);
        if (!a) return std::nullopt;
        const Sprite& s = a->atlas.find(name);
        return FontManager::Uv{s.u0, s.v0, s.u1, s.v1};
    };
}

struct Renderer::Assets {
    Atlases& atlases;
    const AtlasTexture& blocks;
    Textures textures;
    const BlockModels& blockModels;
    ItemModels itemModels;
    std::vector<BiomeTint> tints;
    Mesher mesher;
    Language& language;
    FontManager& fonts;
    Font font;
    ModelDrawer drawer;
    EntityScene entities;
    BlockEntityScene blockEntities;
    GuiSpecialModels special;
    GuiRenderer guiRenderer;
    GuiRenderer::Frame guiFrame;  // 지난번에 만든 화면
    std::unique_ptr<GuiGpu> guiGpu;
    gpu::TexturePtr guiColor, guiDepth;  // 지금 그리는 화면 (흐림 효과가 쓴다)

    static FluidModel fluid(const Atlas& atlas, const char* still, const char* flow, const char* overlay) {
        FluidModel m;
        const Sprite *s = &atlas.find(still), *f = &atlas.find(flow), *o = overlay ? &atlas.find(overlay) : nullptr;
        auto uv = [](const Sprite* p) { return FluidModel::Uv{p->u0, p->v0, p->u1, p->v1}; };
        m.still = uv(s), m.flow = uv(f);
        if (o) m.overlay = uv(o);
        m.hasOverlay = m.tinted = o != nullptr;
        const bool clear = s->transparency.translucent || f->transparency.translucent || (o && o->transparency.translucent);
        const bool holes = s->transparency.transparent || f->transparency.transparent || (o && o->transparency.transparent);
        m.layer = clear ? Layer::Translucent : holes ? Layer::Cutout : Layer::Solid;
        m.faint = s->faint && f->faint && (!o || o->faint);
        return m;
    }

    Mesher::Options meshing(const Game& game, const Options& o) const { return {o.ao, o.cutoutLeaves, o.biomeBlendRadius, blockModels.culledOnly(game.blocks.size())}; }

    Assets(Baked& b, const Game& game, const Options& o, const std::filesystem::path& data)
        : atlases(b.atlases), blocks(atlases.at("minecraft:blocks")), textures(b.gfx.device, b.resources), blockModels(b.blockModels), itemModels(b.resources, b.models, game.registries, &o.keys), tints(loadBiomeTints(game.registries, b.resources)),
          mesher(game.blocks, tints, [this](int state, std::int64_t seed, std::vector<const ModelPart*>& out) { blockModels.parts(state, seed, out); },
                 fluid(blocks.atlas, "minecraft:block/water_still", "minecraft:block/water_flow", "minecraft:block/water_overlay"),
                 fluid(blocks.atlas, "minecraft:block/lava_still", "minecraft:block/lava_flow", nullptr), meshing(game, o)),
          language(b.language), fonts(b.fonts), font(fonts),
          drawer(b.gfx.device, {b.resources, game.registries, game.blocks, blockModels, itemModels, atlases, textures, fonts, font, language, data}),
          entities({game, o, drawer, itemModels, blockModels, textures, font, language}), blockEntities({game, o, drawer}), special(drawer.blockEntities, drawer.callbacks) {
        guiRenderer.playerTexture = [this](const FontDescription& f) { return drawer.skins.get(f.profile, {}, false).bodyId; };
        atlases.dropPixels();  // 아이템 모델까지 다 구웠다
    }
};

Renderer::Renderer(std::shared_ptr<Baked> b, Game& g, const Options& o, const std::filesystem::path& data, bool small)
    : baked(std::move(b)), gfx(baked->gfx), resources(baked->resources), game(g), options(o), aside(small), bank(gfx.device, gfx.shaderCompiler()), features(gfx.device), post(baked->post), clouds(gfx, resources), outliner(data), gizmos(gfx.device) {
    features.bank = &bank;
    assets = std::make_unique<Assets>(*baked, g, o, data);
#if MC >= 260400
    plainComposite = gfx.untouched({"core/screentriangle.vsh", "include/fullscreen_triangle.glsl", "core/oit_composite.fsh", "include/oit.glsl", "include/oit_common.glsl", "include/oit_sample.glsl", "include/oit_depth_sample.glsl", "include/projection.glsl"});
#else
    plainComposite = gfx.untouched({"core/screenquad.vsh", "core/oit_composite.fsh", "include/oit.glsl", "include/oit_common.glsl", "include/oit_sample.glsl", "include/oit_depth_sample.glsl", "include/projection.glsl"});
#endif
    plainGround = gfx.untouched({"core/terrain.vsh", "core/terrain.fsh", "include/projection.glsl", "include/globals.glsl", "include/terrainglobals.glsl", "include/fog.glsl", "include/texture_sampling.glsl"});
#if MC >= 260400
    plainBounds = plainComposite && gfx.untouched({"core/blit_depth_bounds.fsh", "core/oit_depth_bounds_cull.fsh", "core/terrain.vsh", "core/terrain.fsh", "core/rendertype_entity_shadow.vsh", "core/rendertype_entity_shadow.fsh", "core/rendertype_lines.vsh", "core/rendertype_lines.fsh",
                                                   "include/oit_add_transmittance.glsl", "include/oit_depth_bounds.glsl", "include/texture_sampling.glsl", "include/terrainglobals.glsl", "include/globals.glsl", "include/dynamictransforms.glsl"});
#else
    plainBounds = plainComposite && gfx.untouched({"core/blit_screen.fsh", "core/blit_depth.fsh", "core/oit_depth_bounds_cull.fsh", "core/terrain.vsh", "core/terrain.fsh", "core/clouds.vsh", "core/clouds.fsh", "core/rendertype_entity_shadow.vsh", "core/rendertype_entity_shadow.fsh", "core/rendertype_lines.vsh",
                                                   "core/rendertype_lines.fsh", "include/oit_add_transmittance.glsl", "include/oit_depth_bounds.glsl", "include/texture_sampling.glsl", "include/terrainglobals.glsl", "include/globals.glsl", "include/dynamictransforms.glsl"});
#endif
    problems = gfx.problems;
    problems.insert(problems.end(), post.problems.begin(), post.problems.end());
    problems.insert(problems.end(), assets->fonts.problems.begin(), assets->fonts.problems.end());
    const AtlasTexture& celestials = assets->atlases.at("minecraft:celestials");
    sky = std::make_unique<Sky>(gfx, [&](const std::string& name) { const Sprite& s = celestials.atlas.find(fullId(name)); return Float4{s.u0, s.v0, s.u1, s.v1}; },
                                celestials.pointer(), assets->textures.get("minecraft:textures/environment/end_sky.png").texture);
    rain = std::make_unique<RainAndSnow>(gfx, assets->textures);
    border = std::make_unique<WorldBorderRenderer>(gfx, assets->textures, &resources);
    lightmap = gfx.device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 16, 16, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    gfx.device.clear(*lightmap, 1, 1, 1, 1);
    if (!aside) try {
        source = addons::look(gfx), sceneData = data;
    } catch (const std::exception& e) { source.reset(), problems.push_back(e.what()); }
    std::vector<std::uint8_t> red(16 * 16 * 4, 255);  // OverlayTexture: 위 여덟 줄은 맞았을 때의 빨강, 아래는 흰빛
    for (int i = 0; i < 256; i++) {
        std::uint8_t* c = &red[std::size_t(i) * 4];
        if (i / 16 < 8) c[1] = c[2] = 0, c[3] = 178;
        else c[3] = std::uint8_t((1.0f - float(i % 16) / 15.0f * 0.75f) * 255.0f);
    }
    overlay = gfx.device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 16, 16, 0);
    gfx.device.upload(*overlay, red.data(), 16, 16);
}

Renderer::~Renderer() { terrain.reset(); }

Renderer::Parts Renderer::parts() {
    Assets& a = *assets;
    return {a.font, a.language, a.drawer, a.textures, a.atlases, a.blockModels, a.itemModels, a.entities, a.tints};
}

void Renderer::blank(const gpu::TexturePtr& color, const gpu::TexturePtr& depth) {
    gfx.device.clear(*color, 0, 0, 0, 1);
    gfx.device.clearDepth(*depth, 0);
    gfx.globals = gfx.uniform(Std140().ivec3(0, 0, 0).f(options.glintStrength).vec3({}).f(0).vec2(float(color->width), float(color->height)).i(options.menuBackgroundBlurriness).i(options.textureFiltering == 1 ? 1 : 0));
    assets->drawer.begin(0, options.glintSpeed);
    assets->drawer.skins.poll();
}

void Renderer::absent(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Sight::Timing::Result& time) {
    blank(color, depth);
    FirstPersonView view;
    const Fluid in = fluidAt(game.camera(time.camera));
    view.fluid = in == Fluid::Water || in == Fluid::Lava;
    game.cameraDeath(view.dead, view.deathTime, time.camera);
    seen.fov = view.modifiedFov(options.fov * game.fovModifier(time.camera), options);
    if (game.zoom != 1) seen.fov = float(2 * std::atan(std::tan(double(seen.fov * kDegToRad) / 2) / game.zoom) / double(kDegToRad));
    seen.camera = game.camera(time.camera), seen.camera.projection = Mat4::perspective(seen.fov, float(color->width) / float(color->height), 0.05f, 1024);
    hit = interaction ? interaction->target(time.player) : HitResult{};
}

FirstPerson* Renderer::play(const Interaction& i, ThirdPerson* third, Maps* mapItems) {
    interaction = &i, eyes = third, maps = mapItems;
    self = std::make_unique<FirstPerson>(FirstPerson::Assets{game, options, i, assets->drawer, assets->itemModels, assets->blockModels, assets->atlases});
    Assets& a = *assets;
    a.entities.eyes = third, a.entities.play = &i;
    a.blockEntities.play = &i, a.blockEntities.clear();  // 재웠다 깨운 장면이면 열리던 상자가 그사이에 닫혔을 수 있다
    if (maps) {
        maps->reload({gfx.device, a.textures, a.atlases.at("minecraft:map_decorations").atlas, a.fonts, a.font, a.language, &a.atlases, &a.drawer.skins});
        self->bind(*maps), a.entities.bind(*maps);
    }
    return self.get();
}

int Renderer::guiScale(int width, int height, const Options& o) {
    if (o.screenScale) return o.screenScale;
    int scale = 1;  // guiScale 0 은 자동
    while (scale != o.guiScale && scale < width && scale < height && width / (scale + 1) >= 320 && height / (scale + 1) >= 240) scale++;
    return scale + (o.forceUnicodeFont && scale % 2 != 0);
}

bool Renderer::renderGui(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const std::function<void(GuiGraphics&)>& draw) {
    Assets& a = *assets;
    a.guiColor = color, a.guiDepth = depth;
    if (!a.guiGpu) {
        GuiGpu::Assets g{gfx, a.drawer, a.textures, a.fonts, a.atlases.at("minecraft:gui"), *overlay, {}, {}, &a.special};
        g.other = [this, &a](const std::string& id) -> LoadedTexture {
            if (id == DebugScreen::lightmapTexture) return {lightmap, {false, false, false, false, 1, 0}};
            const AtlasTexture* t = a.atlases.find(id);
            return t ? LoadedTexture{t->pointer(), t->texture().sampler} : LoadedTexture{};
        };
        g.blur = [this, &a] { if (post.has("minecraft:blur")) post.apply("minecraft:blur", a.guiColor, a.guiDepth); };
        a.guiGpu = std::make_unique<GuiGpu>(std::move(g));
    }
    if (!draw) {
        PROFILE("화면 그대로 그리기");
        a.guiGpu->render(a.guiFrame, color, depth);
        return false;
    }
    GuiGraphics graphics(color->width, color->height, guiScale(color->width, color->height, options), a.atlases.at("minecraft:gui").atlas, a.fonts, a.font, a.language, &a.itemModels);
    graphics.special = &a.special;
    { PROFILE("화면 만들기"); draw(graphics); }
    PROFILE("화면 그리기");
    if (underlay) underlay(color, depth);
    a.guiFrame = a.guiRenderer.prepare(graphics);
    a.guiGpu->render(a.guiFrame, color, depth);
    a.guiFrame.slots.swap(a.guiFrame.again), a.guiFrame.again.clear(), a.guiFrame.resetAtlas = false;
    return graphics.live || !a.guiFrame.pictures.empty();
}

bool Renderer::guiSame(const std::function<void(GuiGraphics&)>& draw) {
    Assets& a = *assets;
    GuiGraphics graphics(a.guiColor->width, a.guiColor->height, guiScale(a.guiColor->width, a.guiColor->height, options), a.atlases.at("minecraft:gui").atlas, a.fonts, a.font, a.language, &a.itemModels);
    graphics.special = &a.special;
    draw(graphics);
    const auto now = GuiRenderer().prepare(graphics);
    // 아이템은 아틀라스의 자리가 다를 수 있으므로 빼고 견준다
    const auto& old = a.guiFrame.draws;
    if (now.draws.size() != old.size()) return false;
    for (std::size_t i = 0; i < old.size(); i++)
        if (now.draws[i].pipeline != old[i].pipeline || now.draws[i].texture != old[i].texture || !(now.draws[i].scissor == old[i].scissor) || (old[i].texture != "@items" && now.draws[i].vertices != old[i].vertices)) return false;
    return true;
}

void Renderer::tick(bool textures) {
    PROFILE("그림 틱 전부");
    static LegacyRandom random(0x5EED);  // 횃불의 일렁임. 바닐라도 켤 때마다 다르다
    flicker += (random.nextFloat() - random.nextFloat()) * random.nextFloat() * random.nextFloat() * 0.1f;
    flicker *= 0.9f;
    lightmapDirty = true;
    // 서버가 시간을 멈춰도(/tick freeze) 빛과 손과 플레이어는 돈다
    if (textures && game.running()) { PROFILE("  움직이는 그림"); assets->atlases.tick(); }
    { PROFILE("  엔티티 틱"); assets->entities.tick(); }
    assets->blockEntities.events();
    if (game.running()) { PROFILE("  블록 엔티티 틱"); assets->blockEntities.tick(); }
    if (self) self->tick();
}

Renderer::Fluid Renderer::fluidAt(const Camera& c) const {  // Camera.getFluidInCamera
    const World& w = game.world;
    auto height = [&](int x, int y, int z) -> float {
        const BlockFacts& f = game.blocks[w.block(x, y, z)];
        return game.blocks[w.block(x, y + 1, z)].fluid == f.fluid ? 1.0f : f.fluidHeight;
    };
    const int x = mth::floor(c.position[0]), y = mth::floor(c.position[1]), z = mth::floor(c.position[2]);
    if (game.blocks[w.block(x, y, z)].fluid == mc::Fluid::Water && c.position[1] < y + double(height(x, y, z))) return Fluid::Water;
    const float up = std::tan(options.fov * kDegToRad / 2) * 0.05f, side = up * c.projection.m[5] / c.projection.m[0];
    const Float3 points[] = {{0, 0, -0.05f}, {-side, up, -0.05f}, {side, up, -0.05f}, {-side, -up, -0.05f}, {side, -up, -0.05f}};
    for (const Float3& p : points) {
        const Float3 d = c.rotation.rotate(p);
        const double px = c.position[0] + d[0], py = c.position[1] + d[1], pz = c.position[2] + d[2];
        const int bx = mth::floor(px), by = mth::floor(py), bz = mth::floor(pz), state = w.block(bx, by, bz);
        if (game.blocks[state].fluid == mc::Fluid::Lava) {
            if (py <= double(height(bx, by, bz)) + by) return Fluid::Lava;
        } else if (game.blocks.type(state).name == "minecraft:powder_snow") {
            return Fluid::PowderSnow;
        }
    }
    return Fluid::None;
}

Sight::Fog Renderer::fog(const Camera& c, Fluid fluid, float partial, float deltaTicks) {  // FogRenderer.setupFog
    Environment& env = *game.environment;
    Sight::FogInput in;
    in.fluid = fluid, in.spectator = game.cameraSpectator(), in.local = game.cameraEntity() == game.entities.find(game.playerId), in.flat = game.flat;
    in.renderDistance = viewDistance, in.cloudRange = options.cloudRange, in.minY = game.world.dimension().minY;
    in.y = float(c.position[1]), in.deltaTicks = deltaTicks;
    if (fluid == Fluid::Water) {
        in.color = env.rgb("visual/water_fog_color", partial);
        in.start = env.number("visual/water_fog_start_distance", partial), in.end = env.number("visual/water_fog_end_distance", partial);
    } else if (fluid == Fluid::None) {
        in.color = env.rgb("visual/fog_color", partial), in.skyColor = skyColor(partial), in.sunrise = env.get("visual/sunrise_sunset_color", partial);
        in.sunAngle = env.number("visual/sun_angle", partial), in.forwardX = c.rotation.rotate({0, 0, -1})[0];
        const Weather sky = game.weather.seen(game.tweaks);
        in.rain = sky.rainLevel(), in.thunder = sky.thunderLevel();
        in.start = env.number("visual/fog_start_distance", partial), in.end = env.number("visual/fog_end_distance", partial);
        in.sky = env.number("visual/sky_fog_end_distance", partial), in.cloud = env.number("visual/cloud_fog_end_distance", partial);
        const int x = mth::floor(c.position[0]), y = mth::floor(c.position[1]), z = mth::floor(c.position[2]);
        const Nbt* biome = game.registries.value("minecraft:worldgen/biome", game.world.biome(x, y, z));
        in.precipitation = biome && biome->i32("has_precipitation"), in.skyLight = game.world.skyLight(x, y, z);
    }
    Sight::Fog f = game.sight.fog(in, partial);
    const ViewTweaks& tweaks = game.tweaks;
    if (tweaks.fog != 1 && !f.blinded)  // 물속처럼 카메라 뒤에서 시작하는 안개는 카메라로 당긴다
        for (float* v : {&f.start, &f.end, &f.renderStart, &f.renderEnd, &f.sky, &f.cloud}) *v = *v < 0 ? *v / tweaks.fog : *v * tweaks.fog;
    if (tweaks.fogColor) for (std::size_t i = 0; i < 3; i++) f.color[i] = (*tweaks.fogColor)[i];
    return f;
}

Float3 Renderer::skyColor(float partial) const {
    if (!game.sight.skyChanged()) return game.environment->rgb("visual/sky_color", partial);
    const auto [last, now] = game.environment->ends("visual/sky_color");
    return game.sight.skyColor({last[0], last[1], last[2]}, {now[0], now[1], now[2]}, partial);
}

void Renderer::updateLightmap() {  // 틱마다 한 번, 부분 틱은 언제나 1 이다. 애드온이 더하는 빛은 서서히 바뀌므로 달라질 때마다
    if (!lightmapDirty && lightmapLight == game.tweaks.light) return;
    lightmapDirty = false, lightmapLight = game.tweaks.light;
    Environment& env = *game.environment;
    Sight::LightInput in;
    in.skyFactor = env.number("visual/sky_light_factor", 1), in.flicker = flicker, in.gamma = options.gamma, in.darknessScale = options.darknessEffectScale, in.light = game.tweaks.light;
    if (const Entity* me = game.entities.find(game.playerId)) in.tickCount = me->age;
    in.blockTint = env.rgb("visual/block_light_tint", 1), in.skyColor = env.rgb("visual/sky_light_color", 1), in.ambientColor = env.rgb("visual/ambient_light_color", 1), in.nightColor = env.rgb("visual/night_vision_color", 1);
    const Sight::Lightmap l = game.sight.lightmap(in);
    const auto rgb = [](const Float3& c) { return Float4{c[0], c[1], c[2], 0}; };
    const Float4 values[] = {{l.skyFactor, l.blockFactor, l.nightVision, l.darknessScale}, {l.bossDarkening, l.brightness, 0, 0},
                             rgb(l.blockTint), rgb(l.skyColor), rgb(l.ambientColor), rgb(l.nightColor)};
    const gpu::Slice info = gfx.device.transient(values, sizeof values);
    gpu::RenderPass pass(gfx.device, {{lightmap.get(), {}}});
    pass.setPipeline(gfx.pipeline("lightmap"));
    gfx.bindDefaults(pass);
    pass.setUniform("LightmapInfo", info);
    pass.draw(3);
}

#if MC >= 260400
void Renderer::fit(gpu::TexturePtr& t, VkFormat format, const gpu::Texture& screen) {
    if (!t || t->width != screen.width || t->height != screen.height) t = gfx.device.createTexture(format, screen.width, screen.height, format == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
}

// 바닐라는 렌더패스 하나를 서브패스 다섯으로 나눈다: 깊이 범위, 자르기, 투과, 쌓기, 합성. 우리는 그때마다 패스를 하나씩 쓰고 앞의 것을 보통 그림으로 읽는다 (Device::createPipeline)
void Renderer::drawMixed(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Camera& camera, const gpu::SamplerInfo& chunkSampler, bool cloudy, const std::string& ground) {
    gpu::Device& device = gfx.device;
    if (plainComposite && !cloudy && terrain->empty(Layer::Translucent) && features.empty(Features::Mixed) && border->empty() && rain->empty()) return;  // 섞을 것이 없으면 마지막 합성이 모든 픽셀을 버린다
    fit(mix.bounds, VK_FORMAT_R32G32B32A32_SFLOAT, *color), fit(mix.culled, VK_FORMAT_R32G32B32A32_SFLOAT, *color), fit(mix.sum, VK_FORMAT_R16G16B16A16_SFLOAT, *color);
    for (auto& c : mix.coeff) fit(c, VK_FORMAT_R16G16B16A16_SFLOAT, *color);
    const gpu::SamplerInfo nearest{false, false, false, false, 1, 0}, linear{true, true, false, false, 1, 0};
    const auto cover = [&](gpu::RenderPass& pass, const std::string& pipeline) {  // 화면을 덮는 세모 하나
        pass.setPipeline(gfx.pipeline(pipeline));
        gfx.bindDefaults(pass);
        pass.draw(3);
    };
    // 완전히 불투명한 조각(알파 0.99 넘게)이 하나도 나올 수 없으면 범위의 알파 칸은 모두 0이다. 그러면 범위를 베껴서 그 뒤를 자르는 단계는 아무것도 바꾸지 않으므로 뺀다.
    // 구름은 겹쳐 그려져 그보다 짙어질 수 있고, 아이템, 엔티티, 글자는 무엇이든 될 수 있으니 하나라도 있으면 원래대로 한다 (팩은 틴트로 투명도를 바꾸기도 한다)
    const bool faint = used.faint = plainBounds && !cloudy && terrain->faint() && border->empty() && rain->empty() && features.faint(Features::Mixed);
    const std::array<float, 4> zero{0, 0, 0, 0}, nothing{-std::numeric_limits<float>::max(), 0, 0, 0};
    static const char* const kPhases[] = {"depth_bounds", "transmittance", "accumulate"};
    static const char* const kMarks[] = {" 비침: 깊이 범위", " 비침: 투과", " 비침: 쌓기"};
    for (int s = 0; s < 3; s++) {
        const std::string phase = kPhases[s];
        {
            using Color = gpu::RenderPass::Color;
            gpu::RenderPass pass(device, s == 0 ? std::vector<Color>{{mix.bounds.get(), nothing}} : s == 1 ? std::vector<Color>{{mix.coeff[0].get(), zero}, {mix.coeff[1].get(), zero}} : std::vector<Color>{{mix.sum.get(), zero}}, {depth.get(), {}});
            pass.setTexture("Sampler1", *overlay, linear), pass.setTexture("Sampler2", *lightmap, linear);
            if (s > 0) pass.setTexture("DepthBoundsSampler", faint ? *mix.bounds : *mix.culled, nearest);
            if (s == 2) pass.setTexture("Bins0", *mix.coeff[0], nearest), pass.setTexture("Bins1", *mix.coeff[1], nearest);
            lend(pass);
            terrain->draw(Layer::Translucent, pass, assets->blocks.texture(), chunkSampler, *lightmap, ("oit_terrain_multidraw" + ground + "_" + phase).c_str());
            features.draw(Features::Mixed, pass, gfx, camera.view, kPhases[s]);
            border->draw(pass, kPhases[s]);
            rain->draw(pass, camera.view, *lightmap, kPhases[s]);
            if (cloudy) {  // blitClouds
                pass.setTexture("InSampler", *apart.clouds, nearest), pass.setTexture("InDepthSampler", *apart.cloudDepth, nearest);
                cover(pass, "oit_blit_clouds_" + phase);
            }
        }
        device.mark(kMarks[s]);
        if (s > 0 || faint) continue;
        gpu::RenderPass pass(device, {{mix.culled.get(), {}}}, {depth.get(), {}});
        pass.setTexture("DepthBoundsSampler", *mix.bounds, nearest);
        cover(pass, "blit_depth_bounds"), cover(pass, "oit_depth_bounds_cull");
    }
    gpu::RenderPass pass(device, {{color.get(), {}}}, {depth.get(), {}});
    pass.setTexture("Bins0", *mix.coeff[0], nearest), pass.setTexture("Bins1", *mix.coeff[1], nearest), pass.setTexture("DepthBoundsSampler", faint ? *mix.bounds : *mix.culled, nearest), pass.setTexture("AccumulateSampler", *mix.sum, nearest);
    cover(pass, "oit_composite");
}

void Renderer::lend(gpu::RenderPass& pass) const {
    const gpu::SamplerInfo nearest{false, false, false, false, 1, 0};
    if (apart.sky) pass.setTexture("SkySampler", *apart.sky, nearest);
    if (apart.clouds) pass.setTexture("CloudsSampler", *apart.clouds, nearest), pass.setTexture("CloudsDepthSampler", *apart.cloudDepth, nearest);
    if (apart.waterMask) pass.setTexture("WaterMaskSampler", *apart.waterMask, nearest);
}
#else
void Renderer::drawMixed(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Camera& camera, const gpu::SamplerInfo& chunkSampler, bool cloudy) {
    gpu::Device& device = gfx.device;
    if (plainComposite && !cloudy && terrain->empty(Layer::Translucent) && features.empty(Features::Mixed) && border->empty() && rain->empty()) return;  // 섞을 것이 없으면 마지막 합성이 모든 픽셀을 버린다
    const int w = color->width, h = color->height;
    if (!mix.sum || mix.sum->width != w || mix.sum->height != h) {
        const auto make = [&](VkFormat f) { return device.createTexture(f, w, h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT); };
        mix.bounds = make(VK_FORMAT_R32G32B32A32_SFLOAT), mix.culled = make(VK_FORMAT_R32G32B32A32_SFLOAT);
        for (auto& c : mix.coeff) c = make(VK_FORMAT_R16G16B16A16_SFLOAT);
        mix.sum = make(VK_FORMAT_R16G16B16A16_SFLOAT);
        mix.clouds = device.createTexture(VK_FORMAT_D32_SFLOAT, w, h, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT), mix.terrain = device.createTexture(VK_FORMAT_D32_SFLOAT, w, h, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    }
    const gpu::SamplerInfo nearest{false, false, false, false, 1, 0}, linear{true, true, false, false, 1, 0};
    const auto cover = [&](gpu::RenderPass& pass, const char* pipeline, const char* name, const gpu::Texture& from) {  // 화면을 덮는 세모 하나
        pass.setPipeline(gfx.pipeline(pipeline));
        gfx.bindDefaults(pass);
        pass.setTexture(name, from, nearest);
        pass.draw(3);
    };
    const bool masked = !features.empty(Features::Mask);  // 배 안에 물이 보이지 않게 하는 막. 지형의 물에만 걸린다
    const auto mask = [&] {
        gpu::RenderPass pass(device, {}, {mix.terrain.get(), {}});
        cover(pass, "blit_depth", "InSampler", *depth);
        features.draw(Features::Mask, pass, gfx, camera.view);
    };
    if (masked) mask();
    // 완전히 불투명한 조각(알파 0.99 넘게)이 하나도 나올 수 없으면 범위의 알파 칸은 모두 0이다. 그러면 범위를 베껴서(blit) 그 뒤를 자르는(cull) 두 단계는 아무것도 바꾸지 않으므로 뺀다.
    // 그때는 합성이 보는 가까운 깊이(B)에 구름이 섞이지 않게 구름은 RG 만 적는다. 아이템, 엔티티, 글자가 하나라도 비치면 원래대로 한다 (팩은 틴트로 투명도를 바꾸기도 한다)
    const bool faint = plainBounds && terrain->faint() && border->empty() && rain->empty() && features.faint(Features::Mixed);
    used.faint = faint;
    const gpu::TexturePtr& culled = faint ? mix.bounds : mix.culled;
    const std::array<float, 4> zero{0, 0, 0, 0}, nothing{-std::numeric_limits<float>::max(), 0, 0, 0};
    static const char* const kPhases[] = {"depth_bounds", "transmittance", "accumulate"};
    static const char* const kTerrain[] = {"oit_terrain_multidraw_depth_bounds", "oit_terrain_multidraw_transmittance", "oit_terrain_multidraw_accumulate"};
    static const char* const kMarks[] = {" 비침: 깊이 범위", " 비침: 투과", " 비침: 쌓기"};
    for (int s = 0; s < 3; s++) {
        const auto targets = [&](bool first, const gpu::TexturePtr& bounds) {
            using Color = gpu::RenderPass::Color;
            const auto from = [&](const std::array<float, 4>& c) { return first ? std::optional(c) : std::nullopt; };
            return s == 0 ? std::vector<Color>{{bounds.get(), from(nothing)}} : s == 1 ? std::vector<Color>{{mix.coeff[0].get(), from(zero)}, {mix.coeff[1].get(), from(zero)}} : std::vector<Color>{{mix.sum.get(), from(zero)}};
        };
        const auto inputs = [&](gpu::RenderPass& pass) {
            pass.setTexture("Sampler1", *overlay, linear), pass.setTexture("Sampler2", *lightmap, linear);
            if (s > 0) pass.setTexture("DepthBoundsSampler", *culled, nearest);
            if (s == 2) pass.setTexture("Coeff0", *mix.coeff[0], nearest), pass.setTexture("Coeff1", *mix.coeff[1], nearest);
        };
        const auto water = [&](gpu::RenderPass& pass) { inputs(pass), terrain->draw(Layer::Translucent, pass, assets->blocks.texture(), chunkSampler, *lightmap, kTerrain[s]); };
        const auto rest = [&](gpu::RenderPass& pass) {
            inputs(pass);
            features.draw(Features::Mixed, pass, gfx, camera.view, kPhases[s]);
            border->draw(pass, kPhases[s]);
            rain->draw(pass, camera.view, *lightmap, kPhases[s]);
        };
        if (masked) {
            { gpu::RenderPass pass(device, targets(true, mix.bounds), {mix.terrain.get(), {}}); water(pass); }
            gpu::RenderPass pass(device, targets(false, mix.bounds), {depth.get(), {}});
            rest(pass);
        } else {
            gpu::RenderPass pass(device, targets(true, mix.bounds), {depth.get(), {}});
            water(pass), rest(pass);
        }
        device.mark(kMarks[s]);
        if (s == 0 && !faint) {  // executeDepthBoundsCull
            gpu::RenderPass pass(device, {{mix.culled.get(), {}}}, {depth.get(), {}});
            cover(pass, "blit_depth_bounds", "InSampler", *mix.bounds);
            cover(pass, "oit_depth_bounds_cull", "DepthBoundsSampler", *mix.bounds);
        }
        if (cloudy) {
            gpu::RenderPass pass(device, targets(false, culled), {mix.clouds.get(), {}});
            if (s == 0) cover(pass, "blit_depth_during_depth_bounds", "InSampler", *depth);
            inputs(pass);
            clouds.draw(pass, camera.view, s == 0 && faint ? "bounds_only" : kPhases[s]);
        }
        device.mark(" 비침: 자르기와 구름");
        if (s == 0 && masked) mask();
    }
    gpu::RenderPass pass(device, {{color.get(), {}}}, {depth.get(), {}});
    pass.setTexture("Coeff0", *mix.coeff[0], nearest), pass.setTexture("Coeff1", *mix.coeff[1], nearest), pass.setTexture("DepthBoundsSampler", *mix.bounds, nearest);
    cover(pass, "oit_composite", "Sampler0", *mix.sum);
}
#endif

void Renderer::updateLook(int w, int h, std::string& notice) {
    if (!source) return;
    const bool tracked = look && look->states;
    look = source->update(w,h,game,options,sceneData,notice);
    if (terrain && tracked != bool(look && look->states)) terrain->trackStates(!tracked);
    useLook = false;
    assets->entities.look = nullptr;
}

void Renderer::render(World& world, const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Sight::Timing::Result& time, double seconds) {
    gpu::Device& device = gfx.device;
    const float partial = time.world;
    if (!game.environment) {
        device.clear(*color, 0, 0, 0, 0);
        return;
    }
    device.mark("시작");
    const int reach = world.effectiveDistance(options.renderDistance);
    if (epoch != game.epoch || viewDistance != reach) {
        viewDistance = reach;
        if (std::exchange(epoch, game.epoch) != game.epoch) assets->blockEntities.clear();  // 시야 거리만 바뀌었으면 열려 있던 상자는 열린 채다
        terrain.reset();
        assets->mesher.set(assets->meshing(game, options));
        const bool vanillaVertex = gfx.untouched({"core/terrain.vsh", "include/globals.glsl", "include/projection.glsl", "include/terrainglobals.glsl"});
        terrain = std::make_unique<Terrain>(gfx, world, assets->mesher, assets->blocks.atlas.width, assets->blocks.atlas.height,
                                            Terrain::Options{viewDistance, options.chunkSectionFadeInTime, vanillaVertex});
        if (look && look->states) terrain->trackStates(true);
        terrain->rebuilt = [this](SectionPos at, std::int64_t started) { if (!transient.empty()) transient.rebuilt(at, started); };
    }
    terrain->setFade(steady ? 0 : options.chunkSectionFadeInTime);
    // 색이 바뀌면 그 블록이 든 구역을 모두 다시 만든다. 틱마다 색을 바꾸는 애드온이 있어도 먼 구역까지 차례가 오게, 앞의 것이 끝난 다음에 옮긴다
    if (game.tweaks.dyes != world.dyes && (seconds - dyed > 3 || !terrain->busy())) dyed = seconds, world.dye(game.tweaks.dyes);
    { PROFILE("월드 빛"); world.update(); }

    const float width = float(color->width), height = float(color->height), distance = float(viewDistance * 16);
    const float far = std::max(distance * 4, float(options.cloudRange * 16));
    FirstPersonView view;
    const Entity* watching = game.cameraEntity();
    const EntityView* body = watching ? assets->entities.viewOf(watching->id) : nullptr;
    float fov = 0;
    const auto widen = [&](Fluid in) {
        view.fluid = in == Fluid::Water || in == Fluid::Lava;
        if (self) view = self->view(body, time.camera, far, view.fluid);
        else game.cameraDeath(view.dead, view.deathTime, time.camera);
        fov = view.modifiedFov(options.fov * game.fovModifier(time.camera), options);
    };
#if MC >= 260400
    // Camera.update 는 시야각부터 정한다: 물에 드나들 때의 시야각은 한 프레임 늦고, 3인칭의 벽 피하기는 화면의 모서리까지 본다
    widen(lastFluid);
    if (eyes) {
        const float up = std::tan(std::max(fov, options.fov) * kDegToRad / 2) * 0.05f, side = up * width / height;
        eyes->corner = std::max(0.1f, std::sqrt(0.05f * 0.05f + up * up + side * side));
    }
#endif
    Camera camera = game.camera(time.camera);
    camera.projection = Mat4::perspective(options.fov, width / height, 0.05f, far);
    const Fluid fluid = fluidAt(camera);
#if MC >= 260400
    lastFluid = fluid;
#else
    widen(fluid);
#endif
    if (game.zoom != 1) fov = float(2 * std::atan(std::tan(double(fov * kDegToRad) / 2) / game.zoom) / double(kDegToRad));
    // 줌과 흔들림은 가시성 판정을 좁히지 않는다.
    if (fov > options.fov) camera.projection = Mat4::perspective(fov, width / height, 0.05f, far);
    camera.updateFrustum();
    if (fov < options.fov) camera.projection = Mat4::perspective(fov, width / height, 0.05f, far);
    seen = {camera, fov};
    const ViewTweaks& tweaks = game.tweaks;
    if (self && !tweaks.detached()) camera.projection = view.levelProjection(camera.projection, options);
    const Double3& eye = camera.position;
    const int bx = mth::floor(eye[0]), by = mth::floor(eye[1]), bz = mth::floor(eye[2]);
    const std::int64_t gameTime = game.clocks.gameTime;
    Environment& env = *game.environment;

    gfx.globals = gfx.uniform(Std140().ivec3(bx, by, bz).f(options.glintStrength).vec3({float(bx - eye[0]), float(by - eye[1]), float(bz - eye[2])}).f((float(gameTime % 24000) + partial) / 24000)
        .vec2(width, height).i(options.menuBackgroundBlurriness).i(options.textureFiltering == 1 ? 1 : 0));
    Sight::Fog f;
    { PROFILE("안개"); f = fog(camera, fluid, partial, time.delta); }
    const Weather weather = game.weather.seen(tweaks);
    const float rainLevel = weather.rainLevel();
    std::optional<SkyState> dome;
    if ((f.renderSky || look) && game.skybox != "none" && !tweaks.hidden[ViewTweaks::Sky]) {
        SkyState& s = dome.emplace();
        s.box = game.skybox == "end" ? SkyState::Box::End : SkyState::Box::Overworld;
        s.sunAngle = env.number("visual/sun_angle", partial) * kDegToRad;
        s.moonAngle = env.number("visual/moon_angle", partial) * kDegToRad;
        s.starAngle = env.number("visual/star_angle", partial) * kDegToRad;
        s.rainBrightness = 1 - rainLevel;
        s.starBrightness = env.number("visual/star_brightness", partial);
        s.sunrise = env.get("visual/sunrise_sunset_color", partial);
        s.moonPhase = int(env.number("visual/moon_phase", partial));
        s.color = skyColor(partial);
        s.endFlash = game.sight.end.intensity(partial), s.endFlashX = game.sight.end.x, s.endFlashY = game.sight.end.y;
#if MC >= 260400
        s.occluder = env.get("visual/has_sky_occluder", partial)[0] != 0;
        const bool below = game.belowWorld(partial), under = fluid == Fluid::Water;
        s.occluderStart = below ? 15.0f : under ? 40.0f : -1.0f, s.occluderEnd = below ? 10.0f : under ? 20.0f : -8.0f;
        s.fog = f.color;
#else
        s.darkDisc = game.darkDisc(partial);
#endif
    }
    std::optional<SceneFrame> frame;
    if (look) {
        frame.emplace(SceneFrame{gfx, *color, *depth, camera, dome && world.dimension().skyLight ? &*dome : nullptr, f, fluid,
                                 weather.thunderLevel(), time.delta, world.skyLight(bx, by, bz), epoch, *terrain, features, assets->blocks.texture(), *lightmap, options});
        frame->seconds = seconds, frame->partial = partial, frame->interaction = interaction;
        frame->brightness = env.number("visual/sky_light_factor",partial);
        useLook = look->prepare(*frame);
        assets->entities.look = useLook ? look : nullptr;
    }
    updateLightmap();
    gfx.projection = gfx.uniform(Std140().mat4(camera.projection));
    gfx.fog = gfx.uniform(Std140().vec4(f.color).f(f.start).f(f.end).f(f.renderStart).f(f.renderEnd).f(f.sky).f(f.cloud));
    auto unit = [](float x, float y, float z) { const float k = 1 / std::sqrt(x * x + y * y + z * z); return Float3{x * k, y * k, z * k}; };
    gfx.lighting = gfx.uniform(Std140().vec3(unit(0.2f, 1, -0.7f)).vec3(world.dimension().netherShade ? unit(-0.2f, -1, 0.7f) : unit(-0.2f, 1, 0.7f)));

    const bool split = useLook && look->separate;
    const bool improved = options.improvedTransparency && !(useLook && look->sorted);
    const bool insideBlock = (game.spectator() || tweaks.detached()) && game.blocks[world.block(bx, by, bz)].is(BlockFacts::SolidRender);
    { PROFILE("지형 고르기"); terrain->update(world, camera, seconds, !insideBlock, options.prioritizeChunkUpdates, !improved, useLook ? look->view : nullptr, useLook ? look->inner : nullptr); }
    if (debug && debug->enabled(DebugScreen::Id::ChunkRenderStats)) drawnSections = terrain->drawn(camera);

    const int skyDarken = int(15.0f - env.number("gameplay/sky_light_level", 1));
    features.clear();
    features.scene = useLook && (look->programs || look->states) ? look : nullptr;
    assets->drawer.improved = improved;
    assets->drawer.moving.begin({&world, &game.blocks, &assets->blockModels, &assets->tints, &assets->blocks.texture(), options.ao, options.cutoutLeaves});
    features.overlay = overlay.get();
    assets->drawer.begin(seconds, options.glintSpeed);
    assets->drawer.skins.poll();
    ItemContext level;  // 시계와 나침반 모델이 보는 것
    level.level = true;
    level.dimension = world.dimension().name;
    level.gameTime = gameTime;
    if (game.spawn) level.spawn = ItemContext::Place{game.spawn->dimension, game.spawn->pos[0], game.spawn->pos[1], game.spawn->pos[2]};
    level.sunAngle = env.number("visual/sun_angle", 1), level.moonPhase = int(env.number("visual/moon_phase", 1));
    if (maps) maps->beginFrame(features);
    assets->entities.hideHud = self && self->hidden;
    const bool firstPerson = !eyes || eyes->firstPerson(game);
    if (self) self->noHands = tweaks.hidden[ViewTweaks::Hand];
    hit = interaction ? interaction->target(time.player) : HitResult{};
    assets->entities.pickId = hit.entity;
    assets->blockEntities.firstPerson = firstPerson;
    assets->blockEntities.gizmos = &gizmos;
    gizmos.begin(camera, watching, firstPerson, hitboxes, chunkBorders ? &world.dimension() : nullptr);
    gizmos.shared = &features, gizmos.context = &level;
    if (shapes) shapes(gizmos, assets->drawer, partial), gizmos.onTop = false;
    if (debug) {
        using Id = DebugScreen::Id;
        if (debug->enabled(Id::ChunkSectionOctree)) terrain->debugOctree(gizmos, assets->drawer, camera);
        const bool paths = debug->enabled(Id::ChunkSectionPaths), faces = debug->enabled(Id::ChunkSectionVisibility);
        terrain->trace(paths || faces);
        if (paths || faces) terrain->debugCulling(gizmos, paths, faces);
        gizmos.level(game, assets->drawer, *debug, seconds);
        if (debug->enabled(Id::VisualizeCollisionBoxes) || debug->enabled(Id::VisualizeEntitySupportingBlocks) || debug->enabled(Id::VisualizeSolidFaces))
            debugShapes(gizmos, game, camera, *debug, obstacles);
    }
    assets->entities.gizmos = hitboxes ? &gizmos : nullptr;
    assets->entities.lineWidth = std::max(2.5f, width / 1920 * 2.5f), assets->entities.fov = seen.fov, assets->entities.aspect = width / height;
    { PROFILE("엔티티"); assets->entities.submit(features, camera, time, *terrain, level, skyDarken); }
    features.material = 0;
    { PROFILE("블록 엔티티"); assets->blockEntities.submit(features, camera, partial, *terrain, level); }
    for (const auto& [at, stage] : game.cracks) {
        const BlockPos p = World::unpacked(at);
        const double dx = p.x + 0.5 - eye[0], dy = p.y + 0.5 - eye[1], dz = p.z + 0.5 - eye[2];
        if (dx * dx + dy * dy + dz * dz > 1024) continue;
        const int state = world.block(p.x, p.y, p.z);
        const BlockFacts& b = game.blocks[state];
        const auto shift = blockOffset(b, p.x, p.y, p.z);
        assets->drawer.crack(features, state, Mesher::seed(p.x + b.seedFrom[0], p.y + b.seedFrom[1], p.z + b.seedFrom[2]),
                             {float(p.x - eye[0]) + float(shift[0]), float(p.y - eye[1]) + float(shift[1]), float(p.z - eye[2]) + float(shift[2])}, stage);
    }
    if (!transient.empty()) transient.submit(features, camera, world, game.blocks, assets->blockModels, assets->drawer, assets->blocks.texture(), assets->tints, options.ao, options.cutoutLeaves, std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    if (interaction && self && !tweaks.hidden[ViewTweaks::Outline]) outliner.submit(features, assets->drawer, game, *interaction, camera, width, hit, self->hidden, options.highContrastBlockOutline, improved);
    if (extra) { PROFILE("입자"); extra(features, camera, partial); }
    { PROFILE("정점 올리기"); assets->drawer.upload(), features.prepare(improved, split), gizmos.prepare(gfx); }
    { PROFILE("비"); rain->prepare(world, game.registries, camera, gameTime, partial, tweaks.hidden[ViewTweaks::Weather] ? 0 : rainLevel, options.weatherRadius, game.seaLevel); }
    border->prepare(game.border, camera, partial, distance, far, seconds);
    const Float4 cloudColor = env.get("visual/cloud_color", partial);
    bool cloudy = options.clouds != Options::Clouds::Off && cloudColor[3] > 0 && !tweaks.hidden[ViewTweaks::Clouds];
    if (cloudy) { PROFILE("구름"); clouds.prepare(cloudColor, options.clouds == Options::Clouds::Fancy, env.number("visual/cloud_height", partial), options.cloudRange, eye[0], eye[1], eye[2], gameTime, partial); }
    if (cloudy) {  // 구름이 화면 밖이면 그리지 않는다. 걸음에 흔들린 마지막 투영으로 본다
        Camera last = camera;
        last.updateFrustum();
        cloudy = clouds.inSight(last);
    }

    PROFILE("명령 적기와 나머지");
    device.mark("올리기, 모델 펴기");
    const gpu::Texture& surfaceLight = useLook ? look->light(*frame) : *lightmap;
    if (useLook) look->before(*frame);
    gfx.scene = useLook && look->programs ? look : nullptr;

    // 바닐라는 하늘을 먼저 칠하고 땅으로 덮는다. 불투명한 땅은 섞지 않고 덮어쓰므로, 땅을 먼저 그리고 아직 빈 픽셀에만 하늘을 칠해도 그림이 같다. 가려질 하늘을 셈하지 않는다 (팩의 하늘은 무거울 수 있다).
    // 그다음의 엔티티와 글자는 섞을 수 있으니 하늘 뒤에 그린다
#if MC >= 260400
    const gpu::SamplerInfo nearest{false, false, false, false, 1, 0};
    const bool mixed = improved;
    const bool foggy = options.improvedFog && !gfx.scene;  // 쉐이더팩은 하늘과 안개를 스스로 그린다
    if (foggy) {  // LevelRenderer.addSkyPass: 땅의 안개가 이 그림을 본다
        fit(apart.sky, VK_FORMAT_R8G8B8A8_UNORM, *color);
        gpu::RenderPass pass(device, {{apart.sky.get(), f.color}});
        if (dome && f.renderSky) sky->render(pass, camera.view, *dome);
    }
    if (mixed) {  // addCloudsPass
        fit(apart.clouds, VK_FORMAT_R8G8B8A8_UNORM, *color), fit(apart.cloudDepth, VK_FORMAT_D32_SFLOAT, *color);
        gpu::RenderPass pass(device, {{apart.clouds.get(), std::array<float, 4>{0, 0, 0, 0}}}, {apart.cloudDepth.get(), 0.0f});
        if (cloudy) clouds.draw(pass, camera.view);
    }
    const bool masked = !features.empty(Features::Mask);  // 배 안에 물이 보이지 않게 하는 막. 지형의 물에만 걸린다
    if (masked) {
        fit(apart.waterMask, VK_FORMAT_R32_SFLOAT, *color);
        gpu::RenderPass pass(device, {{apart.waterMask.get(), std::array<float, 4>{-1, -1, -1, -1}}});
        features.draw(Features::Mask, pass, gfx, camera.view);
    }
    device.mark("하늘, 구름, 물막이");
    const std::string ground = foggy ? mixed ? "_fog_clouds" : "_fog" : "", water = ground + (masked ? "_mask" : "");  // Pipelines.java 의 이름
    const bool skyLast = used.skyLast = !foggy && plainGround && sky->canFollow && !(useLook && look->customSky);
    used.faint = false;
    std::optional<std::array<float, 4>> fresh = f.color;
#else
    const bool skyLast = used.skyLast = plainGround && sky->canFollow && !(useLook && look->customSky);
    used.faint = false;
    std::optional<std::array<float, 4>> fresh = std::array<float, 4>{f.color[0], f.color[1], f.color[2], 0};
#endif
    std::optional<float> freshDepth = 0.0f;
#if MC >= 260400
    if (dome && f.renderSky && !skyLast && !foggy) {
#else
    if (dome && f.renderSky && !skyLast) {
#endif
        gpu::RenderPass pass(device, {{color.get(), std::exchange(fresh, std::nullopt)}}, {depth.get(), std::exchange(freshDepth, std::nullopt)});
        sky->render(pass, camera.view, *dome, false, useLook && look->customSky ? &f.color : nullptr);
        device.mark("하늘");
    }
    const gpu::SamplerInfo chunkSampler{true, true, false, false, options.anisotropy(), 1000};
    const auto draw = [&](gpu::RenderPass& pass, Features::Stage stage, Features::Subset subset = Features::All) {
        const gpu::SamplerInfo linear{true, true, false, false, 1, 0};
        pass.setTexture("Sampler1", *overlay, linear);
        pass.setTexture("Sampler2", subset == Features::Surfaces ? surfaceLight : *lightmap, linear);
        features.draw(stage, pass, gfx, camera.view, nullptr, subset);
    };
    const auto drawGround = [&](gpu::RenderPass& pass) {
#if MC >= 260400
        lend(pass);
        terrain->draw(Layer::Solid, pass, assets->blocks.texture(), chunkSampler, surfaceLight, ("solid_terrain_multidraw" + ground).c_str());
        device.mark("지형 불투명");
        terrain->draw(Layer::Cutout, pass, assets->blocks.texture(), chunkSampler, surfaceLight, ("cutout_terrain_multidraw" + ground).c_str());
#else
        terrain->draw(Layer::Solid, pass, assets->blocks.texture(), chunkSampler, surfaceLight);
        device.mark("지형 불투명");
        terrain->draw(Layer::Cutout, pass, assets->blocks.texture(), chunkSampler, surfaceLight);
#endif
        device.mark("지형 구멍(잎)");
        if (dome && f.renderSky && skyLast) {
            pass.setDepthRange(0, 0), sky->render(pass, camera.view, *dome, true), pass.setDepthRange(0, 1);
            device.mark("하늘");
        }
    };
    const bool late = useLook && look->late;
    const bool splitHand = split && (late || look->splitHand);
    const auto drawHands = [&](bool keep, bool rest, SceneLook::HandPart part = SceneLook::Whole) {
        if (!self) return;
        PROFILE("손");
        auto* saved = gfx.scene;
        if (useLook && look->programs) gfx.scene = look, look->hand = true, look->rest = rest, look->handPart = part;
        self->draw(gfx, camera, view, level, skyDarken, time.player, *color, *depth, *lightmap, *overlay, keep, firstPerson);
        if (gfx.scene) look->hand = look->rest = false, look->handPart = SceneLook::Whole, gfx.scene = saved;
    };
    if (split) {
        {
            gpu::RenderPass pass(device, {{color.get(), std::exchange(fresh, std::nullopt)}}, {depth.get(), std::exchange(freshDepth, std::nullopt)});
            drawGround(pass);
            draw(pass, Features::Opaque, Features::Surfaces);
            draw(pass, Features::DepthModels, Features::Surfaces);
        }
        if (splitHand) drawHands(true, false, SceneLook::SolidHand);
        look->after(*frame);
    }
    {
        gpu::RenderPass pass(device, {{color.get(), fresh}}, {depth.get(), freshDepth});
        if (!split) drawGround(pass);
        draw(pass, Features::Opaque, split ? Features::Details : Features::All);
        gizmos.draw(Features::Opaque, pass, gfx);
#if MC >= 260400
        if (dome && f.renderSky && foggy) {  // blitSky: 아직 아무것도 없는 자리에만
            pass.setPipeline(gfx.pipeline("blit_sky"));
            gfx.bindDefaults(pass);
            pass.setTexture("InSampler", *apart.sky, nearest);
            pass.draw(3);
            device.mark("하늘 옮기기");
        }
#endif
        if (!improved) {
        draw(pass, Features::Clear);
        gizmos.draw(Features::Clear, pass, gfx);
        draw(pass, Features::ClearItems);
        device.mark("엔티티");
#if MC >= 260400
        if (split) lend(pass);  // 빛을 합성한 뒤에는 새 패스다
        terrain->draw(Layer::Translucent, pass, assets->blocks.texture(), chunkSampler, *lightmap, ("translucent_terrain_multidraw" + water).c_str());
#else
        terrain->draw(Layer::Translucent, pass, assets->blocks.texture(), chunkSampler, *lightmap);
#endif
        draw(pass, Features::LateClear);
        device.mark("지형 비침");
        if (cloudy) clouds.draw(pass, camera.view);
        rain->draw(pass, camera.view, *lightmap);
        border->draw(pass);
        device.mark("구름, 비");
        }
    }
    if (improved) {
        PROFILE("개선된 투명도");
#if MC >= 260400
        drawMixed(color, depth, camera, {true, true, false, false, options.anisotropy(), 1000}, cloudy, water);
#else
        drawMixed(color, depth, camera, {true, true, false, false, options.anisotropy(), 1000}, cloudy);
#endif
        if (!gizmos.empty(Features::Clear)) {  // ponytail: F3+B 의 선은 섞지 않고 위에 그린다
            gpu::RenderPass pass(device, {{color.get(), {}}}, {depth.get(), {}});
            pass.setTexture("Sampler2", *lightmap, {true, true, false, false, 1, 0});  // 글자
            gizmos.draw(Features::Clear, pass, gfx);
        }
        device.mark("개선된 투명도");
    }

    gfx.scene = nullptr;
    if (splitHand) drawHands(true, false, SceneLook::ClearHand);
    else if (late) drawHands(true, false);  // 팩의 후처리는 손까지 그린 그림을 본다
    if (useLook) look->translucent(*frame);
    const bool outlined = !aside && !features.empty(Features::Outlines);
    if (outlined) {  // 발광 테두리: 따로 그려서 테만 남긴 다음 화면에 얹는다
        if (!outline || outline->width != color->width || outline->height != color->height) outline = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, color->width, color->height, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        {
            gpu::RenderPass pass(device, {{outline.get(), std::array<float, 4>{0, 0, 0, 0}}});
            features.draw(Features::Outlines, pass, gfx, camera.view);
        }
        if (post.has("minecraft:entity_outline")) post.apply("minecraft:entity_outline", color, depth, {{"minecraft:entity_outline", {outline, nullptr}}});
    }

    const auto drawTop = [&] {
        if (features.empty(Features::OnTop)) return;
        gpu::RenderPass pass(device, {{color.get(), {}}});
        pass.setTexture("Sampler1", *overlay, {true, true, false, false, 1, 0});
        pass.setTexture("Sampler2", *lightmap, {true, true, false, false, 1, 0});
        features.draw(Features::OnTop, pass, gfx, camera.view);
    };
    if (!late) drawTop();

    PROFILE("후처리와 손");
    if (!aside && (!effectsReady || requested != game.postEffects || lastSpectated != spectated)) {
        effectsReady = true, requested = game.postEffects, lastSpectated = spectated;
        std::vector<std::string> effects;
        auto add = [&](const std::string& id) { if (post.mainOnly(id)) effects.push_back(id); };
        add("minecraft:end_of_frame");
        for (const auto& id : requested) add(id);
        if (!spectated.empty()) add(spectated);
        for (const auto& id : lastEffects)
            if (std::find(effects.begin(), effects.end(), id) == effects.end()) post.forget(id);
        lastEffects.swap(effects);
    }
    const bool keep = !lastEffects.empty();
    if (!late) {
        gizmos.drawTop(gfx, *color, *depth, *lightmap, *overlay, keep);
        if (!splitHand) drawHands(keep, false);
    }
    if (late) {  // 팩의 그림이 끝났다. 팩이 맡지 않은 것을 그 위에 얹는다
        look->finish(*frame);
        gfx.scene = look, look->rest = true;
        {
            gpu::RenderPass pass(device, {{color.get(), {}}}, {depth.get(), {}});
            for (const auto stage : {Features::Opaque, Features::DepthModels, Features::Clear, Features::ClearItems, Features::LateClear}) {
                draw(pass, stage);
                if (stage == Features::Opaque || stage == Features::Clear) gizmos.draw(stage, pass, gfx);
            }
            border->draw(pass);
        }
        look->rest = false, gfx.scene = nullptr;
        if (std::exchange(look->left, false)) drawHands(true, true);
        drawTop(), gizmos.drawTop(gfx, *color, *depth, *lightmap, *overlay, true);
    }
    if (outlined) {
        gpu::RenderPass pass(device, {{color.get(), {}}});
        pass.setPipeline(gfx.pipeline("entity_outline_blit"));
        gfx.bindDefaults(pass);
        pass.setTexture("InSampler", *outline, {});
        pass.draw(3);
    }
    if (useLook && !late) look->finish(*frame);
    for (const auto& id : lastEffects) post.apply(id, color, depth);  // 서버의 화면 효과는 팩의 그림 위에
    device.mark("테두리, 손, 후처리");
}

}  // namespace mc
