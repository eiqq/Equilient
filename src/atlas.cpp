#include "atlas.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <climits>
#include <exception>
#include <memory>
#include <mutex>
#include <regex>
#include <thread>
#include <unordered_map>

namespace mc {

namespace codec {

std::string id(std::string_view s) {
    const auto [ns, path] = splitId(s);
    if (ns == ".." || !validNamespace(ns) || !validPath(path)) throw JsonError("이름에 쓸 수 없는 글자: " + std::string(s));
    return ns + ":" + path;
}

int i32(const Json& j) { return static_cast<int>(static_cast<std::int64_t>(j.number())); }

int atLeast(const Json& j, int min) {
    const int v = i32(j);
    if (v < min) throw JsonError("너무 작은 수: " + std::to_string(v));
    return v;
}

const Json* find(const Json& object, std::string_view key) {
    object.fields();  // 객체가 아니면 여기서 오류
    const Json* j = object.find(key);
    return j && !j->is(Json::Type::Null) ? j : nullptr;
}

const Json& at(const Json& object, std::string_view key) {
    if (const Json* j = find(object, key)) return *j;
    throw JsonError("JSON 에 \"" + std::string(key) + "\" 가 없음");
}

}  // namespace codec

void parallelFor(std::size_t count, const std::function<void(std::size_t)>& body) {
    std::atomic<std::size_t> next{0};
    std::exception_ptr error;
    std::mutex errorLock;
    const auto work = [&] {
        for (std::size_t i; (i = next++) < count;) {
            try {
                body(i);
            } catch (...) {
                std::lock_guard lock(errorLock);
                if (!error) error = std::current_exception();
            }
        }
    };
    std::vector<std::thread> threads;
    for (std::size_t n = std::min<std::size_t>({count, loadThreads, std::max(1u, std::thread::hardware_concurrency() / 2)}); n-- > 1;) threads.emplace_back(work);
    work();
    for (std::thread& t : threads) t.join();
    if (error) std::rethrow_exception(error);
}

namespace {

constexpr const char* kMissing = "minecraft:missingno";

std::uint8_t* pixel(Image& im, int x, int y) { return &im.rgba[(std::size_t(y) * std::size_t(im.width) + std::size_t(x)) * 4]; }
const std::uint8_t* pixel(const Image& im, int x, int y) { return &im.rgba[(std::size_t(y) * std::size_t(im.width) + std::size_t(x)) * 4]; }

Image blank(int width, int height) { return {width, height, std::vector<std::uint8_t>(std::size_t(width) * std::size_t(height) * 4)}; }

Transparency transparencyOf(const Image& im, int x0, int y0, int x1, int y1) {
    if (x0 < 0 || y0 < 0 || x1 > im.width || y1 > im.height) throw std::runtime_error("그림 밖의 uv");  // 바닐라도 이 모델을 버린다
    Transparency t;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            const int a = pixel(im, x, y)[3];
            if (a == 0) t.transparent = true;
            else if (a != 255) t.translucent = true;
        }
    return t;
}

// ---- 밉 만들기 (MipmapGenerator, TextureUtil, ARGB) ----

enum class Strategy { Auto, Mean, Cutout, StrictCutout, DarkCutout };

struct SrgbTables {
    std::array<int, 256> linear{};
    std::array<std::uint8_t, 1024> srgb{};
    SrgbTables() {
        for (int i = 0; i < 256; i++) {
            const float x = float(i) / 255.0f;
            const float y = x >= 0.04045f ? float(std::pow((x + 0.055) / 1.055, 2.4)) : x / 12.92f;
            linear[std::size_t(i)] = int(std::floor(double(y * 1023.0f) + 0.5));
        }
        for (int i = 0; i < 1024; i++) {
            const float x = float(i) / 1023.0f;
            const float y = x >= 0.0031308f ? float(1.055 * std::pow(double(x), 0.4166666666666667) - 0.055) : 12.92f * x;
            srgb[std::size_t(i)] = std::uint8_t(int(std::floor(double(y * 255.0f) + 0.5)));
        }
    }
};
const SrgbTables kSrgb;

float alphaTestCoverage(const Image& im, float ref, float scale) {
    const int w = im.width, h = im.height;
    std::array<float, 256> scaled;
    for (int i = 0; i < 256; i++) scaled[std::size_t(i)] = std::clamp(float(i) / 255.0f * scale, 0.0f, 1.0f);
    float coverage = 0;
    for (int y = 0; y < h - 1; y++) {
        const std::uint8_t *top = pixel(im, 0, y), *bottom = pixel(im, 0, y + 1);
        for (int x = 0; x < w - 1; x++) {
            const float a00 = scaled[top[x * 4 + 3]], a10 = scaled[top[x * 4 + 7]], a01 = scaled[bottom[x * 4 + 3]], a11 = scaled[bottom[x * 4 + 7]];
            if (a00 == a10 && a00 == a01 && a00 == a11 && (a00 == 0 || a00 == 1)) {  // 대부분은 여기서 끝난다. 결과는 아래와 같다
                if (a00 > ref) coverage += 1.0f;
                continue;
            }
            float hits = 0;
            for (int sy = 0; sy < 4; sy++) {
                const float fy = (float(sy) + 0.5f) / 4.0f;
                for (int sx = 0; sx < 4; sx++) {
                    const float fx = (float(sx) + 0.5f) / 4.0f;
                    if (a00 * (1.0f - fx) * (1.0f - fy) + a10 * fx * (1.0f - fy) + a01 * (1.0f - fx) * fy + a11 * fx * fy > ref) hits++;
                }
            }
            coverage += hits / 16.0f;
        }
    }
    return coverage / float((w - 1) * (h - 1));  // 한 줄짜리 그림이면 NaN 이고, 바닐라도 그렇다
}

void scaleAlphaToCoverage(Image& im, float desired, float ref, float bias) {
    float low = 0, high = 4, scale = 1, best = 1, bestError = 3.4028235e38f;
    for (int i = 0; i < 5; i++) {
        const float current = alphaTestCoverage(im, ref, scale), error = std::fabs(current - desired);
        if (error < bestError) bestError = error, best = scale;
        if (current < desired) low = scale;
        else if (current > desired) high = scale;
        else break;
        scale = (low + high) * 0.5f;
    }
    for (std::size_t i = 3; i < im.rgba.size(); i += 4) {
        const float a = std::clamp(float(im.rgba[i]) / 255.0f * best + bias + 0.025f, 0.0f, 1.0f);
        im.rgba[i] = std::uint8_t(int(std::floor(a * 255.0f)));
    }
}

// 투명한 픽셀에 가장 가까운 불투명 색을 채운다. 거리가 같으면 먼저 줄 선 쪽이 이기므로 세로로 훑는 순서까지 맞춘다
void solidify(Image& im) {
    const int w = im.width, h = im.height, column = h + 2;
    // 색을 가져올 픽셀, 아직 없으면 -1. 세로로 훑으므로 세로줄끼리 이어 두고(큰 그림에서 몇 배 빠르다), 밖으로 나가지 않게 둘레를 채워 둔다
    std::vector<int> from(std::size_t(w + 2) * std::size_t(column)), queue;
    const auto each = [&](auto visit) {
        for (int left = 0; left < w; left += 64)
            for (int y = 0; y < h; y++)
                for (int x = left; x < std::min(w, left + 64); x++) visit(pixel(im, x, y), from[std::size_t((x + 1) * column + y + 1)], x + y * w);
    };
    each([](const std::uint8_t* p, int& f, int at) { f = p[3] != 0 ? at : -1; });
    const auto spread = [&](int at, auto found) {
        for (const int to : {at + column, at - column, at + 1, at - 1})
            if (from[std::size_t(to)] < 0) found(to);
    };
    for (int x = 1; x <= w; x++)
        for (int at = x * column + 1; at <= x * column + h; at++)
            if (bool edge = false; from[std::size_t(at)] >= 0) {
                spread(at, [&](int) { edge = true; });
                if (edge) queue.push_back(at);
            }
    for (std::size_t head = 0; head < queue.size(); head++)
        spread(queue[head], [&, color = from[std::size_t(queue[head])]](int to) { from[std::size_t(to)] = color, queue.push_back(to); });
    each([&](std::uint8_t* p, int f, int) {
        if (p[3] != 0) return;
        if (f < 0) p[0] = p[1] = p[2] = 0;
        else std::copy_n(&im.rgba[std::size_t(f) * 4], 3, p);
    });
}

void fillEmptyAreasWithDarkColor(Image& im) {
    int darkest[3] = {255, 255, 255}, least = INT_MAX;
    for (int x = 0; x < im.width; x++)
        for (int y = 0; y < im.height; y++) {
            const std::uint8_t* p = pixel(im, x, y);
            if (p[3] != 0 && p[0] + p[1] + p[2] < least) least = p[0] + p[1] + p[2], std::copy_n(p, 3, darkest);
        }
    for (std::size_t i = 0; i < im.rgba.size(); i += 4)
        if (im.rgba[i + 3] == 0)
            for (std::size_t c = 0; c < 3; c++) im.rgba[i + c] = std::uint8_t(3 * darkest[c] / 4);
}

void generateMips(Sprite& s, int mipLevel, Strategy strategy, float bias) {
    if (strategy == Strategy::Auto) strategy = s.transparency.transparent ? Strategy::Cutout : Strategy::Mean;
    const bool cutout = strategy == Strategy::Cutout || strategy == Strategy::StrictCutout, dark = strategy == Strategy::DarkCutout;
    if (splitId(s.name).second.compare(0, 5, "item/") != 0) {
        if (cutout) solidify(s.mips[0]);
        else if (dark) fillEmptyAreasWithDarkColor(s.mips[0]);
    }
    const float ref = strategy == Strategy::StrictCutout ? 0.3f : 0.5f;
    const float coverage = mipLevel > 0 && (cutout || dark) ? alphaTestCoverage(s.mips[0], ref, 1.0f) : 0.0f;
    for (int level = 1; level <= mipLevel; level++) {
        const Image& last = s.mips.back();
        Image next = blank(last.width >> 1, last.height >> 1);
        for (int y = 0; y < next.height; y++)
            for (int x = 0; x < next.width; x++) {
                const std::uint8_t* c[4] = {pixel(last, x * 2, y * 2), pixel(last, x * 2 + 1, y * 2), pixel(last, x * 2, y * 2 + 1), pixel(last, x * 2 + 1, y * 2 + 1)};
                std::uint8_t* out = pixel(next, x, y);
                for (int i = 0; i < 4; i++) {
                    if (dark) {
                        float total = 0;
                        for (const std::uint8_t* p : c)
                            if (p[3] != 0) total += float(kSrgb.linear[p[i]]) / 1023.0f;
                        out[i] = kSrgb.srgb[std::size_t(int(std::floor(total / 4.0f * 1023.0f)))];
                    } else if (i == 3) {
                        out[i] = std::uint8_t((c[0][3] + c[1][3] + c[2][3] + c[3][3]) / 4);
                    } else {
                        out[i] = kSrgb.srgb[std::size_t((kSrgb.linear[c[0][i]] + kSrgb.linear[c[1][i]] + kSrgb.linear[c[2][i]] + kSrgb.linear[c[3][i]]) / 4)];
                    }
                }
            }
        if (cutout || dark) scaleAlphaToCoverage(next, coverage, ref, bias);
        s.mips.push_back(std::move(next));
    }
}

// ---- 그림 읽기 (SpriteResourceLoader, SpriteContents) ----

struct Loaded {
    Sprite sprite;
    Strategy strategy = Strategy::Auto;
    float alphaCutoffBias = 0;
};

Loaded plain(std::string name, Image image) {
    Loaded out;
    out.sprite.name = std::move(name);
    out.sprite.width = image.width, out.sprite.height = image.height;
    out.sprite.transparency = transparencyOf(image, 0, 0, image.width, image.height);
    out.sprite.mips.push_back(std::move(image));
    return out;
}

Loaded missingSprite() {
    Image im = blank(16, 16);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            const std::uint8_t pink[4] = {0xF8, 0, 0xF8, 255}, black[4] = {0, 0, 0, 255};
            std::copy_n((y < 8) != (x < 8) ? pink : black, 4, pixel(im, x, y));
        }
    return plain(kMissing, std::move(im));
}

