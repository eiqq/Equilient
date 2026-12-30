// 유튜브 플레이어가 정말 켜지고, 재생되고, 닫히는지. 인터넷이 있어야 해서 check.py 에는 넣지 않는다. 창은 화면 밖에 둔다
//   verify_video [영상 번호]
#include "../addons/video_player.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cmath>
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
    double longest = 0;
    const auto check = [&](bool ok, const char* what) { bad += !ok, std::printf("%s %s\n", ok ? "PASS" : "FAIL", what), std::fflush(stdout); };
    {
        VideoPlayer p(window, "third_party/webview2/WebView2Loader.dll", std::filesystem::absolute("build/video/browser"));
        p.place(100, 100, 640, 360, true);
        ULONGLONG t = GetTickCount64();
        p.play(argc > 1 ? argv[1] : "dQw4w9WgXcQ", 43, 0);  // 제작자가 옆에서 게임을 한다
        check(until(p, {State::Playing, State::Failed}, 25000) && p.state() == State::Playing, "재생된다");
        std::printf("     %llu ms\n", GetTickCount64() - t);
        const auto hears = [&](int percent) {
            for (t = GetTickCount64(); p.heard() != percent && GetTickCount64() - t < 4000;) until(p, {}, 50);
            return p.heard() == percent;
        };
        check(hears(0), "처음 정한 음량으로 나온다");
        p.setVolume(1);
        check(hears(1), "재생하는 중에 바꿔도 바로 먹는다");
        until(p, {}, 600);
        const double at = p.time();
        until(p, {}, 1000);
        check(at >= 43 && at < 75 && p.time() > at + .6 && p.time() < at + 1.6, "지금 자리를 알고 흐른다");
        p.seek(120), until(p, {}, 2500);
        check(p.time() >= 120 && p.time() < 124, "자리를 옮긴다");
        p.place(100, 100, 640, 360, false);
        check(until(p, {State::Paused}, 3000), "숨기면 멈춘다");
        const double stopped = p.time();
        until(p, {}, 700);
        check(std::abs(p.time() - stopped) < .3, "멈춘 동안 자리가 그대로다");
        p.place(100, 100, 640, 360, true);
        check(until(p, {State::Playing}, 3000), "보이면 이어진다");
        // 게임을 붙잡는 시간. 부르는 스레드가 기다린 것만 잰다
        const auto cost = [&](const char* what, const auto& call) {
            LARGE_INTEGER a, b, f;
            QueryPerformanceFrequency(&f), QueryPerformanceCounter(&a), call(), QueryPerformanceCounter(&b);
            const double ms = double(b.QuadPart - a.QuadPart) * 1000 / double(f.QuadPart);
            std::printf("     %-8s %7.2f ms\n", what, ms);
            longest = std::max(longest, ms);
            until(p, {}, 400);
        };
        for (int i = 0; i < 3; i++) cost("숨기기", [&] { p.place(100, 100, 640, 360, false); }), cost("보이기", [&] { p.place(100, 100, 640, 360, true); }), cost("옮기기", [&] { p.place(120 + i, 100, 640, 360, true); });
        cost("닫기", [&] { p.stop(); });
        cost("켜기", [&] { p.play("dQw4w9WgXcQ", 43, 0); });
        until(p, {State::Playing}, 20000);
        check(longest < .5, "게임을 붙잡지 않는다");
        p.play("aaaaaaaaaaa", 0, 0);
        check(until(p, {State::Playing, State::Failed}, 20000) && p.state() == State::Failed, "없는 영상은 실패로 알린다");
        p.stop();
        check(p.state() == State::Closed, "닫힌다");
        {  // 창에 띄우지 않고 그림으로
            VideoPlayer drawn(window, "third_party/webview2/WebView2Loader.dll", std::filesystem::absolute("build/video/browser"), 720);
            drawn.place(0, 0, 1, 1, true), drawn.play("dQw4w9WgXcQ", 60, 0);
            check(until(drawn, {State::Playing, State::Failed}, 25000) && drawn.state() == State::Playing, "그림으로도 재생된다");
            until(drawn, {}, 4000);
            Image now, before;
            int came = 0, moved = 0, bright = 0;
            double longer = 0;
            for (const ULONGLONG end = GetTickCount64() + 3000; GetTickCount64() < end; until(drawn, {}, 5)) {
                LARGE_INTEGER a, b, f;
                QueryPerformanceFrequency(&f), QueryPerformanceCounter(&a);
                const bool got = drawn.picture(now);
                QueryPerformanceCounter(&b), longer = std::max(longer, double(b.QuadPart - a.QuadPart) * 1000 / double(f.QuadPart));
                if (!got) continue;
                came++, moved += !before.rgba.empty() && before.rgba != now.rgba;
                before = now;
            }
            for (std::size_t i = 0; i < before.rgba.size(); i += 4) bright += before.rgba[i] + before.rgba[i + 1] + before.rgba[i + 2] > 120;
            std::printf("     3초에 %d장, 바뀐 것 %d장, 밝은 점 %d%%, 게임이 받는 데 가장 긴 것 %.2f ms\n", came, moved, before.rgba.empty() ? 0 : int(bright * 100.0 / double(before.rgba.size() / 4)), longer);
            check(before.width == 1280 && before.height == 720 && moved > 45 && bright > 1280 * 720 / 4, "장면이 그림으로 온다");
            if (!before.rgba.empty()) before.save("build/video/picture.png");
            drawn.place(0, 0, 1, 1, false);
            check(until(drawn, {State::Paused}, 3000), "안 보이면 멈춘다");
        }
        VideoPlayer q(window, "third_party/webview2/없는것.dll", "build/video/browser");
        q.play("dQw4w9WgXcQ", 43, 0);
        check(until(q, {State::Failed}, 5000), "WebView2 가 없으면 실패로 알린다");
    }
    DestroyWindow(window);
    return bad ? 1 : 0;
}
