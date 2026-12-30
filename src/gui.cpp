#include "gui.h"
#include "item_codec.h"
#include "vertices.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace mc {

int guiPipelineOrder(std::string_view name);

namespace {

using Clip = std::optional<GuiRect>;
using Draw = GuiRenderer::Draw;

Clip intersect(const GuiRect& a, const GuiRect& b) {
    const int x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    const int w = std::min(a.right(), b.right()) - x, h = std::min(a.bottom(), b.bottom()) - y;
    if (w <= 0 || h <= 0) return {};
    return GuiRect{x, y, w, h};
}

struct Pose {
    float a = 1, b = 0, c = 0, d = 1, x = 0, y = 0;
    float px(int i, int j) const { return a * float(i) + c * float(j) + x; }
    float py(int i, int j) const { return b * float(i) + d * float(j) + y; }
    Mat4 matrix() const {
        Mat4 m;
        m.m[0] = a, m.m[1] = b, m.m[4] = c, m.m[5] = d, m.m[12] = x, m.m[13] = y;
        return m;
    }
    GuiRect bounds(GuiRect r) const {
        const auto xx = {px(r.x, r.y), px(r.right(), r.y), px(r.x, r.bottom()), px(r.right(), r.bottom())};
        const auto yy = {py(r.x, r.y), py(r.right(), r.y), py(r.x, r.bottom()), py(r.right(), r.bottom())};
        return {int(std::floor(std::min(xx))), int(std::floor(std::min(yy))),
                int(std::ceil(std::max(xx) - std::min(xx))), int(std::ceil(std::max(yy) - std::min(yy)))};
    }
};

std::uint32_t faded(std::uint32_t c, float k, bool rgb, bool alpha) {  // GuiGraphics::opacity
    std::uint32_t out = 0;
    for (int i = 0; i < 4; ++i) {
        const std::uint32_t v = c >> i * 8 & 255;
        out |= ((i == 3 ? alpha : rgb) ? std::uint32_t(std::lround(float(v) * k)) : v) << i * 8;
    }
    return out;
}
std::uint32_t faded(std::uint32_t c, float k) { return faded(c, k, false, true); }

struct Rect {
    GuiRect box;
    std::string pipeline, texture;
    std::uint32_t top = 0xffffffff, bottom = 0xffffffff;
    float u0 = 0, u1 = 1, v0 = 0, v1 = 1;
    int tw = 0, th = 0;

