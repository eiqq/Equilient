// 맥의 빌드에서만: 윈도우의 소스가 windows.h 없이 스스로 적어 부르는 것 (extern "C"). 통역 헤더의 것과 이름이 같아 여기에 따로 둔다
#include <cstdio>
#include <ctime>
#include <unistd.h>

extern "C" {
int SetThreadPriority(void*, int) { return 1; }  // 다른 스레드의 차례를 바꾸는 길은 맥에 없다. 부르는 쪽은 드라이버에 넘기는 스레드의 것만 올린다
void* GetCurrentProcess() { return nullptr; }
int TerminateProcess(void*, unsigned code) { std::fflush(nullptr), _exit(int(code)); }
int QueryThreadCycleTime(void*, unsigned long long* out) { return *out = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID), 1; }  // __rdtsc 도 나노초로 준다 (shim/intrin.h)
}
