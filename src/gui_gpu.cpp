#include "gui.h"
#include "gui_pictures.h"
#include "model_drawer.h"
#include "../third_party/volk/volk.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace mc {
namespace {

using Draw = GuiRenderer::Draw;
constexpr gpu::SamplerInfo kClamp{false, false, false, false, 1, 0};
constexpr gpu::SamplerInfo kRepeat{false, false, true, true, 1, 0};
constexpr gpu::SamplerInfo kLinear{true, true, false, false, 1, 0};

Float3 normalized(Float3 n) {
    const float r = 1 / std::sqrt(n[0] * n[0] + (n[1] * n[1] + n[2] * n[2]));
    // 팩이 한 축을 0으로 접은 면은 자바의 NaN 정수 변환처럼 0으로 쓴다.
    return r > 0 && std::isfinite(r) ? Float3{n[0] * r, n[1] * r, n[2] * r} : Float3{};
}

// 밝은 곳의 비네트는 색이 0이다. 섞는 식이 바탕 × (1 - 색) 이라 화면 전체를 그려도 그대로다
bool blackOnly(const Draw& d) {
    for (std::size_t i = 20; i < d.vertices.size(); i += 24)
        if (d.vertices[i] || d.vertices[i + 1] || d.vertices[i + 2]) return false;
    return true;
}

gpu::Slice itemLight(RenderContext& gfx, bool block) {
    JomlMatrix m;
    if (block) m = m.scale(1, -1, 1) * JomlMatrix::rotation(1, 1.0821041f) * JomlMatrix::rotation(0, 3.2375858f);
    m = m * JomlMatrix::rotation(1, -kPi / 8) * JomlMatrix::rotation(0, 3 * kPi / 4);
    return gfx.uniform(Std140().vec3(m.direction(normalized({0.2f, 1, -0.7f}))).vec3(m.direction(normalized({-0.2f, 1, 0.7f}))));
}

Mat4 glintTexture(const ModelDrawer& models) {
    // ModelDrawer가 보관한 시각을 쓴다. Z축 직접 회전과 쿼터니언 경유는 코사인 끝 비트가 다르다.
    const auto moving = models.glint(8);
    auto m = JomlMatrix::rotation(2, float(3.14159265358979323846 / 18)).scale(8, 8, 8).mat4();
    m.m[12] = moving.m[12] == 0 ? -0.0f : moving.m[12];
    m.m[13] = moving.m[13];
    return m;
}

struct LayerPose {
    JomlMatrix pose, normal;
    bool trusted = true;

    LayerPose(const JomlMatrix& base, const ItemLayer& l) : pose(base) {
        if (!l.display || !l.local) {
            JomlMatrix t;
            std::copy_n(l.transform.m, 16, t.m);
            t.determineProperties();
            pose = pose * t;
            invertNormal();
            return;
        }
        const ItemTransform& t = *l.display;
        applyItemTransform(pose, t, false, *l.local);
        // PoseStack은 세 축 크기가 같으면 부호만 남긴다. 다시 정규화하면 법선 바이트가 달라진다.
        normal.scale(1, -1, 1);
        if (t.present) {
            normal.rotate(JomlMatrix::rotationXYZ(t.rotation[0] * kDegToRad, t.rotation[1] * kDegToRad, t.rotation[2] * kDegToRad));
            const auto& s = t.scale;
            trusted = std::abs(s[0]) == std::abs(s[1]) && std::abs(s[1]) == std::abs(s[2]);
            auto factor = [&](float x) { return trusted ? std::copysign(1.0f, x) : 1 / x; };
            normal.scale(factor(s[0]), factor(s[1]), factor(s[2]));
        }
        if (l.local->properties & JomlMatrix::Translation) return;
        if (l.local->properties & JomlMatrix::Orthonormal) normal = normal * *l.local;
        else invertNormal();
    }