Sprite::Scaling parseScaling(const Json& j) {
    Sprite::Scaling s;
    const std::string& type = codec::at(j, "type").string();
    if (type == "stretch") return s;
    if (type != "tile" && type != "nine_slice") throw JsonError("모르는 gui 늘이기: " + type);
    s.type = type == "tile" ? Sprite::Scaling::Tile : Sprite::Scaling::NineSlice;
    s.width = codec::atLeast(codec::at(j, "width"), 1);
    s.height = codec::atLeast(codec::at(j, "height"), 1);
    if (type == "tile") return s;
    if (const Json& border = codec::at(j, "border"); border.is(Json::Type::Number)) {
        s.left = s.top = s.right = s.bottom = codec::atLeast(border, 1);
    } else {
        s.left = codec::atLeast(codec::at(border, "left"), 0), s.top = codec::atLeast(codec::at(border, "top"), 0);
        s.right = codec::atLeast(codec::at(border, "right"), 0), s.bottom = codec::atLeast(codec::at(border, "bottom"), 0);
    }
    if (const Json* inner = codec::find(j, "stretch_inner")) s.stretchInner = inner->boolean();
    if (s.left + s.right >= s.width || s.top + s.bottom >= s.height) throw JsonError("nine_slice 의 가운데가 없음");
    return s;
}

