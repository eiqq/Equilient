#pragma once
// 하늘판, 노을, 해·달·별, 엔드 하늘 (바닐라 SkyRenderer)
#include "render_context.h"
#include "version.h"

namespace mc {

struct SkyState {
    enum class Box { None, Overworld, End } box = Box::Overworld;
    float sunAngle = 0, moonAngle = 0, starAngle = 0;  // 라디안
    float rainBrightness = 1, starBrightness = 0;
    Float4 sunrise{};
    int moonPhase = 0;
    Float3 color{};
#if MC >= 260400
    bool occluder = false;  // 아래쪽 하늘을 안개색으로 가린다 (visual/has_sky_occluder). 시선의 높이가 start 도에서 end 도로 내려가며 짙어진다
    float occluderStart = 0, occluderEnd = 0;
    Float4 fog{};
#else
    bool darkDisc = false;
#endif
    float endFlash = 0, endFlashX = 0, endFlashY = 0;
};

class Sky {
public:
    // uv(스프라이트 이름) -> u0, v0, u1, v1 (천체 아틀라스)
    Sky(RenderContext& context, const std::function<Float4(const std::string&)>& uv, gpu::TexturePtr celestials, gpu::TexturePtr endSky);
    void render(gpu::RenderPass& pass, const Mat4& view, const SkyState& state, bool behind = false, const Float4* horizon = nullptr) const;  // horizon: 쉐이더팩의 하늘은 모든 방향에서 돌아야 해서, 발밑까지 막힌 통을 이 색으로 먼저 두른다
     // behind: 아직 아무것도 안 그려진(깊이 0) 픽셀에만
    const bool canFollow;  // behind 로 그려도 되나. 팩의 하늘 셰이더가 깊이를 직접 적으면 안 된다

private:
    RenderContext& gfx;
    gpu::TexturePtr celestials, endSkyTexture;
    gpu::BufferPtr top, bottom, around, stars, sunrise, sun, moon, flash, endSky;
    int starQuads = 0;
    mutable const char* suffix = "";  // render 가 정한다

    void draw(gpu::RenderPass& pass, std::string_view pipeline, const gpu::BufferPtr& vertices, const Mat4& modelView, const Float4& color, int count, bool quads,
              int baseVertex = 0) const;
};

}  // namespace mc
