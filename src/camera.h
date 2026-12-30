#pragma once
// 보는 자리와 방향 (바닐라 Camera, Frustum). 그리는 좌표는 카메라가 원점이고 세계 방향이다
#include "matrix.h"

#include <array>
#include <cmath>

namespace mc {

using Double3 = std::array<double, 3>;

struct Camera {
    Double3 position{};
    float yaw = 0, pitch = 0;  // 도
    Quat rotation;             // 카메라 방향 -> 세계 방향
    Mat4 view, projection;

    void look(const Double3& eye, float yawDegrees, float pitchDegrees, float rollDegrees = 0) {  // roll: 바닐라에는 없다. 오른쪽으로 기울면 양수
        position = eye, yaw = yawDegrees, pitch = pitchDegrees;
        rotation = Quat::yxz(kPi - yaw * kDegToRad, -pitch * kDegToRad, -rollDegrees * kDegToRad);
        view = Mat4::rotation(rotation.conjugate());
    }
    // 투영까지 정한 뒤에 부른다
    void updateFrustum() {
        const Mat4 m = projection * view;
        for (int i = 0; i < 6; i++) {
            const int row = i / 2;
            const float sign = i % 2 ? -1.0f : 1.0f;
            // 깊이는 거꾸로(가까운 쪽 1, 먼 쪽 0)이고 0~1 이다
            for (int c = 0; c < 4; c++) planes[i][std::size_t(c)] = row < 2 ? m.m[c * 4 + 3] + sign * m.m[c * 4 + row] : i == 4 ? m.m[c * 4 + 2] : m.m[c * 4 + 3] - m.m[c * 4 + 2];
        }
    }
    // 카메라 기준 좌표의 상자가 조금이라도 보이는가
    bool sees(float x0, float y0, float z0, float x1, float y1, float z1) const {
        for (const Float4& p : planes)
            if (p[0] * (p[0] < 0 ? x0 : x1) + p[1] * (p[1] < 0 ? y0 : y1) + p[2] * (p[2] < 0 ? z0 : z1) < -p[3]) return false;
        return true;
    }

private:
    Float4 planes[6]{};
};

}  // namespace mc
