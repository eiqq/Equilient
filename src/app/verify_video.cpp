// 유튜브 플레이어가 정말 켜지고, 재생되고, 닫히는지. 인터넷이 있어야 해서 check.py 에는 넣지 않는다. 창은 화면 밖에 둔다
//   verify_video [영상 번호]
#include "../video_player.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>

#include <cstdio>

#pragma comment(lib, "gdi32.lib")

using namespace mc;
using State = VideoPlayer::State;

static bool until(VideoPlayer& p, std::initializer_list<State> wanted, int ms) {
    for (const ULONGLONG end = GetTickCount64() + ULONGLONG(ms); GetTickCount64() < end;) {
        for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) TranslateMessage(&m), DispatchMessageW(&m);
        for (const State s : wanted) if (p.state() == s) return true;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
    return false;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    WNDCLASSW c{};
    c.lpfnWndProc = DefWindowProcW, c.lpszClassName = L"verify_video", c.hbrBackground = CreateSolidBrush(RGB(40, 90, 200));
    RegisterClassW(&c);
    const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, c.lpszClassName, L"", WS_POPUP, -4000, -4000, 1280, 720, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    int bad = 0;
    const auto check = [&](bool ok, const char* what) { bad += !ok, std::printf("%s %s\n", ok ? "PASS" : "FAIL", what), std::fflush(stdout); };
    {
        VideoPlayer p(window, "third_party/webview2/WebView2Loader.dll", std::filesystem::absolute("build/video/browser"));
        p.place(100, 100, 640, 360, true);
        ULONGLONG t = GetTickCount64();
        p.play(argc > 1 ? argv[1] : "dQw4w9WgXcQ", 43, 3);
        check(until(p, {State::Playing, State::Failed}, 25000) && p.state() == State::Playing, "재생된다");
        std::printf("     %llu ms\n", GetTickCount64() - t);
        const auto hears = [&](int percent) {
            for (t = GetTickCount64(); p.heard() != percent && GetTickCount64() - t < 4000;) until(p, {}, 50);
            return p.heard() == percent;
        };
        check(hears(3), "처음 정한 음량으로 나온다");
        p.setVolume(1);
        check(hears(1), "재생하는 중에 바꿔도 바로 먹는다");
        p.play("aaaaaaaaaaa", 0, 0);
        check(until(p, {State::Playing, State::Failed}, 20000) && p.state() == State::Failed, "없는 영상은 실패로 알린다");
        p.stop();
        check(p.state() == State::Closed, "닫힌다");
        VideoPlayer q(window, "third_party/webview2/없는것.dll", "build/video/browser");
        q.play("dQw4w9WgXcQ", 43, 0);
        check(q.state() == State::Failed, "WebView2 가 없으면 실패로 알린다");
    }
    DestroyWindow(window);
    return bad ? 1 : 0;
}
