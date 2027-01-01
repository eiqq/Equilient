#pragma once
// 한 프레임을 바닐라 순서대로 그린다 (GameRenderer.render, LevelRenderer.render, LevelExtractor)
#include "clouds.h"
#include "first_person.h"
#include "gizmos.h"
#include "game.h"
#include "gui.h"
#include "maps.h"
#include "mesh_bank.h"
#include "model_drawer.h"
#include "options.h"
#include "post.h"
#include "sky.h"
#include "terrain.h"
#include "third_person.h"
#include "transient_blocks.h"
#include "weather.h"

namespace mc {

class EntityScene;
class DebugScreen;
class SceneLook;
struct SceneSource;

// 팩에서 읽은 것. 팩과 그것에 닿는 설정이 그대로면 세계가 바뀌어도 이어 쓴다 (바닐라도 접속할 때마다 다시 읽지 않는다)
struct Baked {
    using Packs = std::vector<std::shared_ptr<Pack>>;
    // data: 프로젝트의 data 폴더. natives: freetype.dll 이 있는 폴더
    Baked(gpu::Device& device, const ShaderCompiler& compiler, Packs, const Options&, const std::filesystem::path& data, const std::filesystem::path& natives);
    bool fits(const Packs& p, const Options& o) const { return p == packs && key(o) == made; }

    const Packs packs;
    const Resources resources;
    RenderContext gfx;
    PostEffects post;
    Atlases atlases;
    Models models;
    BlockModels blockModels;
    Language language;
    FontManager fonts;
    std::int64_t animated = 0;  // 뒤 세션의 그림(WorldView::Peek)이 움직이는 그림을 마지막으로 넘긴 때. 같은 팩을 쓰는 세션이 여럿일 수 있다

private:
    using Key = std::tuple<int, int, std::string, bool, bool>;
    static Key key(const Options& options);
    const Key made;
};

class Renderer {
public:
    // aside: 앞의 화면 곁에서 작게 그리는 것 (WorldView::Peek). 쉐이더팩과 후처리가 없다. 후처리의 중간 그림은 팩마다 한 벌이라, 크기가 다른 둘이 번갈아 쓰면 그때마다 다시 만든다
    Renderer(std::shared_ptr<Baked> baked, Game& game, const Options& options, const std::filesystem::path& data, bool aside = false);
    ~Renderer();

    void updateLook(int w, int h, std::string& notice);
    void tick(bool textures = true);  // 게임이 한 틱 간 다음에. 렌더패스 밖에서. textures: 움직이는 그림도 한 틱 보낸다
    // 월드를 color, depth 에 그린다. seconds 는 켠 뒤로 흐른 실제 시간
    void render(World& world, const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Sight::Timing::Result& time, double seconds);

    // 월드 위에 2D 화면을 그린다. draw 가 GuiGraphics 에 채워 넣는다
    // draw 가 비면 지난번에 만든 화면을 또 그린다. 돌려주는 값: 프레임마다 다시 만들어야 하는가
    bool renderGui(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const std::function<void(GuiGraphics&)>& draw);
    bool guiSame(const std::function<void(GuiGraphics&)>& draw);  // 검사용: 지금 새로 만들어도 지난번 것과 같은가
    static int guiScale(int width, int height, const Options& options);  // Window.calculateScale

    void reloadTerrain() { viewDistance = -1; }  // 지형을 처음부터 다시 만든다 (F3+A)
    bool steady = false;  // 영상을 찍는다: 새 구역이 서서히 나타나지 않는다
    bool busy() const { return terrain && terrain->busy(); }
    bool ready(int x, int y, int z) const { return terrain && terrain->compiled(x, y, z); }  // 이 블록이 있는 구역을 그릴 준비가 됐나
    Terrain::Stats terrainStats() { return terrain ? terrain->stats() : Terrain::Stats{}; }
    int drawnSections = 0;  // F3 이 볼 때만 센다 (Terrain::drawn)
#if MC >= 260400
    std::vector<std::pair<bool, std::uint32_t>> terrainColumns() const { return terrain ? terrain->columns(game.world) : std::vector<std::pair<bool, std::uint32_t>>(); }
#endif
    std::function<std::vector<Box>()> obstacles;  // F3 의 충돌 상자. 내 몸을 셈하는 쪽이 알려 준다
    std::pair<bool, bool> shortcuts() const { return {used.skyLast, used.faint}; }  // 검사용
    std::string featureSummary() const { return features.summary(); }
    // 다른 부품이 함께 쓰는 것
    struct Parts {
        Font& font;
        Language& language;
        ModelDrawer& drawer;
        Textures& textures;
        const Atlases& atlases;
        const BlockModels& blockModels;
        const ItemModels& itemModels;
        EntityScene& entities;
        const std::vector<BiomeTint>& tints;
    };
    Parts parts();
    void blank(const gpu::TexturePtr& color, const gpu::TexturePtr& depth);  // 세계가 없을 때 (로비): 화면만 그릴 준비
    std::function<void(Features&, const Camera&, float partial)> extra;      // 엔티티 다음에 더 넣을 것 (입자)
    std::function<void(Gizmos&, ModelDrawer&, float partial)> shapes;        // F3 의 도형과 함께 더 넣을 선, 상자, 글 (붙은 애드온)
    std::function<void(const gpu::TexturePtr& color, const gpu::TexturePtr& depth)> underlay;  // 화면을 다 모은 다음, 그리기 전에: 화면 맨 뒤의 그림 (파노라마)
    // 직접 조작할 때: 손과 흔들림, 조준한 블록의 테두리까지 그린다. 돌려준 것에 틱마다의 일을 알린다. eyes 를 주면 3인칭과 내 몸도
    FirstPerson* play(const Interaction& interaction, ThirdPerson* eyes = nullptr, Maps* maps = nullptr);
    TransientBlocks transient;  // 서버가 잠깐 보여 주는 블록. 패킷은 부르는 쪽이 넣는다
    void absent(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Sight::Timing::Result& time);  // render 대신: 세계를 그리지 않고 보는 쪽과 겨눈 것만 맞춰 둔다
    struct Seen { Camera camera; float fov = 70; } seen;  // 지난 render 의 카메라. 투영은 걸을 때의 흔들림을 넣기 전
    bool hitboxes = false, chunkBorders = false;  // F3+B, F3+G
    const DebugScreen* debug = nullptr;
    HitResult hit;
    const BlockOutline& blockOutline() const { return outliner; }
    const std::vector<std::string>& appliedEffects() const { return lastEffects; }
    std::string spectated;  // 관전하는 엔티티의 눈에 씌는 후처리 (creeper, spider, invert). F4 로 끈다
    std::vector<std::string> problems;

private:
    using Fluid = Sight::Fluid;
    struct Assets;