    void write(Draw& draw, const Pose& pose) const {
        Vertices out;
        out.data.swap(draw.vertices);
        auto vertex = [&](int x, int y, float u, float v, std::uint32_t color) {
            out.at(pose.px(x, y), pose.py(x, y), 0);
            if (!texture.empty()) out.uv(u, v);
            out.color(color);
        };
        auto quad = [&](int x, int y, int w, int h, float u, float v) {
            vertex(x, y, u0, v0, top);
            vertex(x, y + h, u0, v, bottom);
            vertex(x + w, y + h, u, v, bottom);
            vertex(x + w, y, u, v0, top);
            ++draw.quads;
        };
        if (!tw) quad(box.x, box.y, box.w, box.h, u1, v1);
        else {
            for (int i = 0; i < box.w; i += tw) {
                const int w = std::min(tw, box.w - i);
                const float u = w == tw ? u1 : u0 + float(w) / float(tw) * (u1 - u0);
                for (int j = 0; j < box.h; j += th) {
                    const int h = std::min(th, box.h - j);
                    quad(box.x + i, box.y + j, w, h, u, h == th ? v1 : v0 + float(h) / float(th) * (v1 - v0));
                }
            }
        }
        draw.vertices.swap(out.data);
    }
};

struct Item {
    GuiRect box;
    int x, y;
    ItemRender model;
    ItemStack stack;
    std::string key;
    float alpha;
    bool oversized() const { return box.w > 16 || box.h > 16; }
};

GuiRect itemBounds(const ItemRender& model, int x, int y, const GuiSpecialModels* special) {
    const GuiRect slot{x, y, 16, 16};
    if (!model.oversizedInGui) return slot;
    std::optional<Float3> low, high;
    for (const ItemLayer& l : model.layers) {
        JomlMatrix transform;
        std::copy_n(l.transform.m, 16, transform.m);
        transform.determineProperties();
        auto include = [&](const Float3& p) {
            const auto v = transform.position(p);
            if (!low) low = high = v;
            for (int i = 0; i < 2; ++i) {
                (*low)[i] = std::min((*low)[i], v[i]);
                (*high)[i] = std::max((*high)[i], v[i]);
            }
        };
        if (l.special && special && special->extents) {
            for (const auto& p : special->extents(*l.special)) include(p);
        } else if (l.model) {
            for (const Quad& q : l.model->quads)
                for (const auto& p : q.pos) include({p[0], p[1], p[2]});
        }
    }
    if (!low) return slot;
    const int w = int(std::ceil((double((*high)[0]) - (*low)[0]) * 16)), h = int(std::ceil((double((*high)[1]) - (*low)[1]) * 16));
    if (w <= 16 && h <= 16) return slot;
    return {x + 8 + int(std::floor((*low)[0] * 16)), y + 8 - int(std::floor((*high)[1] * 16)), w, h};
}

// 해석된 모델을 키로 쓴다. 수량·내구도가 달라도 같은 그림은 칸 하나를 쓴다.
std::string modelKey(const ItemRender& model, const ItemStack& stack, const GuiSpecialModels* special) {
    std::string key;
    auto put = [&](const auto& value) { key.append(reinterpret_cast<const char*>(&value), sizeof value); };
    for (const ItemLayer& l : model.layers) {
        put(l.model), put(l.local), put(l.special), put(l.transform.m), put(l.foil), put(l.tints.size());
        for (auto c : l.tints) put(c);
        if (l.special) {
            key += stack.item;
            for (const auto& field : stack.components) key += field.first + "=" + snbt(field.second);
            if (const Nbt* profile = stack.component("minecraft:profile"); profile && special && special->skin) key += special->skin(*profile);  // 스킨이 오면 다시 그린다 (PlayerHeadSpecialRenderer.extractArgument)
        }
    }
    return key;
}

struct Picture { GuiRect box; float scale, alpha; GuiGraphics::Submit submit; };
struct Placement { GuiRect bounds; Pose pose; Clip scissor; };
template<class T> struct Placed { Placement at; T data; };
struct Node {
    std::vector<GuiRect> bounds;
    std::vector<Placed<Rect>> rects;
    std::vector<Placed<Item>> items;
    std::vector<Placed<PreparedText>> texts;
    std::vector<Placed<Picture>> pictures;
};

}  // namespace

struct GuiGraphics::Impl {
    int width, height, scale;
    const Atlas& atlas;
    FontManager& fonts;
    const ItemModels* items;
    Pose pose;
    std::vector<Pose> stack;
    float alpha = 1;                                   // opacity
    std::vector<std::pair<std::size_t, float>> fades;  // 그것을 바꿀 때의 push 깊이와 그 앞의 값. 쓰지 않으면 비어 있다
    std::vector<GuiRect> scissors;
    std::vector<std::vector<Node>> strata;
    int current = 0, blur = -1;
    Clip last;
    std::function<void()> deferred;

    Impl(int w, int h, int s, const Atlas& a, FontManager& f, const ItemModels* models)
        : width((w + s - 1) / s), height((h + s - 1) / s), scale(s), atlas(a), fonts(f), items(models), strata(1) {
        strata.back().emplace_back();
    }

    void up() {
        if (++current == int(strata.back().size())) strata.back().emplace_back();
    }

