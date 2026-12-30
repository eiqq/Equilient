#pragma once
#include "camera.h"
#include "sight.h"
#include "sky.h"

namespace mc {

class Terrain;
class Features;
struct Options;
class Game;
class Interaction;
class SceneLook;

struct SceneSource {
    virtual ~SceneSource() = default;
    virtual SceneLook* update(int width, int height, const Game&, const Options&, const std::filesystem::path& data, std::string& notice) = 0;
};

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
    double seconds = 0;
    float partial = 0, brightness = 0;
    const Interaction* interaction = nullptr;
};

class SceneLook {
public:
    virtual ~SceneLook() = default;
    const Camera* view = nullptr;  // 같은 원점에서 더 볼 방향
    const Camera* inner = nullptr; // 같은 방향의 좁은 범위
    float foregroundRadius = 0;    // 눈앞의 표시물은 원래 빛으로 그린다
    bool separate = true, sorted = false, programs = false, states = false, hand = false, customSky = false;
    // late: 팩의 마지막 단계가 게임의 화면을 읽지 않는다. 팩이 맡지 않은 것(글자, 이름표, 테두리, 지도, 서버의 디스플레이 HUD)은 그 위에 게임의 셰이더로 그린다
    enum HandPart { Whole, SolidHand, ClearHand } handPart = Whole;
    bool splitHand = false;
    bool late = false, rest = false, left = false;  // rest: 지금이 그 차례다. left: 손에 그런 것이 있었다
    virtual bool owns(std::string_view, std::string_view) const { return false; }
    virtual void resize(int, int) {}
    virtual bool bind(gpu::RenderPass&, std::string_view, std::string_view, int = 0) { return false; }
    virtual int material(std::string_view, int, std::string_view = {}) const { return 0; }
    virtual void translucent(const SceneFrame&) {}
    virtual void finish(const SceneFrame&) {}
    virtual bool prepare(const SceneFrame&) = 0;
    virtual const gpu::Texture& light(const SceneFrame&) = 0;
    virtual float shadowOpacity(int skyLight) const = 0;
    virtual void before(const SceneFrame&) = 0;  // 정점을 올린 뒤
    virtual void after(const SceneFrame&) = 0;   // 불투명한 물체 다음, 글자와 비치는 것 앞
};

}
