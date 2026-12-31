#include "weather.h"
#include "scene_look.h"

#include "random.h"
#include "vertices.h"

#include <algorithm>

namespace mc {
namespace {

enum Fall : std::uint8_t { None, Rain, Snow };

struct Simplex2 {
    std::uint8_t p[256];
    void init(LegacyRandom& r) {
        // 오프셋을 버려도 순열 전에 난수 셋을 쓴다.
        for (int i = 0; i < 3; ++i) r.nextDouble();
        for (int i = 0; i < 256; ++i) p[i] = std::uint8_t(i);
        for (int i = 0; i < 256; ++i) std::swap(p[i], p[i + r.nextInt(256 - i)]);
    }
    float at(double x, double z) const {
        static const double root = std::sqrt(3.0), g = (3.0 - root) / 6.0;
        const double s = (x + z) * (0.5 * (root - 1.0));
        const int i = mth::floor(x + s), j = mth::floor(z + s);
        const double t = (i + j) * g;
        x -= i - t;
        z -= j - t;
        const auto corner = [&](int a, int b) {
            const double u = x - a + (a + b) * g, v = z - b + (a + b) * g;
            double r = 0.5 - u*u - v*v;
            if (r < 0) return 0.0;
            const int k = p[(i + a + p[(j + b) & 255]) & 255] % 12;
            const double dx = k >= 8 ? 0 : (k & 1) ? -u : u;
            const double dz = k < 4 ? ((k & 2) ? -v : v) : k < 8 ? 0 : (k & 1) ? -v : v;
            r *= r;
            return r*r * (dx + dz);
        };
        return float(70.0 * (corner(0,0) + corner(x > z, x <= z) + corner(1,1)));
    }
};

struct BiomeNoise {
    Simplex2 height, info, ice[3];
    BiomeNoise() {
        LegacyRandom r(1234);
        height.init(r);
        r.setSeed(2345);
        info.init(r);
        r.setSeed(3456);
        for (auto& layer : ice) layer.init(r);
    }
};
const BiomeNoise& noise() { static const BiomeNoise n; return n; }

}  // namespace

float climate::biomeNoise(double x, double z) { return noise().info.at(x, z); }

float climate::temperature(float base, bool frozen, BlockPos p, int seaLevel) {
    if (frozen) {
        const auto& n = noise();
        const double u = p.x * 0.05, v = p.z * 0.05;
        const float ice = n.ice[0].at(u,v) * 0.14285715f + n.ice[1].at(u*0.5,v*0.5) * 0.2857143f + n.ice[2].at(u*0.25,v*0.25) * 0.5714286f;
        if (double(ice * 7.f) + n.info.at(p.x*0.2, p.z*0.2) < 0.3 && n.info.at(p.x*0.09, p.z*0.09) < 0.8) base = 0.2f;
    }
    const int line = int(unsigned(seaLevel) + 17u);
    if (p.y <= line) return base;
    const float h = noise().height.at(float(p.x) / 8, float(p.z) / 8) * 8;
    return base - (h + float(p.y) - float(line)) * 0.05f / 40.f;
}

void RainAndSnow::prepare(const World& world, const Registries& registries, const Camera& camera, std::int64_t gameTime, float partial, float rainLevel, int radius, int seaLevel) {
    rain = snow = 0;
    if (rainLevel <= 0 || radius <= 0) return;
    const Double3& eye = camera.position;
    const int cx = mth::floor(eye[0]), cy = mth::floor(eye[1]), cz = mth::floor(eye[2]);
    rains.data.clear();
    snows.data.clear();
    static const std::string key = "minecraft:worldgen/biome";
    if (const auto* b = registries.value(key, 0); b != first || columns.empty()) {
        first = b;
        columns.assign(1024, {});
    }
    const bool settled = seen == &world && seenChanges == world.biomeChanges;
    seen = &world, seenChanges = world.biomeChanges;
    LegacyRandom random(0);
    const int wrapped = int(gameTime & 131071);
    for (int z = cz - radius; z <= cz + radius; z++)
        for (int x = cx - radius; x <= cx + radius; x++) {
            const int ground = world.rainHeight(x, z), y0 = std::max(cy - radius, ground), y1 = std::max(cy + radius, ground);
            if (y0 == y1) continue;
            // 범위가 한 칸 움직여도 새로 들어온 열만 기온을 계산한다.
            auto& col = columns[std::size_t((x & 31) + (z & 31) * 32)];
            const bool here = col.biome >= 0 && col.x == x && col.y == cy && col.z == z && col.sea == seaLevel;
            const int index = here && settled ? col.biome : world.biome(x, cy, z);  // 바이옴 찾기가 무겁다. 청크가 그대로면 답도 그대로다
            if (!here || col.biome != index) {
                col = {x, cy, z, index, seaLevel, None};
                if (const Nbt* b = registries.value(key, index); b && b->i32("has_precipitation")) {
                    const auto* mod = b->find("temperature_modifier");
                    const float temp = climate::temperature(float(b->number("temperature")), mod && mod->text == "frozen", {x, cy, z}, seaLevel);
                    col.kind = temp >= 0.15f ? Rain : Snow;
                }
            }
            const auto fall = col.kind;
            if (fall == Fall::None) continue;
            const auto mul = [](int a, int b) { return int(std::uint32_t(a) * std::uint32_t(b)); };
            const auto add = [](int a, int b) { return int(std::uint32_t(a) + std::uint32_t(b)); };
            const int fromX = add(mul(mul(x, x), 3121), mul(x, 45238971)), fromZ = add(mul(mul(z, z), 418711), mul(z, 13761));
            random.setSeed(fromX ^ fromZ);
            const int ly = std::max(cy, ground);
            int block = world.blockLight(x, ly, z), sky = world.skyLight(x, ly, z);
            float u, v;
            if (fall == Fall::Rain) {
                const float speed = 3.0f + random.nextFloat();
                u = 0;
                v = std::fmod(-(float(wrapped + (add(fromX, fromZ) & 255)) + partial) / 32.0f * speed, 32.0f);
            } else {
                const float time = float(wrapped) + partial;
                const double a = random.nextDouble();
                u = float(a + time * 0.01f * float(random.nextGaussian()));
                const double b = random.nextDouble();
                v = -(float(gameTime & 511) + partial) / 512.0f + float(b + time * float(random.nextGaussian()) * 0.001f);
                block = (block * 3 + 15) / 4, sky = (sky * 3 + 15) / 4;
            }
            const int light = block << 4 | sky << 20;
            const float rx = float(x + 0.5 - eye[0]), rz = float(z + 0.5 - eye[2]), dx = float(x - cx), dz = float(z - cz), distance = std::sqrt(dx * dx + dz * dz);
            const float alpha = mth::lerp(std::min((rx * rx + rz * rz) / float(radius * radius), 1.0f), fall == Fall::Rain ? 1.0f : 0.8f, 0.5f) * rainLevel;
            const std::uint32_t color = std::uint32_t(mth::floor(alpha * 255)) << 24 | 0xFFFFFF;
            const float hx = -dz / distance / 2, hz = dx / distance / 2, top = float(y1 - eye[1]), bottom = float(y0 - eye[1]);
            const float v0 = float(y0) * 0.25f + v, v1 = float(y1) * 0.25f + v;
            Vertices& out = fall == Fall::Rain ? rains : snows;
            // DefaultVertexFormat.PARTICLE: 위치, UV0, 색, 빛
            out.at(rx - hx, top, rz - hz).uv(u, v0).color(color).light(light);
            out.at(rx + hx, top, rz + hz).uv(u + 1, v0).color(color).light(light);
            out.at(rx + hx, bottom, rz + hz).uv(u + 1, v1).color(color).light(light);
            out.at(rx - hx, bottom, rz - hz).uv(u, v1).color(color).light(light);
            (fall == Fall::Rain ? rain : snow)++;
        }
    if (rain + snow == 0) return;
    if (snow) rains.raw(snows.data.data(), snows.data.size());
    vertices = rains.transient(gfx.device);
    indices = gfx.device.quadIndices(rain + snow);
    if (rain && !precipitation[0]) precipitation[0] = &textures.get("minecraft:textures/environment/rain.png");
    if (snow && !precipitation[1]) precipitation[1] = &textures.get("minecraft:textures/environment/snow.png");
}

void RainAndSnow::draw(gpu::RenderPass& pass, const Mat4& view, const gpu::Texture& lightmap, const char* oit) const {
    if (rain + snow == 0) return;
    if (!gfx.scene || oit || !gfx.scene->bind(pass,"weather","weather"))
        pass.setPipeline(gfx.pipeline(oit ? "oit_weather_" + std::string(oit) : "weather"));
    gfx.bindDefaults(pass);
    pass.setUniform("DynamicTransforms", gfx.transforms(view));
    pass.setTexture("Sampler2", lightmap, {true, true, false, false, 1, 0});
    pass.setIndexBuffer(indices);
    pass.setVertexBuffer(0, vertices);
    for (const bool isRain : {true, false}) {
        const int count = isRain ? rain : snow;
        if (!count) continue;
        const auto& t = *precipitation[isRain ? 0 : 1];
        pass.setTexture("Sampler0", *t.texture, t.sampler);
        pass.drawIndexed(count * 6, 1, isRain ? 0 : rain * 6);
    }
}

namespace {
struct Transfer {
    int linear[256];
    std::uint8_t srgb[1024];
    Transfer() {
        for (int i = 0; i < 256; i++) {
            float x = float(i) / 255, t = x < 0.04045f ? x / 12.92f : float(std::pow((x + 0.055) / 1.055, 2.4));
            linear[i] = int(double(t * 1023) + 0.5);
        }
        for (int i = 0; i < 1024; i++) {
            float x = float(i) / 1023, t = x < 0.0031308f ? x * 12.92f : float(1.055 * std::pow(double(x), 1.0 / 2.4) - 0.055);
            srgb[i] = std::uint8_t(int(double(t * 255) + 0.5));
        }
    }
};

// 투명한 자리도 보간에 쓰인다. 거리 동점일 때 세로로 먼저 훑은 색이 이긴다.
bool fillBorder(Image& im) {
    const int w = im.width, h = im.height;
    auto pixel = [&](int i) { return &im.rgba[std::size_t(i)*4]; };
    bool empty = false;
    for (int i = 0; i < w*h && !empty; ++i) empty = pixel(i)[3] == 0;
    if (!empty) return false;
    std::vector<int> queue;
    std::vector<std::uint8_t> seen(std::size_t(w)*h);
    auto visit = [&](int i, auto use) {
        if (i%w+1 < w) use(i+1);
        if (i%w) use(i-1);
        if (i+w < w*h) use(i+w);
        if (i >= w) use(i-w);
    };
    for (int x = 0; x < w; ++x) for (int i = x; i < w*h; i += w) {
        if (!pixel(i)[3]) continue;
        seen[i] = 1;
        bool edge = false;
        visit(i, [&](int j) { if (!pixel(j)[3]) edge = true; });
        if (edge) queue.push_back(i);
    }
    if (queue.empty()) std::fill(im.rgba.begin(), im.rgba.end(), std::uint8_t(0));
    for (std::size_t k = 0; k < queue.size(); ++k) {
        const int i = queue[k];
        visit(i, [&](int j) {
            if (seen[j]) return;
            seen[j] = 1;
            std::copy_n(pixel(i), 3, pixel(j));
            queue.push_back(j);
        });
    }
    return true;
}

float coverage(const Image& im, float scale) {
    float alpha[256];
    for (int i = 0; i < 256; ++i) alpha[i] = std::min(1.f, float(i)/255 * scale);
    float sum = 0;
    for (int y = 1; y < im.height; ++y) for (int x = 1; x < im.width; ++x) {
        const auto* p = &im.rgba[(std::size_t(y-1)*im.width+x-1)*4+3];
        const float a = alpha[p[0]], b = alpha[p[4]], c = alpha[p[im.width*4]], d = alpha[p[im.width*4+4]];
        int n = 0;
        for (int v = 0; v < 4; ++v) for (int u = 0; u < 4; ++u) {
            const float s = (float(u)+0.5f)/4, t = (float(v)+0.5f)/4;
            if (a*(1-s)*(1-t)+b*s*(1-t)+c*(1-s)*t+d*s*t > 0.5f) ++n;
        }
        sum += float(n)/16;
    }
    return sum / float((im.width-1)*(im.height-1));
}
}  // namespace

std::vector<Image> WorldBorderRenderer::mipmaps(Image source) {
    static const Transfer lut;
    int levels = 0;
    while (levels < 4 && !((source.width | source.height) & (1 << levels))) ++levels;
    const bool cutout = fillBorder(source);
    const float target = cutout && levels ? coverage(source, 1) : 0;
    std::vector<Image> images;
    images.reserve(std::size_t(levels)+1);
    images.push_back(std::move(source));
    for (int i = 0; i < levels; ++i) {
        const auto& src = images.back();
        const int w = src.width/2, h = src.height/2, stride = src.width*4;
        Image next{w,h,std::vector<std::uint8_t>(std::size_t(w)*h*4)};
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const auto* p = &src.rgba[std::size_t(y*stride*2+x*8)];
            auto* dst = &next.rgba[(std::size_t(y)*w+x)*4];
            for (int k = 0; k < 3; ++k) dst[k] = lut.srgb[(lut.linear[p[k]]+lut.linear[p[4+k]]+lut.linear[p[stride+k]]+lut.linear[p[stride+4+k]])/4];
            dst[3] = std::uint8_t((p[3]+p[7]+p[stride+3]+p[stride+7])/4);
        }
        if (cutout) {
            float lo = 0, hi = 4, scale = 1, best = 1, error = 2;
            for (int j = 0; j < 5; ++j) {
                float a = coverage(next, scale), diff = std::abs(a-target);
                if (diff < error) best = scale, error = diff;
                if (a < target) lo = scale;
                else if (a > target) hi = scale;
                else break;
                scale = (lo+hi)*0.5f;
            }
            for (std::size_t k = 3; k < next.rgba.size(); k += 4)
                next.rgba[k] = std::uint8_t(std::min(1.f, float(next.rgba[k])/255*best + 0.025f)*255);
        }
        images.push_back(std::move(next));
    }
    return images;
}