    template<class T>
    void add(GuiRect box, std::vector<Placed<T>> Node::*list, T data) {
        GuiRect r = pose.bounds(box);
        Clip clip;
        if (!scissors.empty()) {
            clip = scissors.back();
            auto cropped = intersect(r, *clip);
            if (!cropped) return;
            r = *cropped;
        }
        auto& nodes = strata.back();
        if (last && r.x >= last->x && r.y >= last->y && r.right() <= last->right() && r.bottom() <= last->bottom()) up();
        else {
            current = int(nodes.size()) - 1;
            for (;;) {
                const auto& all = nodes[current].bounds;
                if (std::any_of(all.begin(), all.end(), [&](GuiRect b) {
                    return b.x < r.right() && b.right() > r.x && b.y < r.bottom() && b.bottom() > r.y;
                })) {
                    up();
                    break;
                }
                if (!current) break;
                --current;
            }
        }
        last = r;
        nodes[current].bounds.push_back(r);
        (nodes[current].*list).push_back({{r, pose, clip}, std::move(data)});
    }
};

GuiGraphics::GuiGraphics(int w, int h, int s, const Atlas& gui, FontManager& fonts, Font& f, const Language& lang, const ItemModels* items)
    : font(f), language(lang) {
    if (s < 1 || w < 1 || h < 1) throw std::invalid_argument("GUI size");
    impl = std::make_unique<Impl>(w, h, s, gui, fonts, items);
}
GuiGraphics::~GuiGraphics() = default;
int GuiGraphics::width() const { return impl->width; }
int GuiGraphics::height() const { return impl->height; }
int GuiGraphics::guiScale() const { return impl->scale; }
Mat4 GuiGraphics::pose() const { return impl->pose.matrix(); }
void GuiGraphics::push() {
    if (impl->stack.size() == 15) throw std::logic_error("GUI pose overflow");
    impl->stack.push_back(impl->pose);
}
void GuiGraphics::pop() {
    if (impl->stack.empty()) throw std::logic_error("GUI pose underflow");
    impl->pose = impl->stack.back();
    impl->stack.pop_back();
    for (auto& f = impl->fades; !f.empty() && f.back().first > impl->stack.size(); f.pop_back()) impl->alpha = f.back().second;
}
void GuiGraphics::translate(float x, float y) {
    Pose& p = impl->pose;
    p.x += p.a * x + p.c * y;
    p.y += p.b * x + p.d * y;
}
void GuiGraphics::scale(float x, float y) {
    Pose& p = impl->pose;
    p.a *= x, p.b *= x, p.c *= y, p.d *= y;
}
void GuiGraphics::rotate(float radians) {
    const float s = JomlMatrix::sin(radians), c = JomlMatrix::cosFromSin(s, radians);
    const Pose p = impl->pose;
    impl->pose = {p.a * c + p.c * s, p.b * c + p.d * s, p.c * c - p.a * s, p.d * c - p.b * s, p.x, p.y};
}
void GuiGraphics::opacity(float amount) {
    impl->fades.emplace_back(impl->stack.size(), impl->alpha);
    impl->alpha *= amount;
}
void GuiGraphics::enableScissor(int x0, int y0, int x1, int y1) {
    const Pose& p = impl->pose;
    const float x = p.px(x0, y0), y = p.py(x0, y0);
    // 가위는 두 꼭짓점만 바꾸고 크기를 내린다. 요소 경계는 네 꼭짓점을 써서 올린다.
    const GuiRect r{int(std::floor(x)), int(std::floor(y)), int(std::floor(p.px(x1, y1) - x)), int(std::floor(p.py(x1, y1) - y))};
    auto& stack = impl->scissors;
    stack.push_back(intersect(r, stack.empty() ? GuiRect{0, 0, width(), height()} : stack.back()).value_or(GuiRect{}));
}
void GuiGraphics::disableScissor() {
    if (impl->scissors.empty()) throw std::logic_error("GUI scissor underflow");
    impl->scissors.pop_back();
}
bool GuiGraphics::containsPointInScissor(int x, int y) const {
    if (impl->scissors.empty()) return true;
    const GuiRect& r = impl->scissors.front();
    return x >= r.x && x < r.right() && y >= r.y && y < r.bottom();
}
void GuiGraphics::nextStratum() {
    impl->strata.emplace_back(1);
    impl->current = 0;
}
void GuiGraphics::up() { impl->up(); }
void GuiGraphics::blurBeforeThisStratum() {
    if (impl->blur != -1) throw std::logic_error("GUI blur twice");
    impl->blur = int(impl->strata.size()) - 1;
}
void GuiGraphics::rect(GuiRect box, Color top, Color bottom, std::string pipeline, const std::string& texture,
                       float u0, float u1, float v0, float v1, int tw, int th) {
    if (const float k = impl->alpha; k < 1) {  // 뒤집거나 어둡게 하거나 더하는 것은 투명도를 보지 않고 색만 섞는다 (pipelines.h)
        if (k <= 0) return;
        const bool mixes = pipeline != "crosshair" && pipeline != "vignette" && pipeline != "gui_nausea_overlay" && pipeline != "gui_invert" && pipeline != "gui_text_highlight";
        top = faded(top, k, !mixes, mixes), bottom = faded(bottom, k, !mixes, mixes);
    }
    impl->add(box, &Node::rects, Rect{box, std::move(pipeline), texture, top, bottom, u0, u1, v0, v1, tw, th});
}
void GuiGraphics::text(const StyledText& value, int x, int y, Color color, bool shadow, Color background) {
    if (const float k = impl->alpha; k < 1) color = faded(color, k), background = faded(background, k);
    if (!(color >> 24)) return;
    auto t = font.prepare(value, float(x), float(y), color, shadow, background, TextMode::Gui);
    live = live || t.obfuscated;
    if (t.any) impl->add({t.left, t.top, t.width, t.height}, &Node::texts, std::move(t));
}
void GuiGraphics::item(const ItemStack& stack, int x, int y, const ItemContext& ctx) {
    if (stack.empty() || impl->alpha <= 0) return;
    ItemRender model;
    if (resolveItem) resolveItem(stack, ctx, model);
    else if (impl->items) impl->items->resolve(stack, ItemDisplayContext::Gui, ctx, model);
    else throw std::logic_error("GuiGraphics requires ItemModels");
    resolvedItem(model, x, y, stack);
}
void GuiGraphics::resolvedItem(const ItemRender& model, int x, int y, const ItemStack& stack) {
    const GuiRect box = itemBounds(model, x, y, special);
    const bool hasSpecial = std::any_of(model.layers.begin(), model.layers.end(), [](const ItemLayer& l) { return l.special != nullptr; });
    impl->add(box, &Node::items, Item{box, x, y, model, hasSpecial ? stack : ItemStack{}, modelKey(model, stack, special), impl->alpha});
}
void GuiGraphics::picture(GuiRect box, float scale, Submit submit) {
    if (box.w > 0 && box.h > 0 && submit) impl->add(box, &Node::pictures, Picture{box, scale, impl->alpha, std::move(submit)});
}
void GuiGraphics::deferTooltip(std::vector<StyledText> lines, int x, int y, std::string style, int gap, bool replace, const std::optional<GuiRect>& around) {
    if (lines.empty() || (impl->deferred && !replace)) return;
    std::vector<TooltipLine> parts;
    for (auto& line : lines) parts.push_back({std::move(line)});
    impl->deferred = [this, parts = std::move(parts), x, y, style = std::move(style), gap, around] { tooltip(parts, x, y, style, gap, around); };
}
void GuiGraphics::extractDeferredElements() {
    if (impl->deferred) {
        nextStratum();
        std::function<void()> tooltipFn;
        tooltipFn.swap(impl->deferred);
        tooltipFn();
    }
}

