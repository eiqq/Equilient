// 창: 가운데에 뜨는가, 마지막 크기를 기억하는가. 보이지 않는 데스크톱을 따로 만들어 거기에 띄운다
#include "../addons/addons.h"
#include "../display.h"

#include <cstdio>
#include <windows.h>

#pragma comment(lib, "user32")

using namespace mc;
static const addons::Addon kProbe{"probe", {"Probe", "Probe"}, {"", ""}, {}, {}, nullptr};
static const addons::Listed listed(kProbe);

int main() try {
    const HDESK away = CreateDesktopW(L"equilient-check", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!away || !SetThreadDesktop(away)) throw std::runtime_error("데스크톱을 만들지 못함");
    int bad = 0, count = 0;
    const auto check = [&](bool ok, const std::string& what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what.c_str()); };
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

        // 옵션과 애드온이 함께 쓰는 길 (display.h)
        const auto all = w.monitors();
        check(!all.empty() && std::count_if(all.begin(), all.end(), [](const Monitor& m) { return m.current; }) == 1 && !all[0].id.empty() && all[0].width > 0 && all[0].rate > 0, "모니터의 목록");
        Options options;
        options.fullscreen = false;
        int saved = 0;
        std::string followed;
        Display display(w, options, [&] { saved++; });
        display.follow = [&](const std::string& name) { followed += name + ";"; };
        const auto covers = [&] { settle(w); const auto now = client(w); return now[2] == mw && now[3] == mh; };
        check(display.mode() == Display::Windowed && addons::WindowHost::now == &display, "창으로 시작한다");
        display.mode(Display::Borderless);
        check(options.fullscreen && !options.exclusiveFullscreen && display.mode() == Display::Borderless && !covers() && !saved, "애드온이 시킨 것은 다음 프레임까지 미룬다");
        display.frame();
        check(covers() && saved == 1, "테두리 없는 전체 화면");
        display.frame();
        check(saved == 1, "바뀐 것이 없으면 다시 적지 않는다");
        display.toggle();
        check(!options.fullscreen && client(w)[2] == grown[2] && saved == 2, "F11 로 창으로 돌아온다");
        check(!display.monitor("그런 모니터는 없다") && display.monitor().empty() && display.monitor(all[0].id) && display.monitor() == all[0].id, "있는 모니터만 고른다");
        display.toggle();
        check(covers(), "고른 모니터에서 전체 화면이 된다");
        display.toggle(), settle(w);
        check(client(w)[2] == grown[2] && options.get("equilient.monitor") == all[0].id, "고른 모니터를 기억하고 창으로 돌아온다");
        display.habits({true, true, "제목"}), display.toggle(), settle(w);
        check(covers() && display.title("원래") == "제목", "마우스를 가두고 제목을 바꾼 채로");
        display.habits({}), display.toggle(), settle(w);
        check(display.title("원래") == "원래", "버릇을 물린다");
        // 월드에 들어갈 때의 모양 (window.start 의 join)
        display.frame(), display.start("probe", Display::Entering, Display::Borderless), saved = 0;  // 모니터를 고른 것이 아직 남아 있다
        display.entered(), display.frame();
        check(!options.fullscreen && !saved, "꺼 둔 애드온이 정한 모양은 쓰지 않는다");
        addons::enable({"probe"});
        display.entered(), display.frame();
        check(covers() && saved == 1, "켜 둔 애드온이 정한 모양으로 한 번 맞춘다");
        display.toggle(), display.frame(), settle(w);
        check(client(w)[2] == grown[2] && !options.fullscreen, "그 뒤에 F11 로 바꾼 것은 그대로 둔다");
        w.setFullscreen(true), settle(w);  // 창만 적힌 것과 달라졌다
        display.start("probe", Display::Entering, Display::Windowed), display.entered(), display.frame(), settle(w);
        check(client(w)[2] == grown[2], "적힌 모양과 같아도 창을 다시 맞춘다");
        display.start("probe", Display::Entering, std::nullopt), saved = 0, display.entered(), display.frame();
        check(!saved, "물리면 맞추지 않는다");
        addons::enable({});
        const int before = saved;
        display.option("gamma", "1.0"), display.option("renderDistance", "7"), display.option("gamma", "0.25");
        check(options.get("renderDistance") != "7" && followed.empty(), "설정도 다음 프레임에");
        display.frame();
        check(options.renderDistance == 7 && options.get("gamma") == "0.25" && followed == "gamma;renderDistance;" && saved == before + 1, "한꺼번에 바꾸고 한 번 적는다: " + followed);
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