std::optional<Loaded> loadFile(const Resources& resources, const std::string& name, const std::string& file, bool gui) try {
    struct Animation { std::vector<Sprite::Frame> frames; bool listed = false; int width = 0, height = 0, time = 1; bool interpolate = false; };
    std::optional<Animation> animation;
    Strategy strategy = Strategy::Auto;
    float bias = 0;
    Sprite::Scaling scaling;
    if (const auto meta = resources.readMeta(file)) {
        const Json j = Json::first(*meta);
        j.fields();
        if (const Json* a = j.find("animation")) {
            Animation& an = animation.emplace();
            if (const Json* time = codec::find(*a, "frametime")) an.time = codec::atLeast(*time, 1);
            if (const Json* w = codec::find(*a, "width")) an.width = codec::atLeast(*w, 1);
            if (const Json* h = codec::find(*a, "height")) an.height = codec::atLeast(*h, 1);
            if (const Json* i = codec::find(*a, "interpolate")) an.interpolate = i->boolean();
            if (const Json* frames = codec::find(*a, "frames")) {
                an.listed = true;
                for (const Json& f : frames->items()) {
                    if (f.is(Json::Type::Number)) {
                        an.frames.push_back({codec::atLeast(f, 0), an.time});
                    } else {
                        const Json* time = codec::find(f, "time");
                        an.frames.push_back({codec::atLeast(codec::at(f, "index"), 0), time ? codec::atLeast(*time, 1) : an.time});
                    }
                }
            }
        }
        if (const Json* t = j.find("texture")) {
            for (const char* key : {"blur", "clamp"})
                if (const Json* b = codec::find(*t, key)) b->boolean();
            if (const Json* s = codec::find(*t, "mipmap_strategy")) {
                static const std::map<std::string, Strategy> kNames{{"auto", Strategy::Auto}, {"mean", Strategy::Mean}, {"cutout", Strategy::Cutout}, {"strict_cutout", Strategy::StrictCutout}, {"dark_cutout", Strategy::DarkCutout}};
                const auto it = kNames.find(s->string());
                if (it == kNames.end()) throw JsonError("모르는 mipmap_strategy");
                strategy = it->second;
            }
            if (const Json* b = codec::find(*t, "alpha_cutoff_bias")) bias = b->f32();
        }
        if (const Json* g = gui ? j.find("gui") : nullptr)
            if (const Json* s = codec::find(*g, "scaling")) scaling = parseScaling(*s);
    }
    const auto png = resources.read(file);
    auto image = png ? Image::decode(png->data(), png->size()) : std::nullopt;
    if (!image) return std::nullopt;
    const int fullWidth = image->width, fullHeight = image->height;
    Loaded out = plain(name, std::move(*image));
    out.strategy = strategy, out.alphaCutoffBias = bias;
    Sprite& s = out.sprite;
    s.scaling = scaling;
    if (!animation) return out;
    const int side = std::min(fullWidth, fullHeight);
    s.width = animation->width ? animation->width : animation->height ? fullWidth : side;
    s.height = animation->height ? animation->height : animation->width ? fullHeight : side;
    if (fullWidth % s.width != 0 || fullHeight % s.height != 0) return std::nullopt;
    s.framesPerRow = fullWidth / s.width;
    s.interpolate = animation->interpolate;
    const int total = s.framesPerRow * (fullHeight / s.height);
    if (animation->listed) {
        for (const Sprite::Frame& f : animation->frames)
            if (f.index < total) s.frames.push_back(f);
    } else {
        for (int i = 0; i < total; i++) s.frames.push_back({i, animation->time});
    }
    if (s.frames.size() <= 1) s.frames.clear();
    return out;
} catch (const JsonError&) {
    return std::nullopt;  // 바닐라도 .mcmeta 가 틀리면 그림을 쓰지 않는다
}

