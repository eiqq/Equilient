#pragma once
#include <windows.h>
#include <cstdio>
constexpr int _SH_DENYWR = 0x20;
inline FILE* _wfsopen(const WinPath& at, const wchar_t*, int) { return std::fopen(at.c_str(), "w"); }
inline int _wfreopen_s(FILE** out, const wchar_t*, const wchar_t*, FILE* stream) { return (*out = std::freopen("/dev/null", "w", stream)) ? 0 : 1; }
