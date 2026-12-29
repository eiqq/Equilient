#pragma once
// 비와 눈(WeatherEffectRenderer), 월드 경계의 벽(WorldBorderRenderer)
#include "camera.h"
#include "textures.h"
#include "vertices.h"
#include "world.h"
#include "world_border.h"

namespace mc {

namespace climate {
float temperature(float base, bool frozen, BlockPos p, int seaLevel);
float biomeNoise(double x, double z);
}

class RainAndSnow {
public:
    RainAndSnow(RenderContext& context, Textures& textures) : gfx(context), textures(textures) {}
    // 렌더패스 밖에서. radius 는 설정의 weatherRadius (기본 10)
    void prepare(const World& world, const Registries& registries, const Camera& camera, std::int64_t gameTime, float partial,
                 float rainLevel, int radius = 10, int seaLevel = 63);
    bool empty() const { return rain + snow == 0; }
    void draw(gpu::RenderPass& pass, const Mat4& view, const gpu::Texture& lightmap, const char* oit = nullptr) const;  // oit: 개선된 투명도의 단계

private:
    RenderContext& gfx;
    Textures& textures;
    gpu::Slice vertices, indices;
    int rain = 0, snow = 0;
    Vertices rains, snows;
    const LoadedTexture* precipitation[2]{};
    struct Column { int x = 0, y = 0, z = 0, biome = -1, sea = 0; std::uint8_t kind = 0; };
    std::vector<Column> columns;
    const World* seen = nullptr;        // columns 를 셈한 월드와 그때의 biomeChanges
    std::uint32_t seenChanges = 0;
    const Nbt* first = nullptr;
};

class WorldBorderRenderer {
public:
    // 팩을 직접 넘기면 초기화 중 GPU에서 원본을 한 번 읽어 올 필요도 없다.
    WorldBorderRenderer(RenderContext& context, Textures& textures, const Resources* resources = nullptr);
    static std::vector<Image> mipmaps(Image source);
    void prepare(const WorldBorder& border, const Camera& camera, float partial, double renderDistance, double depthFar, double seconds);  // 렌더패스 밖에서
    bool empty() const { return order.empty(); }
    void draw(gpu::RenderPass& pass, const char* oit = nullptr) const;

private:
    RenderContext& gfx;
    gpu::Slice vertices, transform, indices;
    LoadedTexture forcefield;
    Vertices walls;
    std::vector<int> order;  // 그릴 벽(남 서 북 동), 가까운 것부터
};

}  // namespace mc