// ---- 아틀라스 정의 (SpriteSourceList 와 sources/*) ----

// 여러 그림이 나눠 쓰는 원본. 처음 쓸 때 한 번 읽는다
class LazyImage {
public:
    LazyImage(const Resources& resources, std::string file) : resources(resources), file(std::move(file)) {}
    const Image* get() {
        std::call_once(once, [&] {
            if (const auto png = resources.read(file)) image = Image::decode(png->data(), png->size());
        });
        return image ? &*image : nullptr;
    }

private:
    const Resources& resources;
    std::string file;
    std::once_flag once;
    std::optional<Image> image;
};

class PaletteMapping {
public:
    PaletteMapping(std::shared_ptr<LazyImage> key, std::shared_ptr<LazyImage> target) : key(std::move(key)), target(std::move(target)) {}
    bool apply(Image& im) {
        std::call_once(once, [&] {
            const Image *from = key->get(), *to = target->get();
            if (!from || !to || from->rgba.size() != to->rgba.size()) return;
            ok = true;
            for (std::size_t i = 0; i < from->rgba.size(); i += 4)
                if (from->rgba[i + 3] != 0) colors[rgb(&from->rgba[i])] = {to->rgba[i], to->rgba[i + 1], to->rgba[i + 2], to->rgba[i + 3]};
        });
        if (!ok) return false;
        for (std::size_t i = 0; i < im.rgba.size(); i += 4) {
            std::uint8_t* p = &im.rgba[i];
            if (p[3] == 0) continue;
            if (const auto c = colors.find(rgb(p)); c != colors.end()) {
                p[3] = std::uint8_t(p[3] * c->second[3] / 255);
                std::copy_n(c->second.data(), 3, p);
            }
        }
        return true;
    }

private:
    static std::uint32_t rgb(const std::uint8_t* p) { return std::uint32_t(p[0]) << 16 | std::uint32_t(p[1]) << 8 | p[2]; }
    std::shared_ptr<LazyImage> key, target;
    std::once_flag once;
    bool ok = false;
    std::unordered_map<std::uint32_t, std::array<std::uint8_t, 4>> colors;
};

using Loader = std::function<std::optional<Loaded>()>;

Loaded unstitch(const std::string& name, LazyImage& source, const std::array<double, 4>& region, double divisorX, double divisorY) {
    const Image* full = source.get();
    if (!full) return missingSprite();
    const double sx = full->width / divisorX, sy = full->height / divisorY;
    const int x = int(std::floor(region[0] * sx)), y = int(std::floor(region[1] * sy)), w = int(std::floor(region[2] * sx)), h = int(std::floor(region[3] * sy));
    if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > full->width || y + h > full->height) return missingSprite();
    Image part = blank(w, h);
    for (int row = 0; row < h; row++) std::copy_n(pixel(*full, x, y + row), std::size_t(w) * 4, pixel(part, 0, row));
    return plain(name, std::move(part));
}

std::string textureFile(const std::string& id, const char* directory = "textures/") {
    const auto [ns, path] = splitId(id);
    return ns + ":" + directory + path + ".png";
}

