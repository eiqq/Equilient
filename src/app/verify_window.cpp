// 창: 가운데에 뜨는가, 마지막 크기를 기억하는가. 보이지 않는 데스크톱을 따로 만들어 거기에 띄운다
#include "../window.h"

#include <cstdio>
#include <windows.h>

#pragma comment(lib, "user32")

using namespace mc;

int main() try {
    const HDESK away = CreateDesktopW(L"equilient-check", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!away || !SetThreadDesktop(away)) throw std::runtime_error("데스크톱을 만들지 못함");
    int bad = 0, count = 0;
    const auto check = [&](bool ok, const char* what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what); };
    const auto client = [](Window& w) {
        const HWND h = static_cast<HWND>(w.handle());
        RECT r{};
        POINT at{};
        GetClientRect(h, &r), ClientToScreen(h, &at);
        return std::array<int, 4>{int(at.x), int(at.y), int(r.right), int(r.bottom)};
    };
    const auto settle = [](Window& w) { for (int i = 0; i < 20; i++) w.poll(), Sleep(10); };
    const auto is = [](const Window& w, int width, int height, bool maximized) { return w.placement.width == width && w.placement.height == height && w.placement.maximized == maximized; };
    {
        Window w("dev/natives", "check", 854, 480);
        const auto [mw, mh] = w.desktop();
        w.show(), settle(w);
        check(client(w) == std::array<int, 4>{(mw - 854) / 2, (mh - 480) / 2, 854, 480}, "주 모니터의 가운데");
        check(is(w, 854, 480, false), "처음 크기");
        const HWND h = static_cast<HWND>(w.handle());
        RECT r{0, 0, 1000, 600};
        AdjustWindowRectEx(&r, DWORD(GetWindowLongW(h, GWL_STYLE)), FALSE, DWORD(GetWindowLongW(h, GWL_EXSTYLE)));
        SetWindowPos(h, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE), settle(w);
        const auto grown = client(w);
        check(grown[2] > 900 && is(w, grown[2], grown[3], false), "늘린 크기");
        ShowWindow(h, SW_MAXIMIZE), settle(w);
        check(is(w, grown[2], grown[3], true), "최대화해도 그 전의 크기를 안다");
        ShowWindow(h, SW_MINIMIZE), settle(w);
        check(is(w, grown[2], grown[3], true), "최대화한 것을 최소화");
        ShowWindow(h, SW_RESTORE), settle(w);
        check(is(w, grown[2], grown[3], true), "최소화한 것을 되돌리면 최대화");
        ShowWindow(h, SW_RESTORE), settle(w);
        check(is(w, grown[2], grown[3], false), "최대화를 푼다");
        w.setFullscreen(true), settle(w);
        check(is(w, grown[2], grown[3], false), "전체 화면의 크기는 적지 않는다");
        w.setFullscreen(false), settle(w);
        check(is(w, grown[2], grown[3], false) && client(w)[2] == grown[2], "전체 화면에서 나온다");
    }
    {
        Window w("dev/natives", "check", 900, 500);
        w.show(true), settle(w);
        check(IsZoomed(static_cast<HWND>(w.handle())) && is(w, 900, 500, true), "최대화한 채로 연다");
    }
    {
        Window w("dev/natives", "check", 9000, 9000, false, false, true);
        const auto [mw, mh] = w.desktop();
        w.show(), settle(w);
        RECT r{};
        GetWindowRect(static_cast<HWND>(w.handle()), &r);
        const auto now = client(w);
        check(now[2] <= mw && now[1] > 0 && r.top >= 0 && now[1] + now[3] <= mh && now[2] > mw / 2, "모니터보다 큰 기억은 제목 줄까지 보이게 줄인다");
    }
    {
        Window probe("dev/natives", "check", 320, 240, true);
        const auto [mw, mh] = probe.desktop();
        Window w("dev/natives", "check", mw, mh);
        w.show(), settle(w);
        check(client(w) == std::array<int, 4>{0, 0, mw, mh}, "모니터만 한 크기를 고르면 화면에 꼭 맞는다");
    }
    std::printf("%s %d개 중 틀린 것 %d개\n", bad ? "실패" : "통과", count, bad);
    return bad != 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 1;
}
