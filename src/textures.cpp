#include "textures.h"
#include "log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <future>

namespace mc {

const LoadedTexture& Textures::get(const std::string& id) {
    if (const auto it = all.find(id); it != all.end()) return it->second;
    std::optional<Image> image;
    if (const auto png = resources.read(id)) image = Image::decode(png->data(), png->size());
    gpu::SamplerInfo sampler{false, false, true, true, 1, 0};
    if (image) {
        try {
            if (const auto meta = resources.readMeta(id)) {
                const Json json = Json::first(*meta);
                if (const Json* t = json.find("texture")) {
                    sampler.linearMin = sampler.linearMag = t->boolean("blur", false);
                    sampler.repeatU = sampler.repeatV = !t->boolean("clamp", false);
                }
            }
        } catch (const JsonError&) {  // 바닐라도 경고만 남기고 기본값을 쓴다
        }
    } else {
        image.emplace();
        image->width = image->height = 16;
        image->rgba.resize(16 * 16 * 4);
        for (int i = 0; i < 256; i++) {
            const bool black = (i % 16 < 8) == (i / 16 < 8);
            const std::uint8_t c[] = {std::uint8_t(black ? 0 : 248), 0, std::uint8_t(black ? 0 : 248), 255};
            std::copy(c, c + 4, &image->rgba[std::size_t(i) * 4]);
        }
    }
    return add(id, *image, sampler, false);
}

std::string Textures::paletted(const std::string& base, const std::string& palette) {
    const std::string id = "paletted:" + base + "|" + palette;
    if (all.count(id)) return id;
    auto load = [&](const std::string& name, const char* folder) -> std::optional<Image> {
        const auto [ns, path] = splitId(name);
        const auto png = resources.read(ns + ":textures/" + folder + path + ".png");
        return png ? Image::decode(png->data(), png->size()) : std::nullopt;
    };
    std::optional<Image> image = load(base, "");
    if (!image) return "minecraft:missingno";
    std::string from;
    const auto [ns, path] = splitId(base);
    try {
        if (const auto meta = resources.readMeta(ns + ":textures/" + path + ".png")) {
            const Json parsed = Json::first(*meta);  // section 이 이것을 가리킨다
            if (const Json* section = parsed.find("palette")) from = fullId(section->string("base_palette", ""));
        }
    } catch (const JsonError&) {
    }
    const std::optional<Image> key = from.empty() ? std::nullopt : load(from, "palettes/"), value = load(palette, "palettes/");
    std::unordered_map<std::uint32_t, std::array<std::uint8_t, 4>> map;  // PaletteMapping: 불투명하게 본 색 -> 새 색
    auto rgb = [](const std::uint8_t* c) { return std::uint32_t(c[0]) << 16 | std::uint32_t(c[1]) << 8 | c[2]; };
    if (key && value && key->rgba.size() == value->rgba.size())
        for (std::size_t i = 0; i < key->rgba.size(); i += 4)
            if (key->rgba[i + 3]) std::copy_n(&value->rgba[i], 4, map[rgb(&key->rgba[i])].begin());
    for (std::size_t i = 0; i < image->rgba.size(); i += 4) {
        std::uint8_t* c = &image->rgba[i];
        const auto it = c[3] ? map.find(rgb(c)) : map.end();
        if (it == map.end()) continue;
        std::copy_n(it->second.begin(), 3, c);
        c[3] = std::uint8_t(c[3] * it->second[3] / 255);
    }
    add(id, *image, {false, false, true, true, 1, 0});
    return id;
}

const LoadedTexture& Textures::add(const std::string& id, const Image& image, const gpu::SamplerInfo& sampler, bool dynamic) {
    auto t = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, image.width, image.height, 0);
    device.upload(*t, image.rgba.data(), image.width, image.height);
    t->sampler = sampler;
    return all[id] = {std::move(t), sampler, dynamic};
}

void Textures::lend(const std::string& id, gpu::TexturePtr texture) {
    if (!texture) return void(all.erase(id));
    LoadedTexture& t = all[id];
    if (t.texture != texture) t = {std::move(texture), {true, true, false, false}, true};
}

