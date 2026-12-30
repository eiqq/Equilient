#pragma once
#include "camera.h"
#include "features.h"
#include "mesher.h"

namespace mc {
struct EntityView;
struct Language;
class BlockModels;
struct Camera;
class ModelDrawer;
namespace spawner {
EntityView load(const Nbt& mob, const Registries& registries, const Blocks* blocks = nullptr, const Language* language = nullptr);
}

class TransientBlocks {
public:
    // 나노초와 밀리초 모두 같은 단조 시계에서 잰다. 콜백은 렌더 스레드에서 호출한다.
    bool handle(int packet, Reader r, std::int64_t nowNs);
    void rebuilt(SectionPos section, std::int64_t startedNs);
    bool empty() const { return live.empty(); }
    void clear();
    // 금을 그린 다음, 입자를 그리기 전. 바이옴 색은 팩을 다시 읽었을 때만 갱신한다.
    void submit(Features& out, const Camera& camera, const World& world, const Blocks& blocks, const BlockModels& models,
                ModelDrawer& drawer, const gpu::Texture& atlas, const std::vector<BiomeTint>& tints, bool ao, bool cutoutLeaves, std::int64_t nowMs);
    struct Tile {
        BlockPos pos;
        int state;
        BlockPos seed = pos;  // 모델을 뽑는 자리. 떨어지는 블록은 떨어지기 시작한 곳
        std::int64_t created, expires = -1;
        int biome = 0;
        bool translucent = false;
        int options = -1;
        std::uint32_t dye = 0;  // 이 색으로 만들었다 (world.tint)
        const BlockModels* models = nullptr;
        std::array<int,27> light{};
        Float3 shift{};
        std::array<std::vector<BlockVertex>,3> mesh;
    };
    static void bake(Tile&, const World&, const Blocks&, const BlockModels&, ModelDrawer&, const std::vector<BiomeTint>&, bool, bool, std::vector<const ModelPart*>& parts);

private:
    struct Removal { std::int64_t node, start; };
    std::vector<Tile> live;
    std::vector<Removal> removals;
    std::vector<const ModelPart*> parts;
    void prepare(const World& world, std::int64_t nowMs);
    friend int verifyDetailTransient(const std::string&, const World&);
};

// 떨어지는 블록과 움직이는 피스톤 (MovingBlockFeatureRenderer). 자리는 행렬로 움직이지만 밝기는 놓인 블록처럼 꼭짓점마다 본다
class MovingBlocks {
public:
    struct Setting { const World* world = nullptr; const Blocks* blocks = nullptr; const BlockModels* models = nullptr; const std::vector<BiomeTint>* tints = nullptr; const gpu::Texture* atlas = nullptr; bool ao = true, cutoutLeaves = true; };
    void begin(const Setting& s) { now = s, taken = 0; }  // 프레임마다
    const Setting& setting() const { return now; }
    int hue(int state, int index, BlockPos at) const;     // 세계의 그 자리에 놓였을 때 이 색 칸에 곱할 색. -1 이면 그대로
    void submit(Features& out, ModelDrawer& drawer, int state, BlockPos at, BlockPos seed, const Mat4& pose);  // at: 빛과 색을 읽을 자리

private:
    Setting now;
    std::size_t taken = 0;  // 지난 프레임과 같은 차례로 오므로, 그대로면 만들어 둔 면을 또 쓴다
    std::vector<TransientBlocks::Tile> tiles;
    std::vector<const ModelPart*> parts;
};

class Game;
class Interaction;
struct HitResult;
struct ItemStack;
class BlockOutline {
public:
    explicit BlockOutline(const std::filesystem::path& data = "data") : table(shared(data)) {}
    bool spectator(const Game&, BlockPos, int state) const;
    bool allowed(const Game&, const HitResult&, const ItemStack& mainHand, bool hidden = false) const;
    void draw(Features&, const Blocks&, int shapeId, const Float3& origin, const Double3& offset, float width,
              bool afterTerrain, bool highContrast, bool improvedTransparency = false, std::uint32_t tint = 0, float wide = 1);  // tint, wide: ViewTweaks
    bool submit(Features&, ModelDrawer&, const Game&, const Interaction&, const Camera&, float width, const HitResult& hit,
                bool hidden, bool highContrast, bool improvedTransparency = false);
private:
    struct Rule { bool interactable = false, conductor = false, chest = false; int direction = -1; };
    struct Table { std::vector<Rule> rules; std::vector<std::string> props; };
    static const Table& shared(const std::filesystem::path& data);  // 한 번만 읽는다
    const Table& table;
    std::vector<std::array<double, 6>> edges;
    int shape = -1;
    mutable std::string tagText;
    mutable Nbt parsedTag;
};

}  // namespace mc
