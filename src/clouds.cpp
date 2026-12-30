#include "clouds.h"
#include "scene_look.h"

#include "image.h"

#include <climits>

namespace mc {
namespace {
int floorMod(int a, int n) { return (a % n + n) % n; }
}

Clouds::Clouds(RenderContext& context, const Resources& resources) : gfx(context) {
#if MC < 260400
    for (const std::string n : {"oit_clouds_", "oit_flat_clouds_"})
        gfx.derive(n + "bounds_only", "minecraft:pipeline/" + n + "depth_bounds", [](gpu::PipelineInfo& i) { i.targets[0].blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT; });
#endif
    const auto png = resources.read("minecraft:textures/environment/clouds.png");
    const auto image = png ? Image::decode(png->data(), png->size()) : std::nullopt;
    if (!image) return;
    width = image->width, height = image->height;
    auto empty = [&](int x, int y) { return x >= width || image->rgba[std::size_t(y * width + x) * 4 + 3] < 10; };
    cells.resize(std::size_t(width) * std::size_t(height));
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
            if (!empty(x, y))  // 동서 이웃을 세로 크기로 나누는 것은 바닐라 그대로다
                cells[std::size_t(y * width + x)] = std::uint8_t(0x10 | empty(x, floorMod(y - 1, height)) << 3 | empty(floorMod(x + 1, height), y) << 2 |
                                                                 empty(x, floorMod(y + 1, height)) << 1 | int(empty(floorMod(x - 1, height), y)));
}

void Clouds::build(std::vector<std::int8_t>& out, Position position, int cellX, int cellZ, bool fancy, int radius) const {
    enum { Down, Up, North, South, West, East };
    auto face = [&](int x, int z, int direction, int flags) {
        out.push_back(std::int8_t(x >> 1));
        out.push_back(std::int8_t(z >> 1));
        out.push_back(std::int8_t(direction | flags | (x & 1) << 7 | (z & 1) << 6));
    };
    std::vector<int> columns(std::size_t(radius * 2 + 1)), rows(columns.size());  // 9만 칸마다 나머지를 셈하지 않게
    for (int i = -radius; i <= radius; i++) columns[std::size_t(i + radius)] = floorMod(cellX + i, width), rows[std::size_t(i + radius)] = floorMod(cellZ + i, height) * width;
    auto cell = [&](int x, int z) {
        const int c = cells[std::size_t(rows[std::size_t(z + radius)] + columns[std::size_t(x + radius)])];
        if (!c) return;
        if (!fancy) return face(x, z, Down, 32);
        if (position != Below) face(x, z, Up, 0);
        if (position != Above) face(x, z, Down, 0);
        if (c & 8 && z > 0) face(x, z, North, 0);
        if (c & 2 && z < 0) face(x, z, South, 0);
        if (c & 1 && x > 0) face(x, z, West, 0);
        if (c & 4 && x < 0) face(x, z, East, 0);
        if (std::abs(x) <= 1 && std::abs(z) <= 1)
            for (int d = 0; d < 6; d++) face(x, z, d, 16);
    };
    for (int ring = 0; ring <= 2 * radius; ring++)
        for (int x = -ring; x <= ring; x++) {
            const int z = ring - std::abs(x);
            if (z < 0 || z > radius || x * x + z * z > radius * radius) continue;
            if (z != 0) cell(x, -z);
            cell(x, z);
        }
}

void Clouds::prepare(const Float4& color, bool fancy, float bottomY, int range, double x, double y, double z, std::int64_t gameTime, float partial) {
    quads = cells.empty() ? 0 : quads;
    if (cells.empty()) return;
    const int radius = int(std::ceil(float(range * 16) / 12.0f));
    const float bottom = float(bottomY - y), top = bottom + 4;
    base = bottom, reach = float(radius + 2) * 12;
    const Position position = top < 0 ? Above : bottom > 0 ? Below : Inside;
    const float offset = float(gameTime % (width * 400ll)) + partial;
    double cloudX = x + double(offset * 0.030000001f), cloudZ = z + double(3.96f);
    const double w = width * 12.0, h = height * 12.0;
    cloudX -= mth::floor(cloudX / w) * w;
    cloudZ -= mth::floor(cloudZ / h) * h;
    const int cellX = mth::floor(cloudX / 12.0), cellZ = mth::floor(cloudZ / 12.0);
    if (cellX != lastX || cellZ != lastZ || position != lastPosition || fancy != fancyNow || radius != lastRange) {
        lastX = cellX, lastZ = cellZ, lastPosition = position, fancyNow = fancy, lastRange = radius;
        data.clear();
        build(data, position, cellX, cellZ, fancy, radius);
        quads = int(data.size() / 3);
        if (quads) {
            if (!faces || faces->size < data.size()) faces = gfx.device.createBuffer(data.size() * 5 / 4, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT);  // 12칸마다 새로 잡지 않게 넉넉히
            gfx.device.upload(*faces, 0, data.data(), data.size());
            gfx.device.quadIndices(quads);
        }
    }
    info = gfx.uniform(Std140().vec4(color).vec3({-float(cloudX - cellX * 12.0), bottom, -float(cloudZ - cellZ * 12.0)}).vec3({12, 4, 12}));
}

void Clouds::draw(gpu::RenderPass& pass, const Mat4& view, const char* oit) const {
    if (!quads) return;
    const std::string name = fancyNow ? "clouds" : "flat_clouds";
    if (!gfx.scene || oit || !gfx.scene->bind(pass,"clouds",name))
        pass.setPipeline(gfx.pipeline(oit ? "oit_" + name + "_" + oit : name));
    gfx.bindDefaults(pass);
    pass.setUniform("DynamicTransforms", gfx.transforms(view));
    pass.setUniform("CloudInfo", info);
    pass.setUniform("CloudFaces", {faces->handle, 0, faces->size});
    pass.setIndexBuffer(gfx.device.quadIndices(quads));
    pass.drawIndexed(quads * 6);
}

}  // namespace mc