std::map<std::string, Loader> listSprites(const Resources& resources, const std::string& atlas) {
    std::map<std::string, Loader> out;
    const bool gui = atlas == "minecraft:gui";
    const auto [atlasNs, atlasPath] = splitId(atlas);
    for (const std::string& text : resources.readStack(atlasNs + ":atlases/" + atlasPath + ".json")) {
        std::vector<std::function<void()>> steps;  // 파일 하나는 통째로 맞아야 쓰인다
        try {
            const Json file = Json::parse(text);
            for (const Json& s : codec::at(file, "sources").items()) {
                const std::string type = codec::id(codec::at(s, "type"));
                if (type == "minecraft:directory") {
                    const std::string source = codec::at(s, "source").string(), prefix = codec::at(s, "prefix").string();
                    steps.push_back([&resources, &out, gui, source, prefix] {
                        for (const std::string& found : resources.list("textures/" + source, ".png")) {
                            const auto [ns, path] = splitId(found);
                            const std::size_t head = 9 + source.size() + 1;
                            const std::string name = codec::id(ns + ":" + prefix + path.substr(head, path.size() - head - 4));
                            out[name] = [&resources, gui, name, found] { return loadFile(resources, name, found, gui); };
                        }
                    });
                } else if (type == "minecraft:single") {
                    const std::string resource = codec::id(codec::at(s, "resource"));
                    const Json* sprite = codec::find(s, "sprite");
                    steps.push_back([&resources, &out, gui, name = sprite ? codec::id(*sprite) : resource, found = textureFile(resource)] {
                        if (resources.read(found)) out[name] = [&resources, gui, name, found] { return loadFile(resources, name, found, gui); };
                    });
                } else if (type == "minecraft:filter") {
                    const Json& pattern = codec::at(s, "pattern");
                    const Json *ns = codec::find(pattern, "namespace"), *path = codec::find(pattern, "path");
                    steps.push_back([&out, ns = javaPattern(ns ? ns->string() : ""), path = javaPattern(path ? path->string() : "")] {
                        for (auto it = out.begin(); it != out.end();) {
                            const auto [n, p] = splitId(it->first);
                            it = std::regex_search(n, ns) && std::regex_search(p, path) ? out.erase(it) : std::next(it);
                        }
                    });
                } else if (type == "minecraft:unstitch") {
                    const std::string found = textureFile(codec::id(codec::at(s, "resource")));
                    const Json *dx = codec::find(s, "divisor_x"), *dy = codec::find(s, "divisor_y");
                    std::vector<std::pair<std::string, std::array<double, 4>>> regions;
                    for (const Json& r : codec::at(s, "regions").items())
                        regions.push_back({codec::id(codec::at(r, "sprite")), {codec::at(r, "x").number(), codec::at(r, "y").number(), codec::at(r, "width").number(), codec::at(r, "height").number()}});
                    if (regions.empty()) throw JsonError("regions 가 빔");
                    steps.push_back([&resources, &out, found, regions, dx = dx ? dx->number() : 1.0, dy = dy ? dy->number() : 1.0] {
                        if (!resources.read(found)) return;
                        const auto source = std::make_shared<LazyImage>(resources, found);
                        for (const auto& [name, rect] : regions)
                            out[name] = [name = name, rect = rect, source, dx, dy] { return std::optional(unstitch(name, *source, rect, dx, dy)); };
                    });
                } else if (type == "minecraft:paletted_permutations") {
                    std::vector<std::string> textures;
                    for (const Json& t : codec::at(s, "textures").items()) textures.push_back(codec::id(t));
                    const std::string key = codec::id(codec::at(s, "palette_key"));
                    std::map<std::string, std::string> permutations;
                    for (const auto& [suffix, palette] : codec::at(s, "permutations").fields()) permutations[suffix] = codec::id(palette);
                    const Json* separator = codec::find(s, "separator");
                    steps.push_back([&resources, &out, textures, key, permutations, separator = separator ? separator->string() : "_"] {
                        const auto keyImage = std::make_shared<LazyImage>(resources, textureFile(key, "textures/palettes/"));
                        std::map<std::string, std::shared_ptr<PaletteMapping>> palettes;
                        for (const auto& [suffix, palette] : permutations)
                            palettes[suffix] = std::make_shared<PaletteMapping>(keyImage, std::make_shared<LazyImage>(resources, textureFile(palette, "textures/palettes/")));
                        for (const std::string& texture : textures) {
                            if (!resources.read(textureFile(texture))) continue;
                            const auto base = std::make_shared<LazyImage>(resources, textureFile(texture));
                            for (const auto& [suffix, palette] : palettes) {
                                const std::string name = codec::id(texture + separator + suffix);
                                out[name] = [name, base, palette = palette]() -> std::optional<Loaded> {
                                    const Image* source = base->get();
                                    if (!source) return std::nullopt;
                                    Image mapped = *source;
                                    if (!palette->apply(mapped)) return std::nullopt;
                                    return plain(name, std::move(mapped));
                                };
                            }
                        }
                    });
                } else {
                    throw JsonError("모르는 아틀라스 원본: " + type);
                }
            }
        } catch (const JsonError&) {
            continue;
        } catch (const std::regex_error&) {
            continue;
        }
        for (const auto& step : steps) step();
    }
    return out;
}

// ---- 자리 정하기 (Stitcher) ----

struct Holder { const Sprite* sprite; std::size_t index; int width, height; };

struct Region {
    int x, y, width, height;
    const Holder* holder = nullptr;
    std::vector<Region> parts;

