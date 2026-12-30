#pragma once
// 애드온의 camera 가 화면에 시키는 것 (docs/ADDONS.md 의 Camera). 프레임마다 Play::turn 이 Game::tweaks 를 채우고 그리는 쪽은 읽기만 한다. 처음 값이면 바닐라 그대로다
#include "camera.h"

#include <cstdint>
#include <optional>

namespace mc {

struct ViewTweaks {
    struct Pose {
        Double3 position{};
        float yaw = 0, pitch = 0, roll = 0;
    };
    struct Place {  // 지난 틱과 이번 틱의 자리. 그 사이의 프레임은 이어 준다
        Pose from, to;
        Camera at(float partial) const {
            Camera c;
            Double3 p;
            for (std::size_t i = 0; i < 3; i++) p[i] = mth::lerp(double(partial), from.position[i], to.position[i]);
            c.look(p, mth::rotLerp(partial, from.yaw, to.yaw), mth::lerp(partial, from.pitch, to.pitch), mth::rotLerp(partial, from.roll, to.roll));
            return c;
        }
    };
    enum Part { Hand, Outline, Clouds, Weather, Sky, Parts };

    std::optional<Place> place;       // 몸에서 떼어 놓은 카메라
    int follow = -1;                  // 이 엔티티의 눈으로 본다. 세계에 있는 것만 온다
    float light = 0;                  // 더하는 빛. 0 그대로, 1 어디서나 가장 밝게
    float fog = 1;                    // 안개까지의 거리에 곱한다
    std::optional<Float3> fogColor;
    std::array<bool, Parts> hidden{};
    std::uint32_t outline = 0;        // 블록 윤곽선의 색 (ARGB). 0 이면 게임대로
    float outlineWidth = 1;           // 그 굵기에 곱한다

    bool detached() const { return place || follow >= 0; }  // 내 눈으로 보는 것이 아니다. 손과 걸음의 흔들림이 없고 내 몸이 보인다
    void attach() { place.reset(), follow = -1; }
};

}  // namespace mc
