#pragma once
#include <windows.h>
#include <cstdio>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#define _stat64 stat
inline int _wstat64(const WinPath& at, struct stat* out) { return stat(at.c_str(), out); }
constexpr int _SH_DENYWR = 0x20;
inline FILE* _wfsopen(const WinPath& at, const wchar_t*, int) {  // 다른 창이 쓰는 중이면 열지 않는다. 비우는 것은 쥔 다음에
    const int fd = open(at.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0 || (!flock(fd, LOCK_EX | LOCK_NB) && !ftruncate(fd, 0))) return fd < 0 ? nullptr : fdopen(fd, "w");
    return close(fd), nullptr;
}
inline int _wfreopen_s(FILE** out, const wchar_t*, const wchar_t*, FILE* stream) { return (*out = std::freopen("/dev/null", "w", stream)) ? 0 : 1; }
