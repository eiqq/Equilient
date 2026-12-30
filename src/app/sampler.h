#pragma once
// 표본 측정기: 만든 스레드를 0.5밀리초쯤마다 멈춰 지금 실행하던 자리를 적는다. 끝나면 파일로 남기고, dev/tools/where.py 가 함수 이름으로 모은다
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <map>
#include <thread>
#include <tuple>
#include <vector>

namespace mc {

class Sampler {
public:
    explicit Sampler(const char* path) : path(path) {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &target, 0, FALSE, DUPLICATE_SAME_ACCESS);
        base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + std::uintptr_t(reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew));
        size = pe->OptionalHeader.SizeOfImage, text = pe->OptionalHeader.BaseOfCode + pe->OptionalHeader.SizeOfCode;
        spots.reserve(1 << 16);
        worker = std::thread([this] {
            while (!done) {
                Sleep(1);
                alignas(16) CONTEXT c{};
                c.ContextFlags = CONTEXT_CONTROL;
                if (SuspendThread(target) == DWORD(-1)) continue;
                const bool ok = GetThreadContext(target, &c);
                SIZE_T got = 0;
                std::uintptr_t stack[512];  // 멈춰 있는 동안에는 메모리를 잡지 않는다
                if (ok) ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(c.Rsp), stack, sizeof stack, &got);
                ResumeThread(target);
                if (!ok || spots.size() == spots.capacity()) continue;
                std::uintptr_t at = c.Rip;
                bool outside = at < base || at >= base + size;
                if (outside)  // 윈도우나 드라이버 안이면 우리 쪽의 부른 자리를 스택에서 찾는다
                    for (std::size_t i = 0; i < got / 8; i++)
                        if (stack[i] > base && stack[i] < base + text) {
                            at = stack[i];
                            break;
                        }
                spots.push_back((at - base) << 1 | std::uintptr_t(outside));
            }
        });
    }
    ~Sampler() {
        done = true;
        worker.join();
        CloseHandle(target);
        FILE* f = nullptr;
        if (!fopen_s(&f, path, "w")) {
            for (const std::uintptr_t s : spots) std::fprintf(f, "%llx%s\n", static_cast<unsigned long long>(s >> 1), s & 1 ? " o" : "");
            std::fclose(f);
        }
    }

private:
    const char* path;
    HANDLE target = nullptr;
    std::uintptr_t base = 0, size = 0, text = 0;
    std::vector<std::uintptr_t> spots;
    std::atomic<bool> done{false};
    std::thread worker;
};

}  // namespace mc

// 힙마다 살아 있는 덩이를 (힙, 크기, 첫 8바이트가 가리키는 프로그램 속 자리)로 묶어 센다. 새는 것을 찾을 때 앞뒤로 두 번 적어 견준다. 자리의 이름은 exe.map 에서 찾는다 (dev/tools/speed/leak.py)
inline void heapCensus(const char* path) {
    struct Block { std::size_t size; std::uintptr_t first; int heap; };
    constexpr std::size_t kMost = 8u << 20;
    auto* blocks = static_cast<Block*>(VirtualAlloc(nullptr, sizeof(Block) * kMost, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!blocks) return;
    HANDLE heaps[256];
    const DWORD count = std::min<DWORD>(GetProcessHeaps(256, heaps), 256);
    std::size_t n = 0;
    for (DWORD i = 0; i < count; i++) {
        if (!HeapLock(heaps[i])) continue;
        PROCESS_HEAP_ENTRY e{};
        while (HeapWalk(heaps[i], &e))
            if ((e.wFlags & PROCESS_HEAP_ENTRY_BUSY) && n < kMost) blocks[n++] = {e.cbData, e.cbData >= 8 ? *static_cast<const std::uintptr_t*>(e.lpData) : 0, int(i)};
        HeapUnlock(heaps[i]);
    }
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto size = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + std::size_t(reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew))->OptionalHeader.SizeOfImage;
    std::map<std::tuple<int, std::size_t, std::uintptr_t>, std::size_t> seen;
    for (std::size_t i = 0; i < n; i++) seen[{blocks[i].heap, blocks[i].size, blocks[i].first - base < size ? blocks[i].first - base : 0}]++;
    VirtualFree(blocks, 0, MEM_RELEASE);
    if (std::FILE* f = nullptr; !fopen_s(&f, path, "w") && f) {
        for (const auto& [key, many] : seen) std::fprintf(f, "%d %zu %llx %zu\n", std::get<0>(key), std::get<1>(key), static_cast<unsigned long long>(std::get<2>(key)), many);
        std::fclose(f);
    }
}