std::vector<GuiGraphics::Element> GuiGraphics::elements() const {
    std::vector<Element> out;
    int s = 0;
    for (const auto& stratum : impl->strata) {
        int layer = 0;
        for (const auto& n : stratum) {
            for (const auto& r : n.rects) out.push_back({s, layer, r.data.tw ? "tile" : r.data.texture.empty() ? "fill" : "blit", r.at.bounds});
            for (const auto& i : n.items) out.push_back({s, layer, "item", i.at.bounds});
            for (const auto& t : n.texts) out.push_back({s, layer, "text", t.at.bounds});
            for (const auto& p : n.pictures) out.push_back({s, layer, "pip", p.at.bounds});
            ++layer;
        }
        ++s;
    }
    return out;
}

void GuiGraphics::spritePart(const std::string& id, int sw, int sh, int sx, int sy, int x, int y, int w, int h, Color color, std::string pipeline) {
    const Sprite& s = impl->atlas.find(fullId(id));
    if (s.scaling.type != Sprite::Scaling::Stretch) {
        enableScissor(x, y, x + w, y + h);
        sprite(id, x - sx, y - sy, sw, sh, color, std::move(pipeline));
        disableScissor();
    } else if (w && h) {
        blit(s.atlas, x, y, x + w, y + h, s.u(float(sx) / float(sw)), s.u(float(sx + w) / float(sw)),
             s.v(float(sy) / float(sh)), s.v(float(sy + h) / float(sh)), color, std::move(pipeline));
    }
}

