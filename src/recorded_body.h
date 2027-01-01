#pragma once
// 녹화에 적힌 내 몸 한 틱 (recording.h 의 Own::Body). 적는 차례는 Recording::body 와 같다
#include "bytes.h"

#include <optional>

namespace mc {

struct RecordedBody {
    enum Flag { OnGround, Shift, Sprinting, Crouching, Swimming, FallFlying, Spinning, Flying, Mining, Rowing };
    std::array<double, 3> position{}, motion{};
    float yRot = 0, xRot = 0;
    int flags = 0, pose = 0, keys = 0, selected = 0;
    int hand = -1, remaining = 0, duration = 0, charging = 0, attack = 0, swap = 0;  // hand: 쓰는 중인 손
    struct Mount { int id = 0; std::array<double, 3> position{}; float yRot = 0, xRot = 0; };
    std::optional<Mount> mount;  // 내가 모는 것
    bool is(Flag f) const { return flags >> f & 1; }

    static RecordedBody read(Reader r) {
        RecordedBody b;
        for (double& v : b.position) v = r.f64();
        for (double& v : b.motion) v = double(r.f32());
        b.yRot = r.f32(), b.xRot = r.f32(), b.flags = r.u16(), b.pose = r.u8(), b.keys = r.u8(), b.selected = r.u8();
        if (b.pose > 5) throw ProtocolError("녹화의 자세가 이상함");  // 남이 준 파일일 수 있다
        b.hand = r.u8() - 1, b.remaining = r.varint(), b.duration = r.varint(), b.charging = r.varint(), b.attack = r.varint(), b.swap = r.varint();
        if (!r.boolean()) return b;
        auto& m = b.mount.emplace();
        m.id = r.varint();
        for (double& v : m.position) v = r.f64();
        m.yRot = r.f32(), m.xRot = r.f32();
        return b;
    }
};

}  // namespace mc