    void invertNormal() {
        trusted = false;
        normal = pose.invertAffine();
        std::swap(normal.m[1], normal.m[4]);
        std::swap(normal.m[2], normal.m[8]);
        std::swap(normal.m[6], normal.m[9]);
    }

    Float3 face(Direction d) const {
        constexpr Float3 units[] = {{0,-1,0}, {0,1,0}, {0,0,-1}, {0,0,1}, {-1,0,0}, {1,0,0}};
        const Float3 n = normal.direction(units[int(d)]);
        return trusted ? n : normalized(n);
    }
};

// 나침반·시계는 행렬의 16칸 전체를 반으로 줄인 뒤 역행렬을 구한다. 평행이동도 두 배가 된다.
JomlMatrix decalInverse(const JomlMatrix& pose) {
    const float* m = pose.m;
    const float a = m[0]*m[5] - m[1]*m[4], b = m[0]*m[6] - m[2]*m[4], d = m[1]*m[6] - m[2]*m[5];
    const float g = m[8]*m[13] - m[9]*m[12], h = m[8]*m[14] - m[10]*m[12], j = m[9]*m[14] - m[10]*m[13];
    const float s = 2 / (a*m[10] - b*m[9] + d*m[8]);
    JomlMatrix o = pose.invertAffine();
    o.scale(2, 2, 2);
    o.m[12] = (-m[4]*j + m[5]*h - m[6]*g) * s;
    o.m[13] = (m[0]*j - m[1]*h + m[2]*g) * s;
    o.m[14] = (-m[12]*d + m[13]*b - m[14]*a) * s;
    return o;
}

void decal(std::vector<std::uint8_t>& bytes, Float3 p, Direction d) {
    // 역변환한 법선의 가장 가까운 방향은 굽기 전 면 방향이다.
    constexpr float h = kPi / 2;
    const float x = d == Direction::Down ? kPi : d == Direction::Up ? 0 : h;
    const float z = d == Direction::North ? kPi : d == Direction::West ? h : d == Direction::East ? -h : 0;
    p = JomlMatrix::rotation(1, kPi).direction(p);
    p = JomlMatrix::rotation(0, -h).direction(p);
    const Quat q = JomlMatrix::rotationXYZ(x, 0, z);
    JomlMatrix r = JomlMatrix::rotation(q);
    const float s = 1 / (q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w);
    p = r.scale(s, s, s).direction(p);
    const float uv[] = {-p[0] / 128, -p[1] / 128};
    const std::size_t n = bytes.size() - 4;
    bytes.resize(n + 12);
    std::memcpy(bytes.data() + n + 8, bytes.data() + n, 4);
    std::memcpy(bytes.data() + n, uv, 8);
}

gpu::Slice sortedIndices(gpu::Device& device, const Draw& draw, std::size_t stride) {
    std::vector<float> z(std::size_t(draw.quads));
    std::vector<std::uint32_t> order(z.size()), indices;
    std::iota(order.begin(), order.end(), 0u);
    for (std::size_t i = 0; i < z.size(); ++i) {
        const auto* first = draw.vertices.data() + i * 4 * stride + 8;
        float a, b;
        std::memcpy(&a, first, 4);
        std::memcpy(&b, first + 2 * stride, 4);
        z[i] = (a + b) / 2;
    }
    // 직교 투영에서는 -Z가 거리다. 원본 정점을 유지해야 셰이더가 같은 번호를 본다.
    std::stable_sort(order.begin(), order.end(), [&](auto i, auto j) { return z[i] < z[j]; });
    indices.reserve(order.size() * 6);
    for (auto i : order) for (auto k : {0u, 1u, 2u, 2u, 3u, 0u}) indices.push_back(i * 4 + k);
    return device.transient(indices.data(), indices.size() * 4, 16);
}

struct Target {
    gpu::TexturePtr color, depth;
    bool used = false;
    bool resize(gpu::Device& device, int w, int h) {
        used = true;
        if (color && color->width == w && color->height == h) return false;
        color = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, w, h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        depth = device.createTexture(VK_FORMAT_D32_SFLOAT, w, h, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        device.clear(*color, 0, 0, 0, 0);
        device.clearDepth(*depth, 0);
        return true;
    }
};

void clearSlot(gpu::Device& device, const GuiRect& box) {
    // 이미 그린 다른 칸을 남기기 위해 이 영역만 지운다.
    VkClearAttachment clears[2]{};
    clears[0].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    clears[1].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    const VkClearRect rect{{{box.x, box.y}, {std::uint32_t(box.w), std::uint32_t(box.h)}}, 0, 1};
    vkCmdClearAttachments(device.commands(), 2, clears, 1, &rect);
}

struct Mesh {
    struct Batch {
        int baseVertex;
        LoadedTexture texture;
        gpu::Slice indices;
    };
    gpu::Slice vertices;
    std::vector<Batch> batches;
};

}  // namespace

std::vector<GuiRenderer::Draw> GuiRenderer::itemDraws(const ItemRender& item, const JomlMatrix& base) {
    struct Part { const ItemLayer* layer; LayerPose transform; float distance; };
    std::vector<Part> parts;
    for (const auto& l : item.layers) {
        if (l.special || !l.model || l.model->quads.empty()) continue;
        parts.push_back({&l, LayerPose(base, l), 0});
        const float* m = parts.back().transform.pose.m;
        parts.back().distance = m[12]*m[12] + m[13]*m[13] + m[14]*m[14];
    }
    std::vector<Draw> out;
    const QuadWriter writer(Mat4{});
    for (bool transparent : {false, true}) {
        if (transparent) std::stable_sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.distance > b.distance; });
        for (const auto& part : parts) {
            const auto& l = *part.layer;
            const auto& pose = part.transform.pose;
            const bool special = l.foil == FoilType::Special;
            const JomlMatrix inverse = special ? decalInverse(pose) : JomlMatrix{};
            std::string pipeline = transparent ? "item_translucent" : "item_cutout";
            if (l.foil != FoilType::None) pipeline += special ? "_glint_special" : "_glint";
            Draw* draw = nullptr;
            for (const Quad& q : l.model->quads) {
                if ((q.layer == Layer::Translucent) != transparent) continue;
                if (!q.sprite) throw std::invalid_argument("GUI 아이템 면에 그림이 없음");
                const auto& atlas = q.sprite->atlas;
                if (!draw || draw->texture != atlas) {
                    const auto first = transparent && !out.empty() ? std::prev(out.end()) : out.begin();
                    const auto found = std::find_if(first, out.end(), [&](const Draw& d) { return d.pipeline == pipeline && d.texture == atlas; });
                    if (found == out.end()) {
                        out.push_back({pipeline, atlas, {}, {}, 0});
                        draw = &out.back();
                    } else draw = &*found;
                }
                ++draw->quads;
                const Float3 normal = part.transform.face(q.direction);
                for (int i = 0; i < 4; ++i) {
                    const float* xyz = q.pos[i];
                    const Float3 p = pose.position({xyz[0], xyz[1], xyz[2]});
                    writer.vertex(draw->vertices, p, l.tint(q.tintIndex), q.uv[i][0], q.uv[i][1], kNoOverlay, kFullBright, normal);
                    if (special) decal(draw->vertices, inverse.position(p), q.direction);
                }
            }
        }
    }
    return out;
}

