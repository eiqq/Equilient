#pragma once
// 어디서 시간을 쓰는지 잰다: 함수 안에 PROFILE("이름"); 을 두면 그 자리부터 묶음이 끝날 때까지를 더한다. 주 스레드에서만.
// 흐른 시간이 아니라 이 스레드가 정말로 CPU 를 쓴 시간을 센다. 컴파일처럼 다른 프로그램에 밀려 기다린 것은 빼야 비교할 수 있다
#include <chrono>
#include <cstdio>
#include <intrin.h>
#include <vector>

extern "C" __declspec(dllimport) int __stdcall QueryThreadCycleTime(void*, unsigned long long*);

namespace mc {

inline double cpuMillis() {
    static const double perMilli = [] {  // 사이클 수를 시간으로: TSC 의 빠르기
        const auto from = std::chrono::steady_clock::now();
        const unsigned long long start = __rdtsc();
        while (std::chrono::steady_clock::now() - from < std::chrono::milliseconds(20)) {}
        return double(__rdtsc() - start) / std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
    }();
    unsigned long long cycles = 0;
    QueryThreadCycleTime(reinterpret_cast<void*>(-2), &cycles);  // GetCurrentThread()
    return double(cycles) / perMilli;
}

struct ProfileStage { const char* name; double cpu = 0, wall = 0; int count = 0; };
inline std::vector<ProfileStage*>& profileStages() {
    static std::vector<ProfileStage*> all;
    return all;
}

inline bool profiling = false;  // 재는 프로그램이 켠다. 재는 일도 프레임마다 수십 번의 시스템 호출이라 평소에는 하지 않는다

class ProfileScope {
public:
    explicit ProfileScope(ProfileStage& s) : stage(s), on(profiling) {
        if (on) cpu = cpuMillis(), begun = std::chrono::steady_clock::now();
    }
    ~ProfileScope() {
        if (on) stage.cpu += cpuMillis() - cpu, stage.wall += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begun).count(), stage.count++;
    }

private:
    ProfileStage& stage;
    const bool on;
    double cpu = 0;
    std::chrono::steady_clock::time_point begun;
};

inline void profileReport(int frames) {  // 프레임 하나에 든 시간으로 적고 처음부터 다시 잰다
    for (ProfileStage* s : profileStages()) {
        if (s->count) std::printf("   CPU %7.3f ms (흐른 시간 %7.3f) %s, %.1f번\n", s->cpu / frames, s->wall / frames, s->name, double(s->count) / frames);
        s->cpu = s->wall = 0, s->count = 0;
    }
}

}  // namespace mc

#define PROFILE_JOIN2(a, b) a##b
#define PROFILE_JOIN(a, b) PROFILE_JOIN2(a, b)
#define PROFILE(name)                                                                                                         \
    static ::mc::ProfileStage PROFILE_JOIN(stage, __LINE__){name};                                                            \
    static const bool PROFILE_JOIN(listed, __LINE__) = (::mc::profileStages().push_back(&PROFILE_JOIN(stage, __LINE__)), true); \
    (void)PROFILE_JOIN(listed, __LINE__);                                                                                     \
    const ::mc::ProfileScope PROFILE_JOIN(scope, __LINE__)(PROFILE_JOIN(stage, __LINE__))
