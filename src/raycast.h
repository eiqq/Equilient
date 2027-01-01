#pragma once
// 블록은 BlockGetter.clip, 조준점은 LocalPlayer.raycastHitResult 의 순서로 찾는다.
#include "game.h"

namespace mc {

struct HitResult {
    enum Type { Miss, Block, Entity };
    Type type = Miss;
    Double3 location{};
    BlockPos pos{};
    int face = 0, entity = -1;  // face 는 kSteps 순서. Miss 도 자리와 방향을 갖는다
    bool inside = false, worldBorder = false;
};

enum class RayBlock { Collider, Outline };
enum class RayFluid { None, SourceOnly, Any, Water };
struct RayContext {
    std::string_view held{};
    double bottom = 0, fallDistance = 0;
    bool descending = false, leatherBoots = false;

    std::vector<Box> collision(const Blocks& blocks, BlockPos pos, int state, bool placing) const;
    static bool blocksBuilding(const Game& game, const Entity& e);
    static bool water(const Game& game, const BlockFacts& f);
};

void loadRaycast(const std::filesystem::path& tsv);  // data/interaction_shapes.tsv
Double3 viewVector(float yaw, float pitch);
Double3 eyePosition(const Entity& e, float partial = 1);
Double3 interactionPosition(const Game& game, const Entity& e);
Box entityBox(const Entity& e);
bool withinEntityReach(const Game& game, const Entity& target);
bool withinAttackReach(const Game& game, const ItemStack& weapon, Double3 hit);

HitResult clip(const Game& game, Double3 from, Double3 to, RayBlock block = RayBlock::Outline, RayFluid fluid = RayFluid::None, const RayContext* context = nullptr);
HitResult looking(const Game& game, const Entity& source, std::string_view held, double range, RayFluid fluid);  // Entity.pick(range, 0, 액체). F3 이 겨눈 블록과 액체. held: 내가 든 것
HitResult across(const Game& game, Double3 from, Double3 to);  // 이 선에 처음 걸리는 엔티티. 선이 그 안에서 시작하면 뺀다 (카메라가 든 몸)
HitResult pick(const Game& game, const ItemStack& active = {}, float partial = 1);  // 사용 중이면 쓰는 아이템, 평소엔 주 손

}  // namespace mc