    bool add(const Holder& h) {
        if (holder || h.width > width || h.height > height) return false;
        if (h.width == width && h.height == height) return holder = &h, true;
        if (parts.empty()) {
            parts.push_back({x, y, h.width, h.height});
            const int spareWidth = width - h.width, spareHeight = height - h.height;
            if (spareHeight > 0 && spareWidth > 0) {
                if (std::max(height, spareWidth) >= std::max(width, spareHeight)) {
                    parts.push_back({x, y + h.height, h.width, spareHeight});
                    parts.push_back({x + h.width, y, spareWidth, height});
                } else {
                    parts.push_back({x + h.width, y, spareWidth, h.height});
                    parts.push_back({x, y + h.height, width, spareHeight});
                }
            } else if (spareWidth == 0) {
                parts.push_back({x, y + h.height, h.width, spareHeight});
            } else {
                parts.push_back({x + h.width, y, spareWidth, h.height});
            }
        }
        return std::any_of(parts.begin(), parts.end(), [&](Region& r) { return r.add(h); });
    }

    void walk(const std::function<void(const Holder&, int, int)>& each) const {
        if (holder) each(*holder, x, y);
        else
            for (const Region& r : parts) r.walk(each);
    }
};

int encompassingPowerOfTwo(int v) {
    v--;
    for (int s = 1; s <= 16; s *= 2) v |= v >> s;
    return v + 1;
}

int lowestOneBit(int v) { return v & -v; }

int log2(int v) {
    int n = 0;
    while (v >>= 1) n++;
    return n;
}

}  // namespace

std::vector<int> Sprite::uniqueFrames() const {
    std::vector<int> out;
    for (const Frame& f : frames)
        if (std::find(out.begin(), out.end(), f.index) == out.end()) out.push_back(f.index);
    if (out.empty()) out.push_back(0);
    return out;
}

bool Sprite::clearAt(int frame, int px, int py) const { return pixel(mips[0], px + frame % framesPerRow * width, py + frame / framesPerRow * height)[3] == 0; }

Transparency Sprite::transparencyIn(float minU, float minV, float maxU, float maxV) const {
    if ((!transparency.transparent && !transparency.translucent) || (minU == 0 && minV == 0 && maxU == 1 && maxV == 1)) return transparency;
    const int x0 = int(std::floor(minU * float(width))), y0 = int(std::floor(minV * float(height)));
    const int x1 = int(std::ceil(maxU * float(width))), y1 = int(std::ceil(maxV * float(height)));
    Transparency t;
    for (const int f : uniqueFrames()) {
        const int fx = f % framesPerRow * width, fy = f / framesPerRow * height;
        const Transparency one = transparencyOf(mips[0], fx + x0, fy + y0, fx + x1, fy + y1);
        t.transparent |= one.transparent, t.translucent |= one.translucent;
    }
    return t;
}

namespace {

struct Layout { int width = 0, height = 0; struct Spot { const Holder* holder; int x, y; }; std::vector<Spot> spots; };

// Stitcher.stitch 그대로. 가로세로를 2배씩 키우고, 잘라 쓴 자리는 다시 합치지 않는다
std::optional<Layout> stitch(const std::vector<Holder>& holders, int maxSize) {
    Layout out;
    std::vector<Region> storage;
    for (const Holder& h : holders) {
        if (std::any_of(storage.begin(), storage.end(), [&](Region& r) { return r.add(h); })) continue;
        const int newWidth = encompassingPowerOfTwo(out.width + h.width), newHeight = encompassingPowerOfTwo(out.height + h.height);
        const int nowWidth = encompassingPowerOfTwo(out.width), nowHeight = encompassingPowerOfTwo(out.height);
        const bool canX = newWidth <= maxSize, canY = newHeight <= maxSize;
        if (!canX && !canY) return std::nullopt;
        const bool willX = canX && nowWidth != newWidth, willY = canY && nowHeight != newHeight;
        if (willX != willY ? willX : canX && nowWidth <= nowHeight) {
            if (out.height == 0) out.height = newHeight;
            storage.push_back({out.width, 0, newWidth - out.width, out.height});
            out.width = newWidth;
        } else {
            storage.push_back({0, out.height, out.width, newHeight - out.height});
            out.height = newHeight;
        }
        storage.back().add(h);
    }
    for (const Region& r : storage) r.walk([&](const Holder& h, int x, int y) { out.spots.push_back({&h, x, y}); });
    return out;
}

// 빈틈을 줄여 넣기: 쌓인 윗선을 들고 있다가 가장 낮은 곳에 놓는다. 큰 것부터 놓으므로 버리는 자리가 몇 % 뿐이다
std::optional<Layout> pack(const std::vector<Holder>& holders, int width, int maxHeight) {
    struct Step { int x, y, width; };
    std::vector<Step> line{{0, 0, width}};
    Layout out{width, 0, {}};
    for (const Holder& h : holders) {
        std::size_t best = line.size();
        int bestY = INT_MAX;
        for (std::size_t i = 0; i < line.size() && line[i].x + h.width <= width; i++) {
            int y = 0;
            for (std::size_t j = i; j < line.size() && line[j].x < line[i].x + h.width && y < bestY; j++) y = std::max(y, line[j].y);
            if (y < bestY) best = i, bestY = y;
        }
        if (best == line.size() || bestY + h.height > maxHeight) return std::nullopt;
        const Step top{line[best].x, bestY + h.height, h.width};
        out.spots.push_back({&h, top.x, bestY});
        out.height = std::max(out.height, top.y);
        const int end = top.x + top.width;
        std::size_t last = best;
        while (last < line.size() && line[last].x + line[last].width <= end) last++;
        if (last < line.size() && line[last].x < end) line[last].width -= end - line[last].x, line[last].x = end;
        line.erase(line.begin() + std::ptrdiff_t(best), line.begin() + std::ptrdiff_t(last));
        line.insert(line.begin() + std::ptrdiff_t(best), top);
        for (std::size_t i = best ? best - 1 : 0; i + 1 < line.size() && i <= best;)  // 높이가 같은 이웃은 합친다
            if (line[i].y == line[i + 1].y) line[i].width += line[i + 1].width, line.erase(line.begin() + std::ptrdiff_t(i) + 1);
            else i++;
    }
    return out;
}

// 그림을 반으로. 바닐라가 밉 한 단계를 만드는 셈 그대로다
void halve(Loaded& l) {
    generateMips(l.sprite, 1, l.strategy, l.alphaCutoffBias);
    l.sprite.mips.erase(l.sprite.mips.begin());
    l.sprite.width /= 2, l.sprite.height /= 2;
}

}  // namespace