void GuiGraphics::sprite(const std::string& id, int x, int y, int w, int h, Color color, std::string pipeline) {
    const Sprite& s = impl->atlas.find(fullId(id));
    const auto& m = s.scaling;
    if (m.type == Sprite::Scaling::Stretch) {
        atlasSprite(s, x, y, w, h, color, std::move(pipeline));
        return;
    }
    const int sw = m.width, sh = m.height;
    auto segment = [&](GuiRect dst, GuiRect src, bool tile) {
        if (dst.w <= 0 || dst.h <= 0) return;
        if (tile && (src.w <= 0 || src.h <= 0)) throw std::invalid_argument("GUI tile size");
        rect(dst, color, color, pipeline, s.atlas, s.u(float(src.x) / float(sw)), s.u(float(src.right()) / float(sw)),
             s.v(float(src.y) / float(sh)), s.v(float(src.bottom()) / float(sh)), tile ? src.w : 0, tile ? src.h : 0);
    };
    if (m.type == Sprite::Scaling::Tile) {
        segment({x, y, w, h}, {0, 0, sw, sh}, true);
        return;
    }
    const int l = std::min(m.left, w / 2), r = std::min(m.right, w / 2);
    const int t = std::min(m.top, h / 2), b = std::min(m.bottom, h / 2);
    const int dx[] = {0, l, w - r, w}, dy[] = {0, t, h - b, h};
    const int sx[] = {0, l, sw - r, sw}, sy[] = {0, t, sh - b, sh};
    // 한 방향만 쪼갤 때는 순서대로, 아홉 조각일 때만 가운데 줄이 맨 뒤다.
    for (int j : {0, w == sw ? 1 : 2, w == sw ? 2 : 1}) {
        if (h == sh && j != 0) continue;
        for (int i = 0; i < 3; ++i) {
            if (w == sw && i != 0) continue;
            const int k = w == sw ? 3 : i + 1, n = h == sh ? 3 : j + 1;
            segment({x + dx[i], y + dy[j], dx[k] - dx[i], dy[n] - dy[j]},
                    {sx[i], sy[j], sx[k] - sx[i], sy[n] - sy[j]}, (i == 1 || j == 1) && !m.stretchInner);
        }
    }
}

struct GuiRenderer::Impl {
    int maxSize, size = 0, scale = 0, side = 0, nextBig = 0;
    std::map<std::string, int> used, big;
    std::set<int> free;
    std::vector<bool> fresh;

    void release(const std::string& key) {
        auto it = used.find(key);
        if (it != used.end()) {
            free.insert(it->second);
            used.erase(it);
        }
    }