struct GuiGpu::Impl {
    struct Page { const GlyphPage* glyphs = nullptr; gpu::TexturePtr texture; int revision = -1; };
    Assets a;
    RenderContext& gfx;
    gpu::Device& device;
    gpu::TexturePtr white;
    Target items;
    int atlasScale = 0;
    std::unordered_map<std::string, Target> pictures;
    std::unordered_map<std::string, Page> pages;
    gpu::Slice flat, block;
    const bool plainVignette;  // 팩이 비네트의 셰이더를 바꾸지 않았다

    explicit Impl(Assets assets) : a(std::move(assets)), gfx(a.gfx), device(gfx.device), plainVignette(gfx.untouched({"core/position_tex_color.vsh", "core/position_tex_color.fsh"}) && (MC < 260400 || gfx.untouched({"include/dynamictransforms.glsl", "include/projection.glsl"}))) {
        white = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 1, 1, 0);
        device.clear(*white, 1, 1, 1, 1);
    }

    LoadedTexture texture(const std::string& key) {
        if (key.empty()) return {};
        if (key == "minecraft:gui") return {a.gui.pointer(), kClamp};
        if (key == "@items") return {items.color, kRepeat};
        if (auto p = pictures.find(key); p != pictures.end()) return {p->second.color, kRepeat};
        if (auto p = pages.find(key); p != pages.end()) {
            auto& page = p->second;
            const GlyphPage& g = *page.glyphs;
            constexpr int n = GlyphPage::kSize;
            if (!page.texture) page.texture = device.createTexture(g.colored ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8_UNORM, n, n, 0);
            if (page.revision != g.revision) {
                device.upload(*page.texture, g.pixels.data(), n, n);
                page.revision = g.revision;
            }
            return {page.texture, kClamp};
        }
        if (a.other) {
            auto t = a.other(key);
            if (t.texture) {
                for (const char* atlas : kAtlasIds) if (key == atlas) t.sampler = kClamp;
                return t;
            }
        }
        return a.textures.get(key);
    }

    Mesh upload(const std::vector<Draw>& draws, bool item) {
        Mesh result;
        int maxQuads = 0;
        std::vector<std::uint8_t> bytes;
        for (const auto& draw : draws) {
            if (!draw.quads) { result.batches.emplace_back(); continue; }
            const auto stride = draw.vertices.size() / (std::size_t(draw.quads) * 4);
            if (stride == 0) throw std::runtime_error("GUI 정점 수가 맞지 않음");
            // 형식이 바뀌어도 한 버퍼에 이어 넣고 baseVertex로 시작점을 넘긴다.
            const auto base = (bytes.size() + stride - 1) / stride;
            bytes.resize(base * stride);
            bytes.insert(bytes.end(), draw.vertices.begin(), draw.vertices.end());
            auto t = item ? a.other(draw.texture) : texture(draw.texture);
            if (item && !t.texture) return {};
            if (item) t.sampler = kClamp;
            gpu::Slice indices;
            if (item && draw.pipeline.find("translucent") != std::string::npos) indices = sortedIndices(device, draw, stride);
            result.batches.push_back({int(base), std::move(t), indices});
            maxQuads = std::max(maxQuads, draw.quads);
        }
        if (maxQuads) {
            result.vertices = device.transient(bytes.data(), bytes.size(), 16);
            const auto shared = device.quadIndices(maxQuads);
            for (auto& b : result.batches) if (!b.indices.buffer) b.indices = shared;
        }
        return result;
    }

    void execute(gpu::RenderPass& pass, const Draw& draw, const Mesh& mesh, int i) {
        const auto& batch = mesh.batches[std::size_t(i)];
        pass.setPipeline(gfx.pipeline(draw.pipeline));
        if (batch.texture.texture) pass.setTexture("Sampler0", *batch.texture.texture, draw.lightmap ? kClamp : batch.texture.sampler);
        if (draw.lightmap) pass.setTexture("Sampler2", *white, kLinear);
        pass.setVertexBuffer(0, mesh.vertices);
        pass.setIndexBuffer(batch.indices);
        pass.drawIndexed(draw.quads * 6, 1, 0, batch.baseVertex);
    }

    void offscreen(const Target& target, const GuiRect& rect, bool clear, const JomlMatrix& pose,
                   const ItemRender& item, const ItemStack& stack, const GuiGraphics::Submit& submit = {}) {
        const float w = float(target.color->width), h = float(target.color->height);
        gfx.projection = gfx.uniform(Std140().mat4(Mat4::ortho(w, h, -1000, 1000, true)));
        Features features(device);
        std::vector<Draw> draws;
        Mesh mesh;
        Mat4 view;
        if (submit) view = GuiPictures::submit(submit, features, pose.mat4());
        if (!item.layers.empty()) {
            const auto* first = item.layers.front().model;
            gfx.lighting = first && first->usesBlockLight ? block : flat;
            if (a.other) {
                draws = GuiRenderer::itemDraws(item, pose);
                mesh = upload(draws, true);
            }
            // 공용 아틀라스가 없는 호출자는 기존 ModelDrawer의 아이템 경로를 쓴다.
            if (!mesh.vertices.buffer) {
                draws.clear();
                a.models.item(features, stack, item, poseOf(pose.mat4()), kFullBright);
            }
            if (a.special && a.special->draw) {
                for (const ItemLayer& layer : item.layers) if (layer.special) {
                    const LayerPose local(pose, layer);
                    const EntityPose at{local.pose.mat4(), local.normal.mat4(), local.trusted};
                    a.special->draw(features, *layer.special, stack, at, layer.foil != FoilType::None);
                }
            }
        }
        LoadedTexture glint;
        if (std::any_of(draws.begin(), draws.end(), [](const Draw& d) { return d.pipeline.find("glint") != std::string::npos; }))
            glint = a.textures.get("minecraft:textures/misc/enchanted_glint_item.png");
        a.models.upload();
        features.prepare();
        gpu::RenderPass pass(device, {{target.color.get(), {}}}, {target.depth.get(), {}});
        if (clear) clearSlot(device, rect);
        pass.setScissor(rect.x, rect.y, rect.w, rect.h);
        pass.setTexture("Sampler1", a.overlay, kLinear);
        pass.setTexture("Sampler2", *white, kLinear);
        int i = 0;
        for (auto stage : {Features::Opaque, Features::Clear, Features::ClearItems, Features::LateClear, Features::OnTop}) {
            gfx.flat = true, features.draw(stage, pass, gfx, view), gfx.flat = false;
            if (stage != Features::Opaque && stage != Features::ClearItems) continue;
            gfx.bindDefaults(pass);
            for (; i < int(draws.size()); ++i) {
                const auto& d = draws[std::size_t(i)];
                if (stage == Features::Opaque && d.pipeline.find("translucent") != std::string::npos) break;
                const bool foil = d.pipeline.find("glint") != std::string::npos;
                if (foil) pass.setTexture("GlintSampler", *glint.texture, glint.sampler);
                pass.setUniform("DynamicTransforms", gfx.transforms({}, {1,1,1,1}, foil ? glintTexture(a.models) : Mat4{}));
                execute(pass, d, mesh, i);
            }
        }
    }

    void picture(const GuiRenderer::Picture& p, int scale) {
        if (p.width <= 0 || p.height <= 0) return;
        auto& target = pictures[p.texture];
        const bool fresh = target.resize(device, p.width, p.height);
        const bool oversized = !p.item.layers.empty();
        if (oversized && !fresh && !p.item.animated) return;
        const float k = float(scale) * p.scale;
        JomlMatrix pose;
        pose.translate(float(p.width) / 2, float(p.height) / (oversized ? 2.0f : 1.0f), 0).scale(k, k, -k);
        if (oversized) pose.scale(1, -1, -1).translate(p.offsetX, p.offsetY, 0);
        offscreen(target, {0, 0, p.width, p.height}, !fresh, pose, p.item, p.stack, p.submit);
    }

    void prepare(const GuiRenderer::Frame& frame) {
        if (frame.resetAtlas || (frame.atlasSize && atlasScale != frame.scale)) {
            items = {};
            pictures.clear();
            atlasScale = frame.scale;
        }
        for (const auto& p : frame.pictures) if (p.item.layers.empty()) picture(p, frame.scale);
        if (frame.atlasSize) items.resize(device, frame.atlasSize, frame.atlasSize);
        const int side = 16 * frame.scale;
        for (const auto& slot : frame.slots) {
            JomlMatrix pose;
            const float k = float(side);
            pose.translate(float(slot.left) + k / 2, float(slot.top) + k / 2, 0).scale(k, -k, k);
            offscreen(items, {slot.left, frame.atlasSize - slot.top - side, side, side}, slot.clear, pose, slot.item, slot.stack);
        }
        for (const auto& p : frame.pictures) if (!p.item.layers.empty()) picture(p, frame.scale);
        for (auto it = pictures.begin(); it != pictures.end();) {
            if (!it->second.used) it = pictures.erase(it);
            else { it->second.used = false; ++it; }
        }
        for (const auto& page : a.fonts.pages()) pages[page->font + "/" + std::to_string(page->index)].glyphs = page.get();
    }
};

