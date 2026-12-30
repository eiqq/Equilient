#pragma once
// F3+B, F3+G. 불투명 선, 점, 반투명 선, 앞에 보이는 선을 구분한다.
#include "camera.h"
#include "debug_shapes.h"
#include "features.h"
#include "font.h"
#include "gizmos_data.h"

namespace mc {

class Game;
class ModelDrawer;
class DebugScreen;
struct Box;
struct Entity;
struct EntityView;
struct Dimension;

class Gizmos {
public:
    explicit Gizmos(gpu::Device& device) : lines(device), points(device) {}
    DebugShapes shapes;
    bool onTop = false;  // 이 뒤에 넣는 선, 상자, 면은 벽에 가려지지 않는다 (GizmoProperties.setAlwaysOnTop). begin 이 끈다
    // borders는 F3+G가 켜진 경우에만 &world.dimension(). watched는 game.cameraEntity().
    void begin(const Camera& camera, const Entity* watched, bool firstPerson, bool hitboxes, const Dimension* borders);
    // EntityScene의 visible을 통과한 직후에만. view는 자기 몸의 자세에 쓴다.
    void entity(const Game& game, const Entity& e, float partial, const EntityView* view = nullptr);
    void level(const Game& game, ModelDrawer& drawer, const DebugScreen& debug, double seconds);
    void line(const Double3& a, const Double3& b, std::uint32_t argb, float width = 3);  // Gizmos.line 의 기본 굵기
    void cuboid(const Box& box, std::uint32_t argb, bool filled = false, bool coloredEdges = false, float width = 2.5f);
    void quad(const Double3& a, const Double3& b, const Double3& c, const Double3& d, std::uint32_t argb);
    void label(ModelDrawer& drawer, const Double3& pos, const std::string& text, std::uint32_t argb = 0xffffffff, float scale = 0.32f, bool top = false);
    void label(ModelDrawer& drawer, const Double3& pos, int value, std::uint32_t argb = 0xffffffff, float scale = 0.32f, bool top = false);
    void label(ModelDrawer& drawer, const Double3& pos, const PreparedText& text, std::uint32_t argb, float scale, bool top);
    // 세계에 세운 그림. pos 는 가운데. facing: 바라보는 쪽 (Direction), 음수면 카메라를 본다. 앞에서만 보인다 (애드온의 w:image)
    void image(ModelDrawer& drawer, const Double3& pos, int facing, float width, float height, const float (&uv)[4], const std::string& id);
    void prepare();
    // Opaque를 마친 뒤와 ShapeOutlines 직후(Clear). drawTop은 OnTop을 마친 뒤 패스 밖에서.
    void draw(Features::Stage stage, gpu::RenderPass& pass, RenderContext& gfx) const;
    bool empty(Features::Stage stage) const { return !active || (lines.empty(stage) && points.empty(stage)); }
    void drawTop(RenderContext& gfx, const gpu::Texture& color, const gpu::Texture& worldDepth, const gpu::Texture& lightmap, bool keepDepth);
    template<class F> void inspect(F visit) const {
        if (active) lines.inspect(visit), points.inspect(visit);
    }

private:
    Features lines, points;
    gpu::TexturePtr depth;
    Double3 eye{};
    Quat rotation;
    Mat4 viewMatrix;
    const Entity* hidden = nullptr;
    bool active = false, boxes = false;
    std::vector<std::uint8_t> *opaque = nullptr, *dots = nullptr, *faintLines = nullptr, *quads[2]{}, *frontLines = nullptr, *frontQuads = nullptr;
    std::vector<PreparedText> levels;
    struct LightFace { Double3 p[4]; std::uint32_t color; };
    struct LightEdge { Double3 from, to; std::uint32_t color; };
    std::vector<LightFace> lightFaces;
    std::vector<LightEdge> lightEdges;
    int lightEpoch = -1;
    double lightTime = -1;
    void lightSections(const Game& game, const Double3& center);

    void activate();
    void borders(const Double3& center, const Dimension& dim);
};

}  // namespace mc
