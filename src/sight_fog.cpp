#include "sight.h"

#include <algorithm>
#include <cmath>

namespace mc {
namespace {

Float3 atmosphere(const Sight::FogInput& in) {
    Float3 color = in.color;
    if (in.renderDistance >= 4 && in.sunrise[3] > 0) {
        const float facing = mth::sin(in.sunAngle * kDegToRad) > 0 ? -in.forwardX : in.forwardX;
        if (facing > 0)
            for (int i = 0; i < 3; ++i) color[i] = mth::lerp(facing * in.sunrise[3], color[i], in.sunrise[i]);
    }
    const float range = std::min(in.sky / 16, float(in.renderDistance)) / 32;
    if (range >= 1) return color;
    const float mix = 1 - float(std::pow(double(mth::clampedLerp(range, 0.25f, 1.0f)), 0.25));
    for (int i = 0; i < 3; ++i) {
        float v = in.skyColor[i];
        if (in.rain > 0) v = std::clamp(v * (1 - in.rain * (i == 2 ? 0.4f : 0.5f)), 0.0f, 1.0f);
        if (in.thunder > 0) v = std::clamp(v * (1 - in.thunder * 0.5f), 0.0f, 1.0f);
        color[i] = mth::lerp(mix, color[i], v);
    }
    return color;
}

}  // namespace

Sight::Fog Sight::fog(const FogInput& in, float partial) {
    Fog f;
    f.renderEnd = float(in.renderDistance * 16);
    f.renderStart = f.renderEnd - std::clamp(f.renderEnd / 10, 4.0f, 64.0f);
    const bool water = in.fluid == Fluid::Water;
    const float vision = water ? (in.local ? waterVision() : 1.0f) : 0.0f;
    const auto camera = [&](Effect key) -> const Active& {
        static const Active none{};
        if (in.local) return effect(key);
        return watched < observed.size() ? observed[watched].effects[std::size_t(key)] : none;
    };
    f.blinded = camera(Effect::Blindness).present || camera(Effect::Darkness).present;
    Float3 color;
    if (in.fluid == Fluid::Lava || in.fluid == Fluid::PowderSnow) {
        const auto& medium = fixedFog[in.fluid == Fluid::PowderSnow ? 0 : camera(Effect::FireResistance).present ? 2 : 1];
        color = medium.color;
        f.start = in.spectator ? medium.spectatorStart : medium.start;
        f.end = in.spectator ? f.renderEnd * medium.spectatorScale : medium.end;
        f.sky = f.cloud = f.end;
    } else {
        // 실명과 어둠은 거리와 밝기만 덮는다. 물속에서는 물의 색을 계속 쓴다.
        color = water ? in.color : atmosphere(in);
        const float range = in.flat ? 1.0f : 32.0f;
        float dark = std::clamp((range + float(in.minY) - in.y) / range, 0.0f, 1.0f);
        if (camera(Effect::Blindness).present) {
            const int ticks = camera(Effect::Blindness).duration;
            const float level = ticks == -1 ? 1.0f : std::min(1.0f, float(ticks) / 20);
            dark = std::max(level, dark);
            f.end = ticks == -1 ? 5.0f : mth::lerp(level, f.renderEnd, 5.0f);
            f.start = f.end * 0.25f;
            f.sky = f.cloud = f.end * 0.8f;
        } else if (camera(Effect::Darkness).present) {
            const float level = camera(Effect::Darkness).blend(partial);
            dark = std::max(level, dark);
            f.sky = f.cloud = f.end = mth::lerp(level, f.renderEnd, 15.0f);
            f.start = f.end * 0.75f;
        } else if (water) {
            f.renderSky = !bossFog;
            f.start = in.start;
            f.sky = f.cloud = f.end = in.end * std::max(0.25f, vision);
        } else {
            f.renderSky = !bossFog;
            // 대기 안개가 실제로 거리를 정할 때만 비 보간이 진행된다.
            const float open = std::clamp((float(in.skyLight) - 8) / 7, 0.0f, 1.0f);
            const float target = in.rain * open * (in.precipitation ? 1.0f : 0.5f);
            rainFog += (target - rainFog) * in.deltaTicks * 0.2f;
            f.start = in.start - 160 * rainFog;
            f.end = std::max(std::min(96.0f, in.end), in.end - 256 * rainFog);
            if (bossFog) {
                f.start = std::min(f.start, 10.0f);
                f.sky = f.cloud = f.end = std::min(f.end, 96.0f);
            } else {
                f.sky = std::min(f.renderEnd, in.sky);
                f.cloud = std::min(float(in.cloudRange * 16), in.cloud);
            }
        }
        if (dark > 0)
            for (float& v : color) v *= (1 - dark) * (1 - dark);
    }
    const float boss = bossDarkening(partial);
    if (boss > 0)
        for (int i = 0; i < 3; ++i) color[i] = mth::lerp(boss, color[i], color[i] * (i ? 0.6f : 0.7f));
    float brighten = vision;
    if (!water && !camera(Effect::Darkness).present) brighten = nightScale(camera(Effect::NightVision), partial);
    if (brighten > 0 && color[0] != 0 && color[1] != 0 && color[2] != 0) {
        const float scale = 1.0f / std::max(color[0], std::max(color[1], color[2]));
        for (float& v : color) v = mth::lerp(brighten, v, v * scale);
    }
    f.color = {color[0], color[1], color[2], 1};
    return f;
}

Sight::Lightmap Sight::lightmap(const LightInput& in) const {
    float sky = !hideLightning && skyFlash() ? 1.0f : in.skyFactor;
    if (in.previousSkyFactor >= 0) sky = mth::lerp(1.0f, wasFlash ? 1.0f : in.previousSkyFactor, sky);
    if (!hideLightning) {
        const float intensity = end.intensity(1);
        sky += bossFog ? intensity / 3 : intensity;
    }
    // GameRenderer는 라이트맵만 부분 틱 1로 뽑는다. 어둠 설정은 진폭에 두 번 곱한다.
    const float dark = blend(Effect::Darkness, 1) * in.darknessScale;
    const float pulse = dark > 0 ? std::max(0.0f, mth::cos((float(in.tickCount) - 1) * kPi * 0.025f) * (0.45f * dark)) * in.darknessScale : 0.0f;
    const float night = has(Effect::NightVision) ? nightVision(1) : has(Effect::ConduitPower) ? waterVision() : 0.0f;
    // 더하는 빛은 빛이 전혀 없는 칸에도 있는 주변 빛을 흰색으로 끌어올린다. 밝기 설정처럼 어둠 효과가 걸린 만큼 물러난다
    const float light = std::max(0.0f, in.light - dark);
    Float3 ambient = in.ambientColor;
    for (float& v : ambient) v = mth::lerp(light, v, 1.0f);
    return {sky, in.flicker + 1.4f, night, pulse, bossDarkening(1) * (1 - light), std::max(0.0f, in.gamma - dark),
            in.blockTint, in.skyColor, ambient, in.nightColor};
}

}  // namespace mc
