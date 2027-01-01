#pragma once
// 맥의 빌드에서 app/crash.h 대신 들어간다. 죽은 기록은 맥이 스스로 남긴다 (Console 의 Crash Reports)
#include <windows.h>
inline wchar_t crashFile[1024] = L"";
inline void reportCrashes() {}