Atlas::Atlas(const Resources& resources, std::string_view name, int mipmapLevels, int anisotropyBit, const AtlasLimits& limits) : id(fullId(name)) {
    const auto loaders = listSprites(resources, id);
    std::vector<const Loader*> jobs;
    for (const auto& [sprite, loader] : loaders) jobs.push_back(&loader);
    std::vector<std::optional<Loaded>> loaded(jobs.size() + 1);
    loaded[0] = missingSprite();
    parallelFor(jobs.size(), [&](std::size_t i) { loaded[i + 1] = (*jobs[i])(); });
    loaded.erase(std::remove(loaded.begin(), loaded.end(), std::nullopt), loaded.end());

    // 밉은 가장 작은 그림이 견디는 만큼만
    const int wanted = id == "minecraft:blocks" ? mipmapLevels : 0;
    int smallest = INT_MAX, bit = 1 << wanted;
    for (const auto& l : loaded) {
        smallest = std::min({smallest, l->sprite.width, l->sprite.height});
        bit = std::min({bit, lowestOneBit(l->sprite.width), lowestOneBit(l->sprite.height)});
    }
    mipLevel = std::min(wanted, log2(std::min(smallest, bit)));

    std::vector<Holder> holders;
    Layout layout;
    std::int64_t most = limits.bytes;
    const auto fits = [&](const std::optional<Layout>& l) {
        if (!l) return false;
        width = l->width, height = l->height;
        return bytes() <= most;
    };
    // 이 밉과 여백(비등방성 필터가 옆 그림을 읽지 않게 그림의 가장자리를 늘여 둔 것)으로 놓아 본다
    const auto place = [&](int mip, int reach, bool tight) {
        mipLevel = mip, padding = 1 << mip << reach;
        const auto fit = [&](int size) { return (size + padding * 2 + (1 << mip) - 1) >> mip << mip; };
        holders.clear();
        std::int64_t area = 0;
        int widest = 0;
        for (std::size_t i = 0; i < loaded.size(); i++) {
            holders.push_back({&loaded[i]->sprite, i, fit(loaded[i]->sprite.width), fit(loaded[i]->sprite.height)});
            area += std::int64_t(holders.back().width) * holders.back().height, widest = std::max(widest, holders.back().width);
        }
        std::stable_sort(holders.begin(), holders.end(), [](const Holder& a, const Holder& b) {
            if (a.height != b.height) return a.height > b.height;
            if (a.width != b.width) return a.width > b.width;
            const auto [nsA, pathA] = splitId(a.sprite->name);
            const auto [nsB, pathB] = splitId(b.sprite->name);
            return pathA != pathB ? pathA < pathB : nsA < nsB;
        });
        std::optional<Layout> made;
        if (!tight) {
            if (!fits(made = stitch(holders, limits.side)) || std::max(width, height) > limits.side) return false;  // 첫 그림이 한계보다 크면 바닐라의 셈은 한계를 넘긴다
        } else {
            most = std::min(limits.bytes, limits.room);
            const int side = limits.widest >> mip << mip, square = std::max(widest, ((int(std::sqrt(double(area) * 1.03)) >> mip) + 1) << mip);
            if (widest > side || area > std::int64_t(side) * side) return false;
            if (!fits(made = pack(holders, std::min(square, side), side)) && !fits(made = pack(holders, side, side))) return false;
            height = made->height = (made->height + (1 << mip) - 1) >> mip << mip;
        }
        layout = std::move(*made);
        return true;
    };
    const int mip = mipLevel, reach = std::clamp(anisotropyBit - 1, 0, 4);
    if (!place(mip, reach, false)) {
        const auto size = [&] { return std::to_string(width) + "x" + std::to_string(height); };
        bool done = place(mip, reach, true);
        if (done) squeezed = "빈틈을 줄여 " + size() + " 에 넣음";
        for (int r = reach - 1; !done && r >= 0; r--) {
            done = place(mip, r, true);
            if (done) squeezed = "여백을 " + std::to_string(padding) + " 로 줄여 " + size() + " 에 넣음";
        }
        for (int m = mip - 1; !done && m >= 0; m--) {
            done = place(m, 0, true);
            if (done) squeezed = "밉을 " + std::to_string(m) + " 단계로 줄여 " + size() + " 에 넣음";
        }
        for (int m = mip, halved = 0; !done;) {  // 가장 큰 그림들부터 반으로. 밉이 나누어떨어지지 않는 것은 그대로 둔다
            const auto side = [](const Loaded& l) { return std::max(l.sprite.width, l.sprite.height); };
            const auto can = [&](const Loaded& l) {  // 줄인 뒤에도 밉으로 나누어떨어지고, 장면이 여럿이면 장면마다 딱 반이 되어야 한다
                const Sprite& s = l.sprite;
                return side(l) > 16 && std::min(s.width, s.height) > 1 && (s.width >> 1) % (1 << m) == 0 && (s.height >> 1) % (1 << m) == 0 && (s.framesPerRow == 1 && s.frames.empty() ? true : s.width % 2 == 0 && s.height % 2 == 0);
            };
            int largest = 0;
            for (const auto& l : loaded)
                if (can(*l)) largest = std::max(largest, side(*l));
            if (!largest && m == 0) throw std::runtime_error("아틀라스에 다 들어가지 않음: " + id);
            if (!largest) m--;
            else {
                // 넘치는 만큼만 줄인다. 하나를 줄이면 제 자리의 4분의 3 이 빈다. 다 셈할 수 없는 빈틈은 되풀이하며 맞춘다
                const auto space = [&](const Sprite& s) { return double(s.width + 2 * padding) * (s.height + 2 * padding); };
                std::vector<Loaded*> big;
                double over = -0.97 * std::min(double(limits.widest) * limits.widest, double(most) / 4 * (m ? 0.75 : 1));
                for (auto& l : loaded) {
                    over += space(l->sprite);
                    if (can(*l) && side(*l) == largest) big.push_back(&*l);
                }
                std::size_t some = 0;
                for (const std::size_t least = big.size() / 32 + 1; some < big.size() && (over > 0 || some < least); some++) over -= space(big[some]->sprite) * 0.75;
                parallelFor(some, [&](std::size_t i) { halve(*big[i]); });
                halved += int(some);
            }
            done = place(m, 0, true);
            if (done) squeezed = "큰 그림을 " + std::to_string(halved) + "번 반으로 줄이고 밉 " + std::to_string(m) + " 단계로 " + size() + " 에 넣음";
        }
    }

    std::map<std::string, std::size_t> chosen;  // 이름이 같은 것이 여럿이면(실패한 unstitch) 나중에 놓인 것
    for (const auto& [holder, x, y] : layout.spots) {
        Sprite& s = loaded[holder->index]->sprite;
        s.atlas = id, s.x = x, s.y = y;
        s.u0 = float(x + padding) / float(width), s.u1 = float(x + padding + s.width) / float(width);
        s.v0 = float(y + padding) / float(height), s.v1 = float(y + padding + s.height) / float(height);
        chosen[s.name] = holder->index;
    }
    std::vector<std::size_t> order;
    for (const auto& [sprite, index] : chosen) order.push_back(index);
    parallelFor(order.size(), [&](std::size_t i) { generateMips(loaded[order[i]]->sprite, mipLevel, loaded[order[i]]->strategy, loaded[order[i]]->alphaCutoffBias); });
    for (const std::size_t i : order) {
        byName[loaded[i]->sprite.name] = all.size();
        all.push_back(std::move(loaded[i]->sprite));
    }
    missingIndex = byName.at(kMissing);
    for (Sprite& s : all)
        s.faint = s.transparency.translucent && std::all_of(s.mips.begin(), s.mips.end(), [](const Image& m) {
            for (std::size_t k = 3; k < m.rgba.size(); k += 4)
                if (m.rgba[k] > 252) return false;
            return true;
        });
}

