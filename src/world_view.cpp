#include "world_view.h"
#include "log.h"

#include "addons/addons.h"
#include "ambience.h"
#include "app_name.h"
#include "chat_screen.h"
#include "container_screen.h"
#include "entity_scene.h"
#include "item_tooltip.h"
#include "json.h"
#include "menu_screens.h"
#include "profile.h"
#include "random.h"
#include "view_clock.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

namespace mc {
namespace {

std::int64_t randomSeed() {
    std::int64_t v = 0;
    const Bytes b = randomBytes(8);
    std::memcpy(&v, b.data(), 8);
    return v;
}

SoundDevice soundDevice(const Shell& s, bool tape = false) {  // tape: 스피커로 나가지 않으니 대본 시험에서도 낸다
    std::string name;
    try { name = Json::parse(s.options.get("soundDevice")).string(); } catch (const std::exception&) {}
    return {s.silent && !tape ? std::filesystem::path() : std::filesystem::path("dev/natives/OpenAL.dll"), name, s.options.directionalAudio, 30, tape};
}
std::string chosenDevice(const Shell& s) { return s.options.get("soundDevice") + (s.options.directionalAudio ? "+" : ""); }  // 설정에서 바꾸면 달라진다

}  // namespace

WorldView::Scene::Scene(WorldView& v)
    : resources(v.shell.baked->resources), gfx(v.shell.baked->gfx), renderer(v.shell.baked, v.game, v.shell.options, "data"),
      sound(SoundBank(resources), soundDevice(v.shell)), sounds(v.game, sound), particles(randomSeed()),
      pictures(gfx, renderer.parts().drawer, renderer.parts().textures, &renderer.parts().entities, &v.maps, &renderer.parts().itemModels) {
    renderer.underlay = [this](const gpu::TexturePtr& color, const gpu::TexturePtr& depth) { pictures.drawBackground(backdrop, color, depth); };
    hook(v.ui.host);
    for (const std::string& p : renderer.problems) logWarn("%s", p.c_str());
    sound.onSubtitle = [&v](const SoundPlayback& p, const SoundPosition& pos) {
        if (!v.shell.options.showSubtitles || !p.sound.subtitle) return;
        v.hud.hud.onSound(Component::translatable(*p.sound.subtitle), pos, p.subtitleRange, p.loop, v.shell.millis());
        v.stale = true;
    };
    // 로비에서도 읽는다. 접속하는 도중에 온 팩의 입자가 깨졌으면 바닐라처럼 그때 그 팩만 빼야 한다. 월드에 들어가다 알면 접속이 끊긴다
    particles.reload(resources, renderer.parts().atlases.at("minecraft:particles").atlas);
    if (!v.game.environment) {  // 로비
        music = std::make_unique<Ambience>(v.game, sound, randomSeed());
        music->screenMusic = Ambience::Music{"minecraft:music.menu", 20, 600, true};  // Musics.MENU
        return;
    }
    self = renderer.play(v.play, &v.eyes, &v.maps);
    const Renderer::Parts a = renderer.parts();
    particles.clientSetting = &v.shell.options.particles;
    particles.bind(v.game.world, v.game.blocks, a.blockModels, a.itemModels, &a.atlases.at("minecraft:items").atlas);
    effects = std::make_unique<Effects>(v.game, particles, sound, &v.play, "data", randomSeed());
    effects->onRecord = [&v](const Nbt& title) {
        v.hud.hud.setOverlayMessage(Component::translatable("record.nowPlaying", {Component::fromNbt(title)}), true);
        v.stale = true;
    };
    effects->models(resources, a.drawer.models, a.drawer.callbacks, v.shell.options.biomeBlendRadius);
    effects->textures = {&a.atlases.at("minecraft:particles").texture(), &a.atlases.at("minecraft:blocks").texture(), &a.atlases.at("minecraft:items").texture()};
    effects->weatherRadius = v.shell.options.weatherRadius;
    renderer.extra = [e = effects.get(), &v, &drawer = a.drawer, &font = a.font, &scene = a.entities](Features& out, const Camera& camera, float partial) {
        e->shadows(scene.looks());
        e->submit(out, camera, partial);
        if (v.debug.hasMarkers() && !v.filming) v.debug.drawMarkers(out, camera, drawer, font, v.shell.millis());
    };
}

void WorldView::Scene::wake(WorldView& v) {
    hook(v.ui.host);
    self = renderer.play(v.play, &v.eyes, &v.maps);
    renderer.transient.clear();
    effects->restart();
}

void WorldView::Scene::hook(ScreenHost& ui) {
    auto& hooks = containers::hooks(ui);
    hooks.picture = [this](ScreenHost& host, GuiGraphics& g, const std::string& kind, GuiRect box, float scale, float x, float y, float partial) { pictures.picture(host, g, kind, box, scale, x, y, partial); };
    hooks.bannerSprite = [this](const std::string& id) { return pictures.bannerSprite(id); };
}

WorldView::Peek::Peek(WorldView& v) : options(v.shell.options), renderer(v.pack(), v.game, options, "data", true), registries(v.game.registryEpoch) {
    options.improvedTransparency = false, options.chunkSectionFadeInTime = 0;
    renderer.play(v.play, &v.eyes, &v.maps);
}

WorldView::WorldView(Shell& s) : shell(s), game("data", s.jar), play(game, "data"), hud(game, s.options), ui(s.window, game, play, s.options), toasts(ui.host), debug((s.home / "debug-profile.json").u8string()) {
    ui.debugKey = [this](const KeyPress& key, bool down) { return debugKey(key, down); };
    ui.applyPacks = [this](const auto& extra) {
        load(extra);
        // 필수 파이프라인만 팩 전체를 실패시킨다. 선택 셰이더는 바닐라도 건너뛴다.
        if (!extra.empty() && !scene->gfx.problems.empty()) {
#if MC >= 260400
            for (const auto& info : gpu::PipelineInfo::all()) if (info.required(shell.options.improvedFog, shell.options.improvedTransparency)) {
#else
            for (const auto& info : gpu::PipelineInfo::all()) if (info.kind == "required") {
#endif
                const auto& error = scene->gfx.pipeline(info.name)->error;
                if (!error.empty()) throw std::runtime_error(error);
            }
        }
        if (!overlay) ui.refresh();
    };
    debug.saveOptions = [this] { if (shell.save) shell.save(); };
    hud.play = &play, hud.debugOpen = [this] { return debug.overlay(); };
    game.sight.timing = Sight::Timing(s.millis());
    hud.hud.popBubble = [this](int empty) { if (scene && scene->effects) scene->effects->popBubble(empty); };
    hud.head = [this](GuiGraphics& g, const HudInput::Player& p, int x, int y, int size, std::uint32_t color) {  // PlayerFaceExtractor
        const std::string skin = skinOf(p.uuid);
        const float top = p.flip ? 0.25f : 0.125f, low = p.flip ? 0.125f : 0.25f;
        g.blit(skin, x, y, x + size, y + size, 0.125f, 0.25f, top, low, color);
        if (p.hat) g.blit(skin, x, y, x + size, y + size, 0.625f, 0.75f, top, low, color);
    };
    game.eyes = [this](float partial) { return eyes.setup(game, partial); };
    ui.host.millis = s.millis;
    play.inventory.feedback = [this](Inventory::Feedback action) {
        if (scene && scene->effects) scene->effects->inventorySound(action);
    };
    ui.host.subtitles = [this](GuiGraphics& g) {
        if (const auto* in = std::exchange(deferredSubtitles, nullptr)) hud.hud.draw(g, *in, Hud::Subtitles);
    };
    ui.host.soundSetting = [this](std::string_view key) {
        if (!scene) return;
        if (key == "directionalAudio" || key == "soundDevice") {
            scene->sound.restart(soundDevice(shell));
            scene->confirmAudio = true;
        } else if (key == "musicFrequency") {
            const auto value = shell.options.get("musicFrequency");
            auto& music = scene->effects ? scene->effects->ambience() : *scene->music;
            music.setFrequency(value == "\"CONSTANT\"" ? Ambience::Frequency::Constant :
                               value == "\"FREQUENT\"" ? Ambience::Frequency::Frequent : Ambience::Frequency::Default);
        } else if (key == "musicToast") toasts.musicOptionsChanged();
    };
    ui.host.sound = [this](const std::string& id, float volume, float pitch) {  // SimpleSoundInstance.forUI
        if (!scene) return;
        SoundRequest r;
        r.id = fullId(id), r.source = SoundSource::UI, r.volume = volume, r.pitch = pitch, r.relative = true, r.attenuation = Attenuation::NONE, r.seed = randomSeed();
        scene->sound.play(std::move(r));
    };
}

std::string WorldView::skinOf(const Uuid& id) {
    if (!scene) return "minecraft:textures/entity/player/wide/steve.png";
    const auto it = game.players.find(id);
    return scene->renderer.parts().drawer.skins.get(it == game.players.end() ? Nbt() : it->second.profile, id, true).bodyId;
}

WorldView::~WorldView() {
    ui.fallback = nullptr;  // 물러나는 애드온이 제 화면을 닫아도, 사라지는 로비에 타이틀을 새로 열지 않는다
    hud.hud.guests.clear();
    forgetItemTooltips(game.registries);
    if (scene || asleep || peeking) shell.device.waitIdle();
    asleep.reset();  // kept 보다 먼저
}

void WorldView::load(const std::vector<std::shared_ptr<Pack>>& extra, bool mine) {
    for (int attempt = 0;; ++attempt) {
        try {
            build(extra);
        } catch (const std::exception& e) {
            if ((!extra.empty() && !mine) || attempt == 2 || !shell.dropPacks || !shell.dropPacks()) throw;
            logWarn("Caught error loading resourcepacks, trying again with fewer: %s", e.what());
            continue;
        }
        if (attempt) toasts.packLoadFailure();
        return;
    }
}

void WorldView::build(const std::vector<std::shared_ptr<Pack>>& extra) {
    std::vector<std::shared_ptr<Pack>> all = shell.packs;
    all.insert(all.end(), extra.begin(), extra.end());
    shell.device.waitIdle();
    waiting = {};  // 설정 전환이 예약된 갱신보다 먼저 끝나면 새 장면을 그대로 쓴다
    hud.hit = nullptr, hud.outliner = nullptr, hud.portalSprite = nullptr;
    hud.setLanguage(nullptr);
    scene.reset();
    const auto start = shell.millis();
    quiet.reset(), peeking.reset();
    if (kept) shell.baked = std::exchange(kept, nullptr);  // 뒤로 가기 전에 읽은 것
    const bool same = shell.baked && shell.baked->fits(all, shell.options);
    if (!same || slept.registries != game.registryEpoch || slept.epoch != game.epoch || slept.options != sleepOptions()) asleep.reset();
    if (!same) {
        std::string names = "vanilla";
        for (const std::string& id : shell.options.resourcePacks) if (id != "vanilla") names += ", " + id;
        for (std::size_t i = 1; i <= extra.size(); i++) names += ", server/" + std::to_string(i);
        logFile("Reloading ResourceManager: %s", names.c_str());
    }
    if (!same) ui.host.language = nullptr, shell.baked.reset(), shell.baked = std::make_shared<Baked>(shell.device, shell.compiler, std::move(all), shell.options, "data", "dev/natives");
    if (asleep) scene = std::move(asleep), scene->wake(*this);
    else scene = std::make_unique<Scene>(*this);
    if (!same) logInfo("Resource packs loaded in %lld ms", static_cast<long long>(shell.millis() - start));
    const Renderer::Parts a = scene->renderer.parts();
    shell.options.keys.install(a.language);
    hud.setLanguage(&a.language);
    ui.host.resources = &scene->resources, ui.host.font = &a.font, ui.host.language = &a.language;
    keptFont.reset();
    toasts.resourcesChanged(), debug.resourcesChanged();
    LoadingOverlay::registerLogo(a.textures, *shell.jar);
    hud.hud.loadWaypoints(scene->resources);
    ui.host.spare = nullptr;
    auto watch = [this](bool world) {
        if (world && !scene->renderer.shapes) scene->renderer.shapes = [this](Gizmos& shapes, ModelDrawer& drawer, float partial) {
            for (const auto& guest : hud.hud.guests) guest->world(shapes, drawer, partial);
        };
        if (!world && !ui.host.spare) ui.host.spare = [this](int key, bool down) {
            for (const auto& guest : hud.hud.guests) guest->spare(key, down);
        };
    };
    auto texture = [this](const std::string& id, const Image& image) {
        if (!scene) return;  // 팩을 읽다가 실패한 사이에 물러나는 애드온이 올리려 한다
        Textures& textures = scene->renderer.parts().textures;
        const auto had = textures.loaded().find(id);
        if (had != textures.loaded().end() && had->second.texture->width == image.width && had->second.texture->height == image.height)
            shell.device.upload(*had->second.texture, image.rgba.data(), image.width, image.height);
        else textures.add(id, image, {true, true, false, false});
    };
    auto folder = [](const std::filesystem::path& path) {
        const auto at = path / "";  // 끝의 빗금이 없으면 윈도우가 옆에 있는 같은 이름의 .exe 를 켜기도 한다
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", at.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    };
    hud.hud.guests = addons::chat({ui.host, shell.window.handle(), shell.home, texture, &hud, [](const std::string& id, std::string ogg) { SoundEngine::offer(id, std::move(ogg)); }, [this] { return scene ? &scene->sound : nullptr; }, &a.blockModels, &a.tints, watch, folder, &toasts});
    for (const BlockType& b : game.blocks.types) if (b.name == "minecraft:nether_portal") hud.portalSprite = a.blockModels.particle(b.defaultState);
    itemTooltipContext(game.registries).mapInfo = [this](int id) { return maps.info(id); };
    if (playing) playing = 0, toasts.nowPlaying({});
    ui.host.soundSetting("musicFrequency");
    volumes();
    stale = true;
}

std::string WorldView::sleepOptions() const {  // 장면을 지을 때나 바꿀 때에만 보는 설정 (client.cpp 의 display.follow). 하나라도 달라졌으면 새로 짓는다
    std::string all = chosenDevice(shell);
    for (const char* name : {"ao", "biomeBlendRadius", "cutoutLeaves"}) all += "\n" + shell.options.get(name);
    return all;
}
bool WorldView::roomy(double share) const {
    const auto m = shell.device.memory();
    return m.budget > 0 && double(m.used) < double(m.budget) * share;
}
void WorldView::forget() {
    if (asleep) shell.device.waitIdle(), asleep.reset();
}
void WorldView::doze(WorldView*& last) {
    if (!asleep) return;
    const std::int64_t now = shell.millis();
    if (now - slept.since > kSleep || (now - slept.looked > 500 && (slept.looked = now, !roomy(.75)))) return forget();
    if (last && last->slept.since > slept.since) return forget();
    if (last) last->forget();
    last = this;
}

void WorldView::rest(std::shared_ptr<Baked> words) {
    forget();  // 이미 뒤에 있는데 다른 서버로 넘어갔다
    kept = std::move(words), keptFont = std::make_unique<Font>(kept->fonts);
    waiting = {}, overlay.reset(), ui.overlay = false;
    hud.hud.guests.clear(), ui.host.spare = nullptr;
    hud.hit = nullptr, hud.outliner = nullptr, hud.portalSprite = nullptr, hud.setLanguage(&kept->language);
    ui.host.resources = &kept->resources, ui.host.font = keptFont.get(), ui.host.language = &kept->language;
    auto& hooks = containers::hooks(ui.host);
    hooks.picture = nullptr, hooks.bannerSprite = nullptr;
    if (scene && scene->self && !reel && roomy(.5)) {
        scene->sound.stop();
        slept = {game.registryEpoch, game.epoch, shell.millis(), 0, sleepOptions()};
        asleep = std::move(scene);
    }
    if (scene) shell.device.waitIdle(), scene.reset();
    hum(loudness);
}

void WorldView::hum(double volume) {
    loudness = volume;
    if (!kept || volume <= 0 || !game.environment) return quiet.reset();
    if (!quiet) quiet = std::make_unique<Quiet>(kept->resources, chosenDevice(shell), soundDevice(shell), game);
    volumes();
}

void WorldView::peek(int width, int height, int distance, double seconds, bool withHud) {
    if (peeking && peeking->registries != game.registryEpoch) unpeek();  // 그사이 다른 서버로 넘어갔다
    forget();  // 세계의 바뀐 구역을 이쪽이 가져간다
    if (!peeking) peeking = std::make_unique<Peek>(*this);
    Peek& p = *peeking;
    if (!p.color || p.color->width != width || p.color->height != height) {
        const auto made = [&](VkFormat format, VkImageUsageFlags usage) { return shell.device.createTexture(format, width, height, usage); };
        p.color = made(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT), p.depth = made(VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        p.picture = shell.device.mipView(made(VK_FORMAT_R8G8B8A8_UNORM, 0), 0, true);
    }
    p.options.renderDistance = std::min(distance, shell.options.renderDistance), p.options.fov = shell.options.fov, p.options.gamma = shell.options.gamma;
    for (int n = std::min(std::exchange(p.ticks, 0), 20); n > 0; n--) {
        const std::int64_t now = shell.millis();  // 앞과 같은 팩이면 움직이는 그림은 앞에서 넘긴다
        p.renderer.tick(pack() != shell.baked && now - pack()->animated >= 45 && (pack()->animated = now));
    }
    struct Offline {  // 앞에 있는 세션과 함께 쓰는 것이다
        bool& now;
        const bool was;
        ~Offline() { now = was; }
    } const offline{p.renderer.parts().drawer.skins.offline, std::exchange(p.renderer.parts().drawer.skins.offline, reel != nullptr)};
    const auto time = frameTime();
    p.renderer.render(game.world, p.color, p.depth, time, seconds);
    p.ready = p.ready || !p.renderer.busy();
    if (p.ready) shell.device.blit(*p.color, *p.picture, true);
    if (!withHud || !p.ready || hud.hidden) return;
    struct Plain {  // 애드온이 바꾼 것은 뺀다. 그 애드온은 앞의 세션에 있다
        std::unique_ptr<HudParts>& parts;
        std::unique_ptr<HudParts> kept = std::move(parts);
        ~Plain() { parts = std::move(kept); }
    } const plain{hud.hud.custom};
    p.options.guiScale = shell.options.guiScale, p.options.forceUnicodeFont = shell.options.forceUnicodeFont, p.options.screenScale = 0;
    hud.inGameScreen = hud.effectsOnScreen = false;  // 화면은 띄우지 않는다. 앞으로 오면 render 가 다시 정한다
    const HudInput& in = hud.input(time.world, shell.millis(), time.realtime, false, &p.renderer.seen.camera, p.renderer.seen.fov);
    p.renderer.renderGui(p.color, p.depth, [&](GuiGraphics& g) { hud.hud.draw(g, in, Hud::All & ~unsigned(Hud::Camera | Hud::Crosshair | Hud::Sleep | Hud::Tab)); });
}

void WorldView::unpeek() {
    if (peeking) shell.device.waitIdle(), peeking.reset();
}

void WorldView::reload(std::vector<std::shared_ptr<Pack>> extra) {
    whenCovered([this, extra = std::move(extra)] { load(extra, true); });
}

void WorldView::whenCovered(std::function<void()> action) {
    waiting = std::move(action);
    if (overlay || !scene) return;
    if (addons::Controls::packScreen) overlay.emplace(true), ui.overlay = true;
    else waiting = [this, action = std::move(waiting)] { action(), scene ? ui.refresh() : void(); };  // 덮을 때는 로딩 화면이 시킨다
}

void WorldView::volumes() {
    if (!scene && !quiet) return;
    for (int i = 0; i <= int(SoundSource::UI); i++) {
        const float v = shell.silent && !(scene && scene->sound.taping()) ? 0.0f : float(shell.options.soundVolumes[std::size_t(i)]);
        if (scene) scene->sound.setVolume(SoundSource(i), v);
        else quiet->sound.setVolume(SoundSource(i), i ? v : v * float(loudness));  // 첫째가 전체 음량이다
    }
    if (scene && !shell.silent) toasts.musicOptionsChanged();
}

void WorldView::tick(int halves) {
    if (!game.environment && halves & OfScreens) for (const auto& guest : hud.hud.guests) guest->idle();
    if (scene && game.environment && halves & OfScene) {
        PROFILE("그림 틱");
        scene->renderer.tick(!std::exchange(texturesMoved, true));  // 한 프레임에 여러 틱이 밀려도 움직이는 그림은 한 번만 (Minecraft.runTick)
    }
    hud.look(eyes.firstPerson(game));  // 다시 보기가 멈춰 있어도 카메라는 바뀐다
    if (halves & OfHud) {
        PROFILE("HUD 틱");
        hud.tick();
    }
    if (scene && halves & OfScene) {
        PROFILE("입자와 소리 틱");
        if (scene->sound.deviceChanged()) scene->sound.restart(soundDevice(shell)), volumes();
        if (scene->confirmAudio && scene->sound.ready()) {
            scene->confirmAudio = false;
            ui.host.sound("minecraft:ui.button.click", .25f, 1);
        }
        auto& music = scene->effects ? scene->effects->ambience() : *scene->music;
        music.loading = menus::isLoading(ui.now());
        if (scene->effects) {
            scene->effects->weatherRadius = shell.options.weatherRadius, scene->effects->blend(shell.options.biomeBlendRadius);
            scene->effects->tick();
        }
        else scene->music->tick(), scene->sound.tick();
        if (music.currentHandle() != playing) {
            playing = music.currentHandle();
            const auto& volume = shell.options.soundVolumes;
            toasts.nowPlaying(music.currentFile(), !shell.silent && float(volume[0]) * float(volume[1]) > 0);
        }
    }
    if (!quiet && loudness > 0 && kept) hum(loudness);  // 뒤에 있는 동안 월드에 들어갔다
    if (peeking && halves & OfScene) peeking->ticks++;
    if (quiet) {
        if (auto chosen = chosenDevice(shell); quiet->sound.deviceChanged() || quiet->device != chosen) quiet->device = std::move(chosen), quiet->sound.restart(soundDevice(shell));
        volumes();
        if (game.cameraEntity()) quiet->sounds.listen(game.camera(1));
        quiet->sound.tick();
    }
    if (halves & OfScreens) {
        ui.tick();
        debug.tick(ui.host), apply(debugKeys.tick(ui.host));
        if (recording || dumping.valid()) debugTick();
    }
    if (const Entity* e = halves & OfScene ? game.cameraEntity() : nullptr) {  // Entity.computeSpeed: 틱을 시작할 때의 자리를 지난 틱의 것과 견준다
        const Double3 from = known.id == e->id ? known.at : e->old, by{e->old[0] - from[0], e->old[1] - from[1], e->old[2] - from[2]};
        known = {e->id, e->old, std::sqrt(by[0] * by[0] + by[1] * by[1] + by[2] * by[2])};
    }
    stale = true;
}

Sight::Timing::Result WorldView::frameTime() {
    Sight::Timing::Result t = timing().frame(shell.millis());
    if (!reel) return t;
    if (const auto lens = addons::Controls::lens; lens && !kept) {  // 놓아 둔 카메라는 세계가 멈추거나 느려도 제 틱 사이를 잇는다
        game.tweaks.place = lens(ViewClock::now()).view.place;
        if (auto& place = game.tweaks.place) place->from = place->to = place->pose(t.player);
    }
    const float still = game.running() ? reel->partial : 1;
    return {reel->partial, still, still, std::exchange(reel->passed, 0.f), t.realtime, still};
}

void WorldView::above(GuiGraphics& g, float ticks) {  // Gui.extractRenderState
    const std::int64_t now = shell.millis();
    if (overlay && overlay->visible(now)) {
        overlay->draw(g, now, waiting ? 0.3f : 1.0f, shell.options.get("darkMojangStudiosBackground") == "true", [&](GuiGraphics& to, LoadingOverlay::Below what) {
            if (what != LoadingOverlay::Below::Subtitles) ui.draw(to, ticks, MC < 260400 || what != LoadingOverlay::Below::ScreenAtOrigin);
            ui.host.subtitles(to);
        }, ticks);
    } else {
        ui.draw(g, ticks);
    }
    if (shell.over) shell.over(g, *this);
    if (!hud.hidden) toasts.draw(g, ui.now() && ui.now()->pauseMenu());
    if (debug.visible() && (!hud.hidden || ui.now()) && !dynamic_cast<const DebugOptionsScreen*>(ui.now())) debug.draw(g, looked);
    if (deferredSubtitles) ui.host.subtitles(g);
    shell.window.cursor(ui.now() && shell.options.get("allowCursorChanges") != "false" ? g.cursor : 0);
}

void WorldView::tape(bool on) {
    if (!scene || scene->sound.taping() == on) return;
    scene->sound.restart(soundDevice(shell, on)), volumes();
}

void WorldView::film(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Sight::Timing::Result& time, double seconds, bool withHud) {
    struct Shooting {  // 그리다 실패해도 화면은 제대로 돌아온다
        WorldView& v;
        const bool was;
        ~Shooting() {
            v.filming = false, v.stale = true, v.hud.hidden = was;
            if (v.scene) v.scene->renderer.steady = false;
        }
    } const shooting{*this, std::exchange(hud.hidden, !withHud)};
    filming = stale = scene->renderer.steady = true;
    render(color, depth, time, seconds);
}

void WorldView::monitor(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const gpu::TexturePtr& picture) {
    static constexpr const char* kName = "equilient:film";
    fit(color);
    if (!scene) return;
    if (debug.visible()) inspect(reel ? reel->partial : 1);
    scene->renderer.parts().textures.lend(kName, picture);
    scene->renderer.blank(color, depth);
    scene->renderer.renderGui(color, depth, [&](GuiGraphics& g) {
        const float k = std::min(float(g.width()) / float(picture->width), float(g.height()) / float(picture->height));
        const int w = int(float(picture->width) * k), h = int(float(picture->height) * k), x = (g.width() - w) / 2, y = (g.height() - h) / 2;
        g.blit(kName, x, y, x + w, y + h, 0, 1, 0, 1, 0xffffffff);
        above(g, timing().frame(shell.millis()).realtime);
    });
    scene->renderer.parts().textures.lend(kName, nullptr);
    stale = true;
}

int WorldView::fit(const gpu::TexturePtr& color) {  // 화면을 창의 크기에 맞춘다
    shell.options.screenScale = ui.now() ? ui.now()->scale(color->width, color->height) : 0;
    const int scale = Renderer::guiScale(color->width, color->height, shell.options);
    ui.layout((color->width + scale - 1) / scale, (color->height + scale - 1) / scale);
    return scale;
}

void WorldView::render(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Sight::Timing::Result& time, double seconds) {
    debug.beginFrame(seconds);
    texturesMoved = false;
    if (filming) shell.options.screenScale = 0;
    const int scale = filming ? Renderer::guiScale(color->width, color->height, shell.options) : fit(color);
    const auto on = [&] { return filming ? nullptr : ui.now(); };  // 그리는 도중에도 바뀐다
    const bool f3 = debug.visible() && !filming;
    if (!scene) return shell.device.clear(*color, 0, 0, 0, 1);
    const std::int64_t millis = shell.millis();
    if (frames++; millis - counted >= 1000) {
        fps = frames, frames = 0, counted = millis;
        sentRate = mth::lerp(0.75f, float(std::exchange(sent, 0)), sentRate), receivedRate = mth::lerp(0.75f, float(std::exchange(received, 0)), receivedRate);
    }
    // 새 팩은 로고가 화면을 다 덮은 다음에 읽는다
    if (overlay && overlay->tick(millis, !waiting)) ui.refresh();
    if (waiting && (!overlay || overlay->covers(millis))) {
        std::exchange(waiting, nullptr)();
        if (!scene) return shell.device.clear(*color, 0, 0, 0, 1);
    }
    if (overlay && !overlay->visible(millis)) overlay.reset(), ui.overlay = false;
    toasts.update(millis);
    const bool paused = on() && on()->pauseMenu();
    if (paused) toasts.tickPause(millis);
    const bool busy = overlay || (!hud.hidden && (toasts.visible(paused) || toasts.revision() != toastsShown)) || f3;
    toastsShown = toasts.revision();
    if (f3) inspect(time.world);
    const float ticks = time.realtime;
    scene->renderer.parts().drawer.skins.offline = reel != nullptr;
    if (!game.environment || (reel && reel->veiled)) {
        scene->renderer.blank(color, depth);
        scene->renderer.renderGui(color, depth, [&](GuiGraphics& g) { above(g, ticks); });
        return;
    }
    if (reel) reel->seen = true;
    scene->self->hidden = hud.hidden;
    const bool empty = game.tweaks.hidden[ViewTweaks::Level];  // 애드온이 세계를 감췄다 (camera.show)
    const bool axes = !empty && !filming && debug.enabled(DebugScreen::Id::Crosshair) && !(hud.hud.custom && hud.hud.custom->taken(HudParts::Crosshair));  // 애드온이 조준점을 맡았으면 F3 의 축도 그 뜻을 따른다
    scene->self->crosshair(axes && !hud.hidden && eyes.firstPerson(game) ? scale : 0);
    scene->renderer.debug = f3 ? &debug : nullptr;
    scene->renderer.hitboxes = !filming && debug.enabled(DebugScreen::Id::EntityHitboxes), scene->renderer.chunkBorders = !filming && debug.enabled(DebugScreen::Id::ChunkBorders);
    const HitResult previous = scene->renderer.hit;
    std::string notice;
    scene->renderer.updateLook(color->width, color->height, notice);
    if (!notice.empty()) hud.hud.addChat(Component::literal(notice));
    if (empty) scene->renderer.absent(color, depth, time);  // 창을 내려 둔 동안처럼 지형도 만들지 않는다
    else scene->renderer.render(game.world, color, depth, time, seconds);
    if (debug.enabled(DebugScreen::Id::PostEffects)) looked.postEffects = scene->renderer.appliedEffects();
    const HitResult& aim = scene->renderer.hit;
    hud.hit = &aim, hud.outliner = &scene->renderer.blockOutline();
    if (previous.type != aim.type || previous.entity != aim.entity ||
        (game.spectator() && aim.type == HitResult::Block && World::packed(previous.pos) != World::packed(aim.pos))) stale = true;
    if (!stale && aim.type == HitResult::Entity && previous.location != aim.location) {
        const auto& item = play.activeItem();
        if (item.component("minecraft:attack_range") &&
            withinAttackReach(game, item, previous.location) != withinAttackReach(game, item, aim.location)) stale = true;
    }
    scene->sounds.listen(game.camera(time.camera));
    const KeyBinds& keys = shell.options.keys;
    static const int kList = keys.find("key.playerlist");
    const bool tab = keys.isDown(kList);
    if (scene->renderer.parts().itemModels.inputChanged()) stale = true;
    if (!hud.hud.guests.empty()) {
        const auto [w, h] = filming ? std::pair(color->width, color->height) : shell.window.size();
        const bool seen = (!on() || dynamic_cast<ChatScreen*>(on())) && (filming || !shell.window.resting()) && !hud.hidden;
        for (const auto& guest : hud.hud.guests) if (guest->frame(Renderer::guiScale(w, h, shell.options), seen)) stale = true;
    }
    if (!on() && !busy && !stale && last.tab == tab && last.hidden == hud.hidden && shell.millis() < last.until) {
        scene->renderer.renderGui(color, depth, {});
        return;
    }
    stale = false;
    last = {tab, hud.hidden, 0};
    hud.inGameScreen = on() && on()->inGameUi();
    hud.effectsOnScreen = on() && on()->showsActiveEffects();
    const HudInput& in = hud.input(time.world, shell.millis(), ticks, tab, &scene->renderer.seen.camera, scene->renderer.seen.fov);
    auto* chatting = dynamic_cast<ChatScreen*>(on());  // 채팅창은 지난 말을 스스로 그린다
    if (chatting) chatting->chat.queued = in.chat.queued;
    const bool live = scene->renderer.renderGui(color, depth, [&](GuiGraphics& g) {
        if (!menus::isLoading(on())) {
            unsigned parts = Hud::All;
            if (axes) parts &= ~unsigned(Hud::Crosshair);
            if (chatting) parts &= ~unsigned(Hud::Chat);
            // 게임 안에서는 화면 배경을 그린 직후, 화면이 없으면 F3 위에 자막을 낸다.
            if (in.showSubtitles && !filming && (!on() || in.inGameScreen)) {
                deferredSubtitles = &in;
                parts &= ~unsigned(Hud::Subtitles);
            }
            hud.hud.draw(g, in, parts);
        }
        if (!filming) above(g, ticks);
    });
    if (!live && !busy && !on()) last.until = in.until;
}

}  // namespace mc
