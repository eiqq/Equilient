#pragma once
// 입자와 그 옵션 읽기 (ParticleTypes.STREAM_CODEC). 종류마다 쓰는 칸이 다르고, 안 쓰는 칸은 기본값이다.
#include "item_codec.h"

namespace mc {

using Double3 = std::array<double, 3>;
using Int3 = std::array<int, 3>;

struct Particle {
    std::string type;                      // "minecraft:dust"
    int blockState = 0;                    // block, block_marker, falling_dust, dust_pillar, block_crumble
    int color = -1;                        // dust, effect, instant_effect, trail: RGB / entity_effect, tinted_leaves, flash: ARGB / dust_color_transition: 처음 색
    int toColor = 0;                       // dust_color_transition: 나중 색
    float scale = 1, power = 1, roll = 0;  // dust, dust_color_transition / effect, instant_effect, dragon_breath, geyser_base, geyser_poof(burst_impulse_base) / sculk_charge. 26.4: current_down 의 radius(기본 0.5) 는 scale, bubble_column_up 의 pop_chance(기본 0, HALF_POP 0.5) 는 power
    int waterBlocks = 0;                   // geyser, geyser_plume, geyser_base, geyser_poof
    int ticks = 0;                         // trail 지속, shriek 늦춤, vibration 도착까지
    ItemStack item;                        // item
    Double3 target{};                      // trail, vibration 이 날아가는 곳
    int targetEntity = -1;                 // vibration 이 엔티티로 가면 그 번호. 그때 곳은 엔티티 자리 + (0, targetYOffset, 0)
    float targetYOffset = 0;
};

Particle readParticle(Reader& r, const Registries& reg);

namespace wire {
Int3 blockPos(Reader& r);
inline Double3 double3(Reader& r) { return {r.f64(), r.f64(), r.f64()}; }
}  // namespace wire

}  // namespace mc
