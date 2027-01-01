#pragma once
// 애드온의 camera 와 world.tint 가 화면에 시키는 것 (docs/ADDONS.md 의 Camera). 프레임마다 Play::turn 이 Game::tweaks 를 채우고 그리는 쪽은 읽기만 한다. 처음 값이면 바닐라 그대로다
#include "blocks.h"
#include "camera.h"

#include <limits>
#include <cstdint>
#include <memory>
#include <optional>

namespace mc {

struct ViewTweaks {
    struct Pose {
        Double3 position{};
        float yaw = 0, pitch = 0, roll = 0;
    };
    struct Place {  // 지난 틱과 이번 틱의 자리. 그 사이의 프레임은 이어 준다
        Pose from, to;
        Pose pose(float partial) const {
            Pose p{{}, mth::rotLerp(partial, from.yaw, to.yaw), mth::lerp(partial, from.pitch, to.pitch), mth::rotLerp(partial, from.roll, to.roll)};
            for (std::size_t i = 0; i < 3; i++) p.position[i] = mth::lerp(double(partial), from.position[i], to.position[i]);
            return p;
        }
        Camera at(float partial) const {
            const Pose p = pose(partial);
            Camera c;
            c.look(p.position, p.yaw, p.pitch, p.roll);
            return c;
        }
    };
    enum Part { Hand, Outline, Clouds, Weather, Sky, Fire, Level, Parts };  // Level: 세계를 통째로. 화면과 HUD 만 남는다
    struct Grip {  // 1인칭의 손 하나를 어디에 어떻게 드는가
        Float3 move{}, turn{};      // 바깥쪽, 위, 나에게로 (블록) · 먼 쪽 끝을 들기, 바깥으로 돌리기, 바깥으로 눕히기 (도)
        float scale = 1;
        float swing = 1, dip = 1;   // 휘두르는 폭, 바꿔 들거나 다시 차오르는 동안 내려가는 깊이
        bool still() const { return move == Float3{} && turn == Float3{} && scale == 1 && swing == 1 && dip == 1; }
    };

    std::optional<Place> place;       // 몸에서 떼어 놓은 카메라
    static constexpr int kNobody = std::numeric_limits<int>::min();  // 플러그인의 엔티티는 번호가 음수이기도 하다
    int follow = kNobody;                  // 이 엔티티의 눈으로 본다. 세계에 있는 것만 온다
    float light = 0;                  // 더하는 빛. 0 그대로, 1 어디서나 가장 밝게
    float fog = 1;                    // 안개까지의 거리에 곱한다
    std::optional<Float3> fogColor;
    std::array<bool, Parts> hidden{};
    std::uint32_t outline = 0;        // 블록 윤곽선의 색 (ARGB). 0 이면 게임대로
    float outlineWidth = 1;           // 그 굵기에 곱한다
    std::optional<std::array<Grip, 2>> hands;  // 주로 쓰는 손, 다른 손
    std::optional<std::int64_t> time; // 보이는 시각 (틱). 하늘, 빛, 안개, 달이 본다. 게임의 시계(Clocks)는 그대로다
    int weather = -1;                 // 보이는 날씨: 0 맑음, 1 비, 2 천둥. 음수면 게임대로
    std::shared_ptr<const Dyes> dyes; // 블록의 색. 지형에는 World::dye 가 알맞은 때에 옮긴다

    bool detached() const { return place || follow != kNobody; }  // 내 눈으로 보는 것이 아니다. 손과 걸음의 흔들림이 없고 내 몸이 보인다
    void attach() { place.reset(), follow = kNobody; }
};

}  // namespace mc
