#pragma once
// 죽은 자리를 알린다: 주소를 .exe.map 에서 찾으면 함수 이름이 나온다 (dev/tools/where.py)
#include "../app_name.h"

#include <cstdio>
#include <string>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef near
#pragma comment(lib, "user32")
#undef far

inline wchar_t crashFile[1024] = L"";  // 비어 있지 않으면 여기에도 적고 창으로 알린다

inline void reportCrashes() {
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* e) -> LONG {
        const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        static char text[1024];
        int length = std::snprintf(text, sizeof text, "죽음 0x%08lx: %llx", e->ExceptionRecord->ExceptionCode, static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(e->ExceptionRecord->ExceptionAddress) - base));
        void* stack[48];
        CONTEXT c = *e->ContextRecord;
        if (!c.Rip) c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp), c.Rsp += 8;  // 빈 함수 포인터를 불렀다
        int n = 0;
        while (c.Rip && n < 48) {  // 스택을 거슬러 올라간다
            stack[n++] = reinterpret_cast<void*>(c.Rip);
            DWORD64 image = 0;
            const auto f = RtlLookupFunctionEntry(c.Rip, &image, nullptr);
            void* data = nullptr;
            DWORD64 frame = 0;
            if (f) RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, c.Rip, f, &c, &data, &frame, nullptr);
            else c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp), c.Rsp += 8;
        }
        for (int i = 0; i < n && i < 14; i++) length += std::snprintf(text + length, sizeof text - std::size_t(length), " %llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(stack[i]) - base));
        std::printf("%s\n", text);
        std::fflush(stdout);
        if (crashFile[0]) {
            const HANDLE file = CreateFileW(crashFile, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            DWORD wrote = 0;
            if (file != INVALID_HANDLE_VALUE) WriteFile(file, text, DWORD(length), &wrote, nullptr), CloseHandle(file);
            MessageBoxW(nullptr, (std::wstring(L"" APP_NAME " has crashed. Details: ") + crashFile).c_str(), L"" APP_NAME, MB_ICONERROR);
        }
        return EXCEPTION_EXECUTE_HANDLER;
    });
}
