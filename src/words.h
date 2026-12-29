#pragma once
// 바닐라에 없는, 우리가 더한 글. 영어와 한국어를 늘 나란히 적는다. 하나를 빠뜨리면 빌드되지 않는다
// 런처는 톱니바퀴에서 고른 언어(처음에는 영어), 게임은 그 인스턴스의 언어를 따른다. 한국어가 아니면 모두 영어다 (제작자)
#include <atomic>

namespace mc {

inline std::atomic<bool> korean{false};  // 이 프로그램이 지금 한국어로 말하는가

template <class T> T phrase(T english, T hangul) { return korean ? hangul : english; }

struct Words {
    const char *english, *hangul;
    constexpr Words(const char* e, const char* k) : english(e), hangul(k) {}
    const char* now() const { return phrase(english, hangul); }
};

}  // namespace mc
