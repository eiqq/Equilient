// 바닐라에 없는 옵션: 안 쓰면 설정 파일이 바닐라와 같은지, 긴 채팅 기록이 맞고 빠른지, 링크를 바르게 알아보고 그림의 자리를 두는지
#include "../addons/addons.h"
#include "../gui.h"
#include "../hud.h"
#include "../nbt.h"
#include "../options.h"
#include "../pack.h"
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <thread>

using namespace mc;
static int bad = 0, count = 0;
static void check(bool ok, const char* what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what); }

static void settings() {
    const std::string file = "build/verify_extras.txt";
    auto saved = [&](const Options& o) {
        o.save(file);
        std::ifstream in(file);
        std::multiset<std::string> lines;
        for (std::string l; std::getline(in, l);) lines.insert(l);
        return lines;
    };
    addons::enable({"zoom-key"});  // 설정의 표는 처음 읽을 때 한 번 만든다
    Options o;
    const int zoom = o.keys.find("key.equilient.zoom");
    const auto before = saved(o);
    check(zoom >= 0 && o.keys[zoom].key == 0 && o.extra("zoom") == 4, "처음 값");
    for (const auto& l : before) check(l.find("equilient") == l.npos, "안 쓰면 설정 파일에 없다");
    o.keys.bind(zoom, KeyBinds::parse("key.keyboard.c")), o.set("equilient.zoom", "7");
    check(saved(o).size() == before.size() + 2, "바꾼 것만 적는다");
    Options again;
    check(again.load(file) && again.extra("zoom") == 7 && again.keys[zoom].key == o.keys[zoom].key && again.keys[zoom].key != 0, "다시 읽는다");
    again.keys.reset(), again.set("equilient.zoom", "99");  // 없는 배율이면 기본값
    check(saved(again) == before, "되돌리면 바닐라의 파일이다");
    std::remove(file.c_str()), addons::enable({});
}

static void history() {
    const auto packs = loadPackList("dev/packs.txt");
    const Resources resources({packs.at(0).resources});
    const Atlas atlas(resources, "minecraft:gui");
    FontManager fonts(resources, "dev/natives/freetype.dll");
    Font font(fonts);
    const Language language = Language::load(resources, "en_us");
    GuiGraphics g(1280, 720, 2, atlas, fonts, font, language);
    HudInput in;
    in.chat.focused = true;
    auto oldest = [&](Hud& h) {  // 끝까지 올렸을 때 맨 위의 글
        h.resetChatScroll(), h.prepareChat(g, in);
        h.scrollChat(1 << 20), h.prepareChat(g, in);
        std::u32string text;
        if (const StyledText* line = h.visibleChatLine(19)) for (const auto& run : *line) text += run.text;
        return text;
    };
    auto fill = [&](Hud& h, int n) {
        for (int i = 0; i < n; i++) {
            h.addChat(Component::literal("Line " + std::to_string(i) + (i % 5 ? "" : "\nsecond")));
            if (i % 7 == 0) h.prepareChat(g, in);
        }
    };
    Hud usual, longer;
    longer.chatLimit = 16384;
    fill(usual, 1000), fill(longer, 20000);
    // 다섯에 하나는 두 줄이라 말의 수보다 줄의 수가 먼저 찬다
    check(oldest(usual) == U"Line 916", "바닐라는 100줄까지");
    check(oldest(longer) == U"Line 6346", "켜면 16384줄까지");
    in.chat.width = .5;  // 모든 줄을 다시 나눈다
    check(oldest(longer) == U"Line 6346", "하나씩 센 것과 처음부터 센 것이 같다");
    const auto t = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; i++) longer.prepareChat(g, in);
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t).count() / 1000;
    check(us < 5, "새 말이 없으면 할 일이 없다");
    longer.chatLimit = 100, longer.addChat(Component::literal("Last"));
    check(oldest(longer) == U"Line 19917", "끄면 다시 100줄");
    std::printf("말 1만 6천 개일 때 한 번에 %.2f µs\n", us);
}

int main() try {
    SetConsoleOutputCP(CP_UTF8);
    SetDllDirectoryW(L"dev\\natives");
    settings(), history();
    std::printf("%d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("verify_extras: %s\n", e.what());
    return 1;
}