GuiGpu::GuiGpu(Assets assets) : impl(std::make_unique<Impl>(std::move(assets))) {}
GuiGpu::~GuiGpu() = default;

void GuiGpu::render(const GuiRenderer::Frame& frame, const gpu::TexturePtr& color, const gpu::TexturePtr& depth) {
    auto& g = *impl;
    auto& gfx = g.gfx;
    struct Saved {
        RenderContext& context;
        gpu::Slice projection, lighting, fog, globals;
        ~Saved() {
            context.projection = projection;
            context.lighting = lighting;
            context.fog = fog;
            context.globals = globals;
        }
    } saved{gfx, gfx.projection, gfx.lighting, gfx.fog, gfx.globals};
    const int w = color->width, h = color->height, scale = frame.scale;
    if (depth) g.device.clearDepth(*depth, 0);
    if (!gfx.globals.buffer) gfx.globals = gfx.uniform(Std140().ivec3(0, 0, 0).f(1).vec3({}).f(0).vec2(float(w), float(h)).i(0).i(0));
    constexpr float far = std::numeric_limits<float>::max();
    gfx.fog = gfx.uniform(Std140().vec4({}).f(far).f(far).f(far).f(far).f(far).f(far));
    g.flat = itemLight(gfx, false);
    gfx.lighting = g.block = itemLight(gfx, true);
    g.prepare(frame);
    const auto mesh = g.upload(frame.draws, false);
    if (!mesh.vertices.buffer) return;
    gfx.projection = gfx.uniform(Std140().mat4(Mat4::ortho(float(w) / float(scale), float(h) / float(scale), 1000, 11000, true)));
    const auto transforms = gfx.transforms(Mat4{}.translate(0, 0, -11000));
    auto range = [&](int begin, int end) {
        if (begin >= end) return;
        gpu::RenderPass pass(g.device, {{color.get(), {}}}, {depth.get(), {}});
        gfx.bindDefaults(pass);
        pass.setUniform("DynamicTransforms", transforms);
        for (int i = begin; i < end; ++i) {
            const auto& d = frame.draws[std::size_t(i)];
            if (!d.quads || (g.plainVignette && d.pipeline == "vignette" && blackOnly(d))) continue;
            if (d.scissor) {
                const auto& r = *d.scissor;
                const int x0 = std::clamp(r.x * scale, 0, w), y0 = std::clamp(r.y * scale, 0, h);
                const int x1 = std::clamp(r.right() * scale, x0, w), y1 = std::clamp(r.bottom() * scale, y0, h);
                pass.setScissor(x0, h - y1, x1 - x0, y1 - y0);
            } else pass.setScissor(0, 0, w, h);
            g.execute(pass, d, mesh, i);
        }
    };
    const int n = int(frame.draws.size()), split = std::clamp(frame.firstAfterBlur, 0, n);
    range(0, split);
    if (split < n) {
        if (depth) g.device.clearDepth(*depth, 0);
        if (g.a.blur) g.a.blur();
        range(split, n);
    }
}

}  // namespace mc
