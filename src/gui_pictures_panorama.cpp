#include "gui_pictures.h"

#include <limits>

namespace mc {
namespace {

gpu::TexturePtr loadCube(gpu::Device& device, const Resources& resources) {
    gpu::TexturePtr cube;
    for (int layer = 0; layer < 6; ++layer) {
        auto face = GuiPictures::panoramaFace(resources, layer);
        if (!face || (cube && cube->width != face->width)) {
            // 잘못된 팩도 큐브 샘플러에 2D 뷰를 주지 않는다.
            std::uint32_t missing[256];
            for (int i = 0; i < 256; ++i) missing[i] = ((i ^ (i >> 4)) & 8) ? 0xfff800f8 : 0xff000000;
            cube = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 16, 16, 0, 1, 6);
            cube->sampler = {false, false, true, true, 1, 0};
            for (int i = 0; i < 6; ++i) device.upload(*cube, missing, 16, 16, 0, 0, 0, i);
            return cube;
        }
        if (!cube) {
            cube = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, face->width, face->height, 0, 1, 6);
            cube->sampler = {true, true, true, true, 1, 0};
        }
        device.upload(*cube, face->rgba.data(), face->width, face->height, 0, 0, 0, layer);
    }
    return cube;
}

}  // namespace

std::optional<Image> GuiPictures::panoramaFace(const Resources& resources, int layer) {
    // 팩의 옆면 번호는 +Z부터 시계 방향, Vulkan 층은 +X -X +Y -Y +Z -Z 순이다.
    if (layer < 0 || layer >= 6) return {};
    const int side = layer < 2 ? 1 + 2 * layer : layer < 4 ? 7 - layer : 2 * (layer - 4);
    const auto png = resources.read("minecraft:textures/gui/title/background/panorama_" + std::to_string(side) + ".png");
    if (!png) return {};
    auto face = Image::decode(png->data(), png->size());
    if (!face || face->width != face->height) return {};
    face->flipVertically();
    return face;
}

const std::array<Float3, 24>& GuiPictures::panoramaVertices() {
    static const auto cube = [] {
        std::array<Float3, 24> out{};
        auto dst = out.begin();
        auto corner = [](int edge, float y) -> Float3 {
            return {edge == 1 || edge == 2 ? 1.f : -1.f, y, edge < 2 ? 1.f : -1.f};
        };
        for (int i = 0; i < 4; ++i) {
            *dst++ = corner(i, -1);
            *dst++ = corner(i, 1);
            *dst++ = corner((i + 1) & 3, 1);
            *dst++ = corner((i + 1) & 3, -1);
        }
        for (float y : {-1.f, 1.f}) {
            *dst++ = {-1, y, y};
            *dst++ = {-1, y, -y};
            *dst++ = {1, y, -y};
            *dst++ = {1, y, y};
        }
        return out;
    }();
    return cube;
}

Mat4 GuiPictures::panoramaView(float yaw) {
    return JomlMatrix::rotation(0, kPi).mat4().rotateX(10 * kDegToRad).rotateY(yaw * kDegToRad);
}

Mat4 GuiPictures::panoramaProjection(int width, int height) {
    return Mat4::perspective(85, float(width) / float(height), .05f, 10);
}

void GuiPictures::panorama(GuiGraphics& g, float yaw) {
    g.live = true;
    panoramaYaw = yaw;
    spin = -yaw;
    backdropScale = -1;
}

void GuiPictures::background(GuiGraphics& g, float realtimeTicks, double speed) {
    // 로비에서는 화면 자체가 회전과 덧그림을 처리한다. 단독 메뉴만 여기서 둘 다 한다.
    panorama(g, -mth::wrapDegrees(spin + float(realtimeTicks * speed) * .1f));
    g.blit("minecraft:textures/gui/title/background/panorama_overlay.png", 0, 0, g.width(), g.height(), 0, 1, 0, 1);
}

void GuiPictures::portal(GuiGraphics& g) {
    g.live = true;
    backdropScale = g.guiScale();
}

GuiPictures::Portal GuiPictures::portalQuad(int pixelWidth, int pixelHeight) const {
    Portal p;
    if (backdropScale > 0) {
        const float x = float((pixelWidth + backdropScale - 1) / backdropScale);
        const float y = float((pixelHeight + backdropScale - 1) / backdropScale);
        p.vertices = {{{0,0,0}, {0,y,0}, {x,y,0}, {x,0,0}}};
    }
    return p;
}

void GuiPictures::drawBackground(Background& cache, const gpu::TexturePtr& color, const gpu::TexturePtr& depth) {
    const int scale = backdropScale;
    if (!scale || !color || !gfx) return;
    auto& device = gfx->device;
    const int w = color->width, h = color->height;
    const bool portalPass = scale > 0;
    const gpu::Texture* image;
    gpu::Slice vertices;
    Mat4 projection;
    struct Transforms { Mat4 view, texture; Float4 color = {1, 1, 1, 1}, offset{}; } transforms;
    if (!portalPass) {
        if (!cache.cube) cache.cube = loadCube(device, *callbacks.resources);
        if (!cache.vertices) {
            const auto& cube = panoramaVertices();
            cache.vertices = device.createBuffer(sizeof cube, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
            device.upload(*cache.vertices, 0, cube.data(), sizeof cube);
        }
        if (!cache.panorama) cache.panorama = gfx->pipeline("panorama");
        image = cache.cube.get();
        vertices = {cache.vertices->handle, 0, cache.vertices->size};
        projection = panoramaProjection(w, h);
        transforms.view = panoramaView(panoramaYaw);
    } else {
        const auto quad = portalQuad(w, h);
        if (!cache.portal) {
            cache.portal = gfx->pipeline(quad.pipeline);
            cache.sky = callbacks.texture(quad.sky);
            cache.gate = callbacks.texture(quad.gate);
        }
        image = cache.sky;
        // 사각형은 올림한 GUI 크기, 투영은 올림 전 크기를 쓴다.
        vertices = device.transient(quad.vertices.data(), sizeof quad.vertices, 16);
        projection = Mat4::ortho(float(w) / float(scale), float(h) / float(scale), 1000, 11000, true);
        transforms.view.translate(0, 0, -11000);
    }
    backdropScale = 0;
    const int quads = portalPass ? 1 : 6;
    const auto indices = device.quadIndices(quads);
    gpu::RenderPass pass(device, {{color.get(), {}}}, {depth.get(), portalPass ? std::optional<float>(0.f) : std::nullopt});
    pass.setPipeline(portalPass ? cache.portal : cache.panorama);
    pass.setUniform("Globals", gfx->globals.buffer ? gfx->globals
        : gfx->uniform(Std140().ivec3(0, 0, 0).f(1).vec3({}).f(0).vec2(float(w), float(h)).i(0).i(0)));
    pass.setUniform("Projection", device.transient(&projection, sizeof projection));
    pass.setUniform("DynamicTransforms", device.transient(&transforms, sizeof transforms));
    pass.setTexture("Sampler0", *image, image->sampler);
    if (portalPass) {
        constexpr float far = std::numeric_limits<float>::max();
        constexpr float fog[] = {0,0,0,0, far,far,far,far, far,far,0,0};
        pass.setUniform("Fog", device.transient(fog, sizeof fog));
        pass.setTexture("Sampler1", *cache.gate, cache.gate->sampler);
    }
    pass.setVertexBuffer(0, vertices);
    pass.setIndexBuffer(indices);
    pass.drawIndexed(6 * quads);
}

}  // namespace mc
