#pragma once
// 이 본체가 맞추는 마인크래프트. 버전마다 따로 빌드하고, 런처가 인스턴스의 버전에 맞는 것을 켠다 (dev/기록/버전_계획_20261229.md)
// 버전마다 다른 곳만 #if MC >= 260400 이나 if constexpr (MC >= 260400) 로 가른다. 실행 중에는 갈라지지 않으므로 느려지지 않는다
#ifndef MC
#define MC 260300  // 26.3 = 260300, 26.4 = 260400, 26.4.1 = 260401
#endif
#if MC == 260300
#define MC_NAME "26.3"
#define MC_DATA 5023  // jar 의 version.json 에 적힌 world_version
#elif MC == 260400
#define MC_NAME "26.4"
#define MC_DATA 5136
#elif MC == 260401
#define MC_NAME "26.4.1"
#define MC_DATA 5141
#else
#error "모르는 버전"
#endif

namespace mc {
// 인스턴스마다 고르는 버전, 새것부터. 맨 앞의 본체가 런처를 겸하고 나머지 본체는 그 exe 안에 담긴다 (dev/tools/dist.py 도 이 줄을 읽는다)
inline constexpr const char* kVersions[]{"26.4.1", "26.4", "26.3"};
}
