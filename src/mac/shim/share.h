#pragma once
#include <windows.h>
#include <cstdio>
#include <sys/stat.h>
#define _stat64 stat
inline int _wstat64(const WinPath& at, struct stat* out) { return stat(at.c_str(), out); }
constexpr int _SH_DENYWR = 0x20;
inline FILE* _wfsopen(const WinPath& at, const wchar_t*, int) { return std::fopen(at.c_str(), "w"); }
inline int _wfreopen_s(FILE** out, const wchar_t*, const wchar_t*, FILE* stream) { return (*out = std::freopen("/dev/null", "w", stream)) ? 0 : 1; }