LoadedTexture loadBorderTexture(gpu::Device& device, Textures& textures, const Resources* resources) {
    static const std::string name = "minecraft:textures/misc/forcefield.png";
    std::optional<Image> image;
    gpu::SamplerInfo s{true,false,true,true,1,1000};
    if (resources) {
        if (const auto png = resources->read(name)) image = Image::decode(png->data(),png->size());
        try {
            if (const auto meta = resources->readMeta(name)) {
                const auto json = Json::first(*meta);
                if (const auto* t = json.find("texture")) {
                    s.linearMag = t->boolean("blur",false);
                    s.repeatU = s.repeatV = !t->boolean("clamp",false);
                }
            }
        } catch (const JsonError&) {}
    }
    if (!image) {
        // 이전 생성자 호출과 누락 그림도 같은 밉을 갖는다. 프레임 도중에는 GPU를 기다리지 않는다.
        const auto& base = textures.get(name);
        image = Image{base.texture->width,base.texture->height,device.read(*base.texture)};
        s.linearMag = base.sampler.linearMag;
        s.repeatU = base.sampler.repeatU;
        s.repeatV = base.sampler.repeatV;
    }
    auto mips = WorldBorderRenderer::mipmaps(std::move(*image));
    auto tex = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM,mips[0].width,mips[0].height,0,int(mips.size()));
    for (int i = 0; i < int(mips.size()); ++i) {
        const auto& m = mips[i];
        device.upload(*tex,m.rgba.data(),m.width,m.height,0,0,i);
    }
    tex->sampler = s;
    return {std::move(tex),s};
}

