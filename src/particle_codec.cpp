#include "particle_codec.h"

namespace mc {

Int3 wire::blockPos(Reader& r) {
    const std::int64_t v = r.i64();  // BlockPos.asLong: x 26비트, z 26비트, y 12비트
    return {int(v >> 38), int(v << 52 >> 52), int(v << 26 >> 38)};
}

Particle readParticle(Reader& r, const Registries& reg) {
    Particle p;
    p.type = wire::name(r, reg, "minecraft:particle_type");
    auto is = [&](auto... names) { return ((std::string_view(p.type).substr(10) == names) || ...); };
    auto scale = [&] {  // ScalableParticleOptionsBase
        const float v = r.f32();
        return v < 0.01f ? 0.01f : v > 4.0f ? 4.0f : v;
    };
    if (is("block", "block_marker", "falling_dust", "dust_pillar", "block_crumble")) p.blockState = wire::blockState(r);
    else if (is("dust")) p.color = r.i32(), p.scale = scale();
    else if (is("dust_color_transition")) p.color = r.i32(), p.toColor = r.i32(), p.scale = scale();
    else if (is("entity_effect", "tinted_leaves", "flash")) p.color = r.i32();
    else if (is("effect", "instant_effect")) p.color = r.i32(), p.power = r.f32();
    else if (is("dragon_breath")) p.power = r.f32();
#if MC >= 260400
    else if (is("current_down")) p.scale = r.f32();
    else if (is("bubble_column_up")) p.power = r.f32();
#endif
    else if (is("geyser", "geyser_plume")) p.waterBlocks = r.i32();
    else if (is("geyser_base", "geyser_poof")) p.waterBlocks = r.i32(), p.power = r.f32();
    else if (is("sculk_charge")) p.roll = r.f32();
    else if (is("item")) p.item = readItemTemplate(r, reg);
    else if (is("trail")) p.target = wire::double3(r), p.color = r.i32(), p.ticks = r.varint();
    else if (is("shriek")) p.ticks = r.varint();
    else if (is("vibration")) {
        if (wire::name(r, reg, "minecraft:position_source_type") == "minecraft:block") {
            const Int3 at = wire::blockPos(r);
            p.target = {at[0] + 0.5, at[1] + 0.5, at[2] + 0.5};  // Vec3.atCenterOf
        } else {
            p.targetEntity = r.varint();
            p.targetYOffset = r.f32();
        }
        p.ticks = r.varint();
    }
    return p;
}

}  // namespace mc
