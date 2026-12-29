#pragma once
#include "camera.h"
#include "sight.h"
#include "sky.h"

namespace mc {

class Terrain;
class Features;
struct Options;

struct SceneFrame {
    RenderContext& gfx;
    gpu::Texture& color;
    const gpu::Texture& depth;
    const Camera& camera;
    const SkyState* sky;
    const Sight::Fog& fog;
    Sight::Fluid fluid;
    float thunder, deltaTicks;
    int skyLight, epoch;
    const Terrain& terrain;
    const Features& features;
    const gpu::Texture& blocks;
    const gpu::Texture& lightmap;
    const Options& options;
};

class SceneLook {
public:
    virtual ~SceneLook() = default;
    const Camera* view = nullptr;  // 같은 원점에서 더 볼 방향
    const Camera* inner = nullptr; // 같은 방향의 좁은 범위
    float foregroundRadius = 0;    // 눈앞의 표시물은 원래 빛으로 그린다
    virtual bool prepare(const SceneFrame&) = 0;
    virtual const gpu::Texture& light(const SceneFrame&) = 0;
    virtual float shadowOpacity(int skyLight) const = 0;
    virtual void before(const SceneFrame&) = 0;  // 정점을 올린 뒤
    virtual void after(const SceneFrame&) = 0;   // 불투명한 물체 다음, 글자와 비치는 것 앞
};

}