    void prepareSlots(Frame& frame, const std::set<std::string>& keys) {
        if (keys.empty()) return;
        int needed = 0;
        for (const auto& key : keys) if (!used.count(key)) ++needed;
        bool fits = needed <= int(free.size());
        if (scale == frame.scale && !fits) {
            // 원본도 남은 빈 칸 수를 빼지 않고 새 키 수만큼 회수한다.
            for (auto it = used.begin(); it != used.end() && needed > 0;) {
                if (!keys.count(it->first)) {
                    free.insert(it->second);
                    it = used.erase(it);
                    --needed;
                } else ++it;
            }
            fits = needed == 0;
        }
        if (scale != frame.scale || !fits) {
            const int slots = int(keys.size() + keys.size() / 2);
            int next = 512;
            while (next < maxSize && next < int(std::ceil(std::sqrt(double(slots)))) * 16 * frame.scale) next *= 2;
            next = std::min(next, maxSize);
            if (next != size || scale != frame.scale) {
                frame.resetAtlas = true;
                size = next, scale = frame.scale, side = size / (16 * scale);
                used.clear();
                free.clear();
                fresh.assign(std::size_t(side * side), true);
                for (int i = 0; i < side * side; ++i) free.insert(i);
            }
        }
        frame.atlasSize = size;
    }

    int allocate(Frame& frame, const Item& item) {
        const auto it = used.find(item.key);
        if (it != used.end()) return it->second;
        if (free.empty()) return -1;
        const int index = *free.begin();
        free.erase(free.begin());
        used.emplace(item.key, index);
        frame.slots.push_back({index % side * 16 * scale, index / side * 16 * scale, item.model, !fresh[index], item.stack});
        fresh[index] = false;
        return index;
    }
};

GuiRenderer::GuiRenderer(int maxTextureSize) : impl(std::make_unique<Impl>()) {
    impl->maxSize = maxTextureSize;
    textureSortKey = [](const std::string& id) {
        std::uint32_t hash = 0;
        for (const unsigned char c : id) hash = hash * 31 + c;
        return int(hash);
    };
}
GuiRenderer::~GuiRenderer() = default;