WorldBorderRenderer::WorldBorderRenderer(RenderContext& context, Textures& textures, const Resources* resources)
    : gfx(context), forcefield(loadBorderTexture(context.device,textures,resources)) {}

void WorldBorderRenderer::prepare(const WorldBorder& border, const Camera& camera, float partial, double far, double depthFar, double seconds) {
    order.clear();
    const auto [west, east, north, south] = border.edges(partial);
    const double x = camera.position[0], y = camera.position[1], z = camera.position[2];
    const bool deepInside = x < east - far && x > west + far && z < south - far && z > north + far;
    if (deepInside || x < west - far || x > east + far || z < north - far || z > south + far) return;
    const double nearest = std::min({x - west, east - x, z - north, south - z});
    const double alpha = std::clamp(std::pow(1 - nearest / far, 4.0), 0.0, 1.0);
    if (alpha <= 0) return;
    constexpr double kInset = 0.01;
    const double bx0 = west + kInset, bx1 = east - kInset, bz0 = north + kInset, bz1 = south - kInset;
    const double z0 = std::max(std::floor(z - far), bz0), z1 = std::min(std::ceil(z + far), bz1), x0 = std::max(std::floor(x - far), bx0), x1 = std::min(std::ceil(x + far), bx1);
    const float uz = float(mth::floor(z0) & 1) * 0.5f, uzEnd = float(z1 - z0) / 2 + uz, ux = float(mth::floor(x0) & 1) * 0.5f, uxEnd = float(x1 - x0) / 2 + ux;
    const float h = float(depthFar), v0 = float(-(y * 0.5 - std::floor(y * 0.5))), v1 = v0 + h;
    walls.data.clear();
    auto wall = [&](float ax, float az, float bx, float bz, float ua, float ub) {
        walls.at(ax, -h, az).uv(ua, v1).at(bx, -h, bz).uv(ub, v1).at(bx, h, bz).uv(ub, v0).at(ax, h, az).uv(ua, v0);
    };
    wall(0, float(bz1 - z0), float(x1 - x0), float(bz1 - z0), ux, uxEnd);
    wall(0, 0, 0, float(z1 - z0), uz, uzEnd);
    wall(float(x1 - x0), 0, 0, 0, ux, uxEnd);
    wall(float(bx1 - x0), float(z1 - z0), float(bx1 - x0), 0, uz, uzEnd);
    vertices = walls.transient(gfx.device);
    indices = gfx.device.quadIndices(4);
    const int tint = border.color();
    const float slide = float(std::fmod(seconds, 3.0) / 3.0);
    transform = gfx.transforms(camera.view, {float(tint >> 16 & 255) / 255, float(tint >> 8 & 255) / 255, float(tint & 255) / 255, float(alpha)}, Mat4().translate(slide, slide, 0),
                               {float(x0 - x), float(-y), float(z0 - z)});
    std::pair<double, int> sides[] = {{z - north, 2}, {south - z, 0}, {x - west, 1}, {east - x, 3}};
    for (int i = 1; i < 4; ++i)
        for (int j = i; j && sides[j-1].first > sides[j].first; --j) std::swap(sides[j-1],sides[j]);
    for (const auto& [distance, side] : sides)
        if (distance < far) order.push_back(side);
}

void WorldBorderRenderer::draw(gpu::RenderPass& pass, const char* oit) const {
    if (order.empty()) return;
    pass.setPipeline(gfx.pipeline(oit ? "oit_world_border_" + std::string(oit) : "world_border"));
    gfx.bindDefaults(pass);
    pass.setUniform("DynamicTransforms", transform);
    pass.setTexture("Sampler0", *forcefield.texture, forcefield.sampler);
    pass.setIndexBuffer(indices);
    pass.setVertexBuffer(0, vertices);
    for (const int side : order) pass.drawIndexed(6, 1, side * 6);
}

}  // namespace mc