    const std::shared_ptr<Baked> baked;
    RenderContext& gfx;
    const Resources& resources;
    Game& game;
    const Options& options;
    const bool aside;
    std::unique_ptr<Assets> assets;
    std::unique_ptr<FirstPerson> self;
    ThirdPerson* eyes = nullptr;
    Maps* maps = nullptr;
    MeshBank bank;
    const Interaction* interaction = nullptr;
    std::unique_ptr<Terrain> terrain;
    Features features;
    PostEffects& post;
    std::unique_ptr<Sky> sky;
    Clouds clouds;
    std::unique_ptr<RainAndSnow> rain;
    std::unique_ptr<WorldBorderRenderer> border;
    gpu::TexturePtr lightmap, overlay, outline;
    std::unique_ptr<SceneSource> source;
    std::filesystem::path sceneData;
    SceneLook* look = nullptr;
    bool useLook = false;
#if MC >= 260400
    // 개선된 투명도 (LevelRenderer.executeOit): 깊이의 범위, 막힌 것을 뺀 범위, 깊이 칸마다의 흡수 둘, 색의 합
    struct { gpu::TexturePtr bounds, culled, coeff[2], sum; } mix;
    struct { gpu::TexturePtr sky, clouds, cloudDepth, waterMask; } apart;  // 땅보다 먼저 따로 그려 두는 것: 안개가 녹아들 하늘(개선된 안개), 구름(개선된 투명도), 배의 물막이가 있는 깊이
#else
    // 개선된 투명도 (LevelRenderer.executeOit): 깊이의 범위, 막힌 것을 뺀 범위, 비침의 계수 둘, 색의 합, 구름과 지형이 따로 쓰는 깊이
    struct { gpu::TexturePtr bounds, culled, coeff[2], sum, clouds, terrain; } mix;
#endif
    struct { bool skyLast = false, faint = false; } used;  // 지난 프레임에 지름길을 썼나: 하늘을 땅 다음에, 비침의 깊이 범위 두 단계 빼기
    bool plainGround = false;  // 팩이 땅의 셰이더를 바꾸지 않았다
    bool plainComposite = false, plainBounds = false;  // 개선된 투명도의 셰이더를 팩이 바꾸지 않았다: 합성에 드는 것, 깊이 범위에 드는 것
#if MC >= 260400
    void drawMixed(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Camera& camera, const gpu::SamplerInfo& chunkSampler, bool cloudy, const std::string& ground);  // ground: 지형 파이프라인 이름의 꼬리
    void fit(gpu::TexturePtr& t, VkFormat format, const gpu::Texture& screen);  // 화면과 같은 크기로. 이미 그러면 그대로 둔다
    void lend(gpu::RenderPass& pass) const;                                     // apart 를 지형의 셰이더에
#else
    void drawMixed(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Camera& camera, const gpu::SamplerInfo& chunkSampler, bool cloudy);
#endif
    int epoch = -1, viewDistance = 0;
    double dyed = -1e9;  // 지형의 색(world.tint)을 마지막으로 바꾼 때
    float flicker = 0;
    bool lightmapDirty = true;
    float lightmapLight = 0;  // 라이트맵을 만들 때 애드온이 더한 빛
    std::vector<std::string> lastEffects, requested;
    std::string lastSpectated;
    bool effectsReady = false;

#if MC >= 260400
    Fluid lastFluid = Fluid::None;  // 지난 프레임의 카메라가 있던 곳
#endif
    Fluid fluidAt(const Camera& camera) const;
    Sight::Fog fog(const Camera& camera, Fluid fluid, float partial, float deltaTicks);
    void updateLightmap();
    Float3 skyColor(float partial) const;  // 번개가 친 틱에는 밝아진다
    BlockOutline outliner;
    Gizmos gizmos;
};

}  // namespace mc
