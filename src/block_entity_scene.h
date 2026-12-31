#pragma once
// 월드의 블록 엔티티를 골라 그리기 모음에 넣고, 뚜껑과 책장처럼 틱마다 움직이는 것을 돌린다 (LevelExtractor.extractVisibleBlockEntities). 모양은 block_entity_render.h
#include "game.h"
#include "model_drawer.h"
#include "options.h"
#include "terrain.h"

namespace mc {

class Gizmos;
class Interaction;

class BlockEntityScene {
public:
    struct Assets {
        const Game& game;
        const Options& options;
        ModelDrawer& drawer;
    };
    explicit BlockEntityScene(Assets assets);
    bool firstPerson = true;
    Gizmos* gizmos = nullptr;
    const Interaction* play = nullptr;

    void events();  // Game::tick 다음에. 시간이 멈췄어도: 뚜껑이 어디로 갈지는 바로 정해지고 움직이는 것만 멈춘다
    void tick();   // Game::tick 다음에
    void clear();  // 월드에 새로 들어갔을 때
    void submit(Features& out, const Camera& camera, float partial, const Terrain& terrain, const ItemContext& level);

private:
    struct Shown {
        BlockEntityView view;
        int revision = -1;
        bool looks = false;  // 틱마다 둘레를 본다
        std::uint32_t frame = 0;
        std::vector<PreparedText> markers;
    };
    Assets a;
    BlockEntityCallbacks callbacks;
    BlockEntityAnimations animations;
    std::unordered_map<std::int64_t, Shown> shown;  // 한 번이라도 보인 것
    Features* out = nullptr;                        // 지금 넣는 곳
    std::uint32_t frame = 0, ticks = 0;
    Shown* current = nullptr;
    std::size_t markerIndex = 0;
    bool canSeeBoxes = false;
    std::vector<BlockPos> beacons;                  // 구역이 안 보여도 그리는 것 (Level.getGloballyRenderedBlockEntities)

    Shown* at(BlockPos pos);  // 없어졌으면 nullptr
    int lightAt(BlockPos pos) const;
    void surroundings(BlockEntityAnimation& a, const Shown& s) const;
    void draw(BlockPos pos, const Camera& camera, float partial, const ItemContext& level);
};

}  // namespace mc