AtlasTexture::AtlasTexture(RenderContext& context, Atlas made) : atlas(std::move(made)), gfx(context) {
    gpu::Device& device = gfx.device;
    const int levels = atlas.mipLevel + 1;
    image = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, atlas.width, atlas.height, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, levels, 1, gpu::Keep::Normal);  // 움직이는 그림을 그려 넣지만 화면은 아니다
    image->sampler = {false, false, false, false, 1, 0};
    std::size_t sent = 0;
    for (int m = 0; m < levels; m++) {
        const int w = atlas.width >> m, h = atlas.height >> m, rows = std::max(16, (16 << 20) / (w * 4));
        for (int y = 0; y < h; y += rows) {  // 16 MB 씩 나눠 만들어 올린다. 통째로 하면 큰 팩은 그림의 두 배쯤 되는 메모리가 한꺼번에 든다
            const Image part = atlas.image(m, y, rows);
            device.upload(*image, part.rgba.data(), part.width, part.height, 0, y, m);
            if ((sent += part.rgba.size()) >= 64 << 20) device.waitIdle(), sent = 0;
        }
        mips.push_back(device.mipView(image, m));
    }
    std::vector<std::uint8_t> blocks;
    for (const Sprite& s : atlas.sprites()) {
        if (s.frames.empty()) continue;
        Animated a{&s, {}, {}};
        for (const int index : s.uniqueFrames()) {
            auto t = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, s.width, s.height, 0, levels, 1, gpu::Keep::Last);
            for (int m = 0; m < levels; m++) {
                const Image& all = s.mips[std::size_t(m)];
                const int w = s.width >> m, h = s.height >> m, x = (index % s.framesPerRow * s.width) >> m, y = (index / s.framesPerRow * s.height) >> m;
                std::vector<std::uint8_t> part(std::size_t(w * h * 4));
                for (int row = 0; row < h; row++) std::copy_n(&all.rgba[std::size_t((y + row) * all.width + x) * 4], w * 4, &part[std::size_t(row * w) * 4]);
                device.upload(*t, part.data(), w, h, 0, 0, m);
            }
            a.frames[index] = std::move(t);
        }
        for (int m = 0; m < levels; m++) {
            Mat4 projection;  // ortho2D(0, 폭, 0, 높이)
            projection.m[0] = 2.0f / float(atlas.width >> m), projection.m[5] = 2.0f / float(atlas.height >> m), projection.m[10] = -1, projection.m[12] = projection.m[13] = -1;
            Mat4 place;
            place.translate(float(s.x >> m), float(s.y >> m), 0).scale(float((s.width + atlas.padding * 2) >> m), float((s.height + atlas.padding * 2) >> m), 1);
            const Std140 u = Std140().mat4(projection).mat4(place).f(float(atlas.padding) / float(s.width)).f(float(atlas.padding) / float(s.height)).i(m);
            a.uniforms.push_back({VK_NULL_HANDLE, blocks.size(), u.data.size()});
            blocks.insert(blocks.end(), u.data.begin(), u.data.end());
            blocks.resize((blocks.size() + 255) & ~std::size_t(255));
        }
        animated.push_back(std::move(a));
    }
    if (animated.empty()) return;
    uniforms = device.createBuffer(blocks.size(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    device.upload(*uniforms, 0, blocks.data(), blocks.size());
    for (Animated& a : animated)
        for (gpu::Slice& s : a.uniforms) s.buffer = uniforms->handle;
}

Atlases::Atlases(RenderContext& context, const Resources& resources, int mipmapLevels, int anisotropyBit) {
    std::vector<std::future<std::unique_ptr<Atlas>>> made;
    AtlasLimits most = limits(context.device);
    for (const char* id : kAtlasIds) made.push_back(std::async(std::launch::async, [&, id] { return std::make_unique<Atlas>(resources, id, mipmapLevels, anisotropyBit, most); }));
    for (std::size_t i = 0; i < made.size(); i++) {
        auto atlas = made[i].get();
        for (AtlasLimits less = most;;) {
            const std::int64_t size = atlas->bytes();
            if (!atlas->squeezed.empty()) logWarn("The %s atlas does not fit into %d and was made smaller: %s", kAtlasIds[i], less.side, atlas->squeezed.c_str());
            try {
                logFile("Created: %dx%dx%d minecraft:textures/atlas/%s.png-atlas", atlas->width, atlas->height, atlas->mipLevel, i == 3 ? "chest" : kAtlasIds[i] + 10);
                all[kAtlasIds[i]] = std::make_unique<AtlasTexture>(context, std::move(*atlas));
                break;
            } catch (const gpu::OutOfMemory&) {  // 그래픽 메모리가 모자란다. 바닐라는 팩을 끄지만, 반 크기로 다시 짜 본다
                context.device.trim();
                less.bytes = less.room = size / 2;
                if (less.bytes < 4 << 20) throw;
                atlas = std::make_unique<Atlas>(resources, kAtlasIds[i], mipmapLevels, anisotropyBit, less);
            }
        }
    }
    context.device.trim();
    if (const auto m = context.device.memory(); m.budget) logFile("Graphics memory: using %lld of the %lld MB available to the game", static_cast<long long>(m.used >> 20), static_cast<long long>(m.budget >> 20));  // 느리다는 제보에서 넘쳤는지 가린다
}

AtlasLimits Atlases::limits(const gpu::Device& device) {  // DeviceLimits.maxTextureSizeForFormat(RGBA8_UNORM)
    AtlasLimits l;
    l.bytes = device.maxAllocation(), l.room = device.roomForTexture();
    l.widest = int(std::min(double(device.maxTextureSide()), std::sqrt(double(l.bytes) / 4)));
    char low[16];
    std::size_t n = 0;
    if (getenv_s(&n, low, "MC_MAX_ATLAS") == 0 && n > 1) l.widest = std::min(l.widest, std::atoi(low));  // 검사: 저사양 그래픽 카드 흉내
    for (l.side = 1; l.side * 2 <= l.widest;) l.side *= 2;
    return l;
}

const AtlasTexture* Atlases::find(std::string_view id) const {
    const auto it = all.find(id);
    return it == all.end() ? nullptr : it->second.get();
}

const AtlasTexture* Atlases::byTexture(std::string_view path) const {
    constexpr std::string_view kFolder = "minecraft:textures/atlas/", kEnd = ".png";
    if (path.substr(0, kFolder.size()) != kFolder || path.size() < kFolder.size() + kEnd.size()) return nullptr;
    const std::string_view name = path.substr(kFolder.size(), path.size() - kFolder.size() - kEnd.size());
    return find("minecraft:" + std::string(name == "chest" ? "chests" : name));  // 상자만 그림 이름이 다르다
}

void Atlases::tick() {
    for (auto& [id, a] : all) a->tick();
}

void Atlases::dropPixels() {
    for (auto& [id, a] : all) a->atlas.dropPixels();
}

void AtlasTexture::tick() {
    bool any = false;
    for (Animated& a : animated) {
        const auto& frames = a.sprite->frames;
        a.dirty = false;
        if (++a.subFrame >= frames[std::size_t(a.frame)].time) {
            const int before = frames[std::size_t(a.frame)].index;
            a.frame = (a.frame + 1) % int(frames.size());
            a.subFrame = 0;
            a.dirty = frames[std::size_t(a.frame)].index != before;
        }
        any = any || a.dirty || a.sprite->interpolate;
    }
    if (any) draw();
}

void AtlasTexture::draw() {
    const gpu::SamplerInfo nearest;
    const auto blit = gfx.pipeline("animate_sprite_blit"), interpolate = gfx.pipeline("animate_sprite_interpolate");
    for (std::size_t m = 0; m < mips.size(); m++) {
        gpu::RenderPass pass(gfx.device, {{mips[m].get(), {}}});
        bool bound = false;
        for (const Animated& a : animated) {
            if (!a.dirty && !a.sprite->interpolate) continue;
            const auto& frames = a.sprite->frames;
            const auto& now = frames[std::size_t(a.frame)];
            pass.setPipeline(a.sprite->interpolate ? interpolate : blit);
            if (!std::exchange(bound, true)) gfx.bindDefaults(pass);
            if (a.sprite->interpolate) {
                pass.setTexture("CurrentSprite", *a.frames.at(now.index), nearest);
                pass.setTexture("NextSprite", *a.frames.at(frames[std::size_t((a.frame + 1) % int(frames.size()))].index), nearest);
            } else {
                pass.setTexture("Sprite", *a.frames.at(now.index), nearest);
            }
            pass.setUniform("SpriteAnimationInfo", a.uniforms[m]);
            pass.draw(6, 1, int(float(a.subFrame) / float(now.time) * 1000.0f) << 3);
        }
    }
}

}  // namespace mc