GuiRenderer::Frame GuiRenderer::prepare(const GuiGraphics& graphics) {
    const auto& g = *graphics.impl;
    Frame frame;
    frame.scale = g.scale;
    std::set<std::string> keys, discard;
    for (const auto& stratum : g.strata)
        for (const auto& n : stratum)
            for (const auto& i : n.items) keys.insert(i.data.key);
    impl->prepareSlots(frame, keys);
    std::map<std::string, int> big;
    std::vector<Picture> oversized;
    bool split = true;
    auto batch = [&](const std::string& pipeline, const std::string& texture, const Clip& clip, bool lightmap = false) -> Draw& {
        if (!split) {
            auto& d = frame.draws.back();
            if (d.pipeline == pipeline && d.texture == texture && d.scissor == clip && d.lightmap == lightmap) return d;
        }
        split = false;
        frame.draws.push_back({pipeline, texture, clip, {}, 0, lightmap});
        return frame.draws.back();
    };
    const auto& pages = g.fonts.pages();
    for (int stratum = 0; stratum < int(g.strata.size()); ++stratum) {
        if (stratum == g.blur) {
            frame.firstAfterBlur = int(frame.draws.size());
            split = true;
        }
        for (const auto& n : g.strata[stratum]) {
            std::vector<Placed<Rect>> added;  // 그림과 아이템이 놓이는 네모. 이 노드의 도형 뒤에 잇는다
            auto add = [&](const Placement& at, GuiRect box, float alpha, const std::string& id, float u0 = 0, float u1 = 1, float v0 = 1, float v1 = 0) {
                const std::uint32_t shade = alpha < 1 ? faded(0xffffffff, alpha, true, true) : 0xffffffff;
                added.push_back({at, {box, "gui_textured_premultiplied_alpha", id, shade, shade, u0, u1, v0, v1}});
            };
            for (const auto& p : n.pictures) {
                const auto& data = p.data;
                const auto& box = data.box;
                const auto id = "@pip/" + std::to_string(frame.pictures.size());
                frame.pictures.push_back({id, box.w * g.scale, box.h * g.scale, data.scale, data.submit});
                add(p.at, box, data.alpha, id);
            }
            for (const auto& i : n.items) {
                const Item& item = i.data;
                if (item.oversized()) continue;
                const std::size_t before = frame.slots.size();
                const int slot = impl->allocate(frame, item);
                if (slot < 0) continue;
                if (item.model.animated) {
                    discard.insert(item.key);
                    if (frame.slots.size() > before) frame.again.push_back(frame.slots.back()), frame.again.back().clear = true;
                }
                const float step = float(16 * g.scale) / float(impl->size);
                const float u = float(slot % impl->side) * step, v = 1 - float(slot / impl->side) * step;
                add(i.at, item.box, item.alpha, "@items", u, u + step, v, v - step);
            }
            for (const auto& i : n.items) {
                const Item& item = i.data;
                if (!item.oversized()) continue;
                const auto& box = item.box;
                const auto it = impl->big.find(item.key);
                if (!big.count(item.key)) {
                    const int index = it == impl->big.end() ? impl->nextBig++ : it->second;
                    big.emplace(item.key, index);
                    oversized.push_back({"@oversized/" + std::to_string(index), box.w * g.scale, box.h * g.scale, 16, {}, item.model,
                        (float(item.x) + 8 - float(box.x + box.right()) / 2) / 16,
                        (float(box.y + box.bottom()) / 2 - (float(item.y) + 8)) / 16, item.stack});
                }
                add(i.at, box, item.alpha, "@oversized/" + std::to_string(big.at(item.key)));
            }

            // 한 노드 안의 도형만 정렬한다. 글자는 입력 순서로 붙이고 배치는 노드를 넘어 이어진다.
            auto order = [&](const Placed<Rect>& r) {
                const auto c = r.at.scissor.value_or(GuiRect{});
                return std::make_tuple(bool(r.at.scissor), c.y, c.bottom(), c.x, c.right(),
                                       guiPipelineOrder(r.data.pipeline), textureSortKey(r.data.texture));
            };
            std::vector<std::pair<decltype(order(added.front())), const Placed<Rect>*>> sorted;  // 열쇠는 도형마다 한 번만 셈한다
            sorted.reserve(n.rects.size() + added.size());
            for (const auto& r : n.rects) sorted.emplace_back(order(r), &r);
            for (const auto& r : added) sorted.emplace_back(order(r), &r);
            std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (const auto& [key, r] : sorted) r->data.write(batch(r->data.pipeline, r->data.texture, r->at.scissor), r->at.pose);
            for (const auto& t : n.texts) {
                const auto pose = t.at.pose.matrix();
                const bool moves = TextQuad::onlyMoves(pose);
                const TextQuad* last = nullptr;  // 같은 글자판의 글자가 이어지면 방금 쓴 묶음에 그대로 잇는다
                Draw* open = nullptr;
                for (const auto& q : t.data.quads) {
                    if (last && q.page >= 0 && q.page == last->page && q.colored == last->colored) {
                        q.write(open->vertices, pose, kFullBright, TextMode::Gui, moves);
                        ++open->quads;
                        continue;
                    }
                    last = nullptr;
                    std::string texture;
                    if (q.page >= 0) {
                        const auto& p = *pages.at(q.page);
                        texture = p.font + "/" + std::to_string(p.index);
                    } else if (q.source && q.source->kind == FontDescription::AtlasSprite) texture = q.source->id;
                    else if (q.source && playerTexture) texture = playerTexture(*q.source);
                    if (texture.empty()) continue;
                    auto& d = batch(textPipeline(TextMode::Gui, q.colored), texture, t.at.scissor, true);
                    q.write(d.vertices, pose, kFullBright, TextMode::Gui, moves);
                    ++d.quads;
                    if (q.page >= 0) last = &q, open = &d;
                }
            }
        }
    }
    if (g.blur < 0) frame.firstAfterBlur = int(frame.draws.size());
    for (const auto& key : discard) impl->release(key);
    impl->big = std::move(big);
    for (auto& p : oversized) frame.pictures.push_back(std::move(p));
    return frame;
}

}  // namespace mc