const Sprite* Atlas::get(std::string_view name) const {
    const auto it = name.find(':') == std::string_view::npos ? byName.find(fullId(name)) : byName.find(name);
    return it == byName.end() ? nullptr : &all[it->second];
}

Image Atlas::image(int level, int top, int rows) const {
    rows = std::min(rows, (height >> level) - top);
    Image im = blank(width >> level, rows);
    for (const Sprite& s : all) {
        const int frame = s.frames.empty() ? 0 : s.frames[0].index, pad = padding >> level, w = s.width >> level, h = s.height >> level, at = s.y >> level;
        const int fx = frame % s.framesPerRow * s.width >> level, fy = frame / s.framesPerRow * s.height >> level;
        for (int y = std::max(0, top - at); y < std::min(h + pad * 2, top + rows - at); y++) {
            std::uint8_t* to = pixel(im, s.x >> level, at + y - top);
            const std::uint8_t *row = pixel(s.mips[std::size_t(level)], fx, fy + std::clamp(y - pad, 0, h - 1)), *last = row + std::size_t(w - 1) * 4;
            for (int x = 0; x < pad; x++) std::copy_n(row, 4, to + x * 4), std::copy_n(last, 4, to + (pad + w + x) * 4);
            std::copy_n(row, std::size_t(w) * 4, to + pad * 4);
        }
    }
    return im;
}

std::vector<Image> Atlas::images() const {
    std::vector<Image> out;
    for (int level = 0; level <= mipLevel; level++) out.push_back(image(level));
    return out;
}

}  // namespace mc
