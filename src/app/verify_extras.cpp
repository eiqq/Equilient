// 바닐라에 없는 옵션: 안 쓰면 설정 파일이 바닐라와 같은지, 긴 채팅 기록이 맞고 빠른지, 링크를 바르게 알아보고 그림의 자리를 두는지
#include "../addons.h"
#include "../gui.h"
#include "../hud.h"
#include "../link_previews.h"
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
    Options o;
    const int zoom = o.keys.find("key.equilient.zoom");
    const auto before = saved(o);
    check(zoom >= 0 && o.keys[zoom].key == 0 && !o.moreChatHistory && o.extra("linkPreviews") == 3 && o.extra("previewSound") == 1 && o.extra("popupX") == 75, "처음 값");
    check(o.get("key_key.equilient.previews") == "key.keyboard.minus", "미리보기를 켜고 끄는 키는 처음부터 -");
    for (const auto& l : before) check(l.find("equilient") == l.npos, "안 쓰면 설정 파일에 없다");
    o.keys.bind(zoom, KeyBinds::parse("key.keyboard.c")), o.moreChatHistory = true, o.zoomStrength = 7, o.extras["linkPreviews"] = 2, o.extras["previewSound"] = 0;
    check(saved(o).size() == before.size() + 5, "바꾼 것만 적는다");
    Options again;
    check(again.load(file) && again.moreChatHistory && again.zoomStrength == 7 && again.extra("linkPreviews") == 2 && again.extra("previewSound") == 0 && again.keys[zoom].key == o.keys[zoom].key && again.keys[zoom].key != 0, "다시 읽는다");
    again.keys.reset(), again.moreChatHistory = false, again.set("equilient.zoom", "99"), again.set("equilient.linkPreviews", "9"), again.set("equilient.previewSound", "true");  // 없는 배율이면 기본값
    check(saved(again) == before, "되돌리면 바닐라의 파일이다");
    std::remove(file.c_str());
}

static void links() {
    const std::pair<const char*, const char*> kLinks[] = {
        {"https://www.youtube.com/watch?v=dQw4w9WgXcQ", "youtube/dQw4w9WgXcQ"}, {"https://youtu.be/dQw4w9WgXcQ?t=42", "youtube/dQw4w9WgXcQ"},
        {"youtube.com/watch?list=PL123&v=dQw4w9WgXcQ&index=2", "youtube/dQw4w9WgXcQ"}, {"https://m.youtube.com/shorts/aB3_-fGhIjK", "youtube/aB3_-fGhIjK"},
        {"https://music.youtube.com/watch?v=dQw4w9WgXcQ", "youtube/dQw4w9WgXcQ"}, {"(https://youtu.be/dQw4w9WgXcQ)", "youtube/dQw4w9WgXcQ"},
        {"https://i.imgur.com/bC1CARn.png", "imgur/bC1CARn"}, {"https://i.imgur.com/bC1CARnl.jpg", "imgur/bC1CARn"}, {"https://imgur.com/bC1CARn", "imgur/bC1CARn"},
        {"https://imgur.com/a/aBcDeFg", "album/a/aBcDeFg"}, {"https://imgur.com/gallery/some-title-aBcDeFg", "album/gallery/some-title-aBcDeFg"},
        {"https://x.com/TheEllenShow/status/440322224407314432", "x/440322224407314432"}, {"https://twitter.com/i/web/status/440322224407314432?s=20", "x/440322224407314432"},
        {"https://fxtwitter.com/a/status/440322224407314432/photo/1", "x/440322224407314432"},
        // 우리가 여는 곳이 아니거나 번호가 이상한 것
        {"https://netflix.com/a/status/123", ""}, {"https://evil.example/youtu.be/dQw4w9WgXcQ", ""}, {"https://youtube.com.evil.example/watch?v=dQw4w9WgXcQ", ""}, {"https://youtu.be/short", ""},
        {"https://www.youtube.com/@channel", ""}, {"https://x.com/TheEllenShow", ""}, {"https://x.com/a/status/12a", ""}, {"https://imgur.com/", ""}, {"https://i.imgur.com/../../x", ""}, {"hello", ""}, {"", ""}};
    for (const auto& [url, key] : kLinks) check(LinkPreviews::keyOf(url) == key, url);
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
    // ---- 링크의 그림. 받는 일은 흉내 낸다
    std::atomic<int> running{0}, most{0}, asked{0};
    Hud h;
    h.previews.download = [&](const std::string& key) -> std::optional<LinkPreviews::Picture> {
        asked++;
        for (int now = ++running, m = most; now > m && !most.compare_exchange_weak(m, now);) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        running--;
        if (key == "youtube/aaaaaaaaaaa") return {};
        return LinkPreviews::Picture{Image{320, 180, std::vector<std::uint8_t>(320 * 180 * 4, 255)}, {}};
    };
    auto settle = [&] {
        for (int i = 0; i < 2000 && h.previews.busy(); i++) h.previews.poll([](const std::string&, const Image&) {}), std::this_thread::sleep_for(std::chrono::milliseconds(1));
    };
    auto rows = [&] { int n = 0; while (h.visibleChatLine(n)) n++; return n; };
    in.chat.width = 1;
    h.addChat(Component::literal("\u00a79https://youtu.be/dQw4w9WgXcQ"));
    h.prepareChat(g, in), settle(), h.prepareChat(g, in);
    check(asked == 0 && rows() == 1, "꺼져 있으면 아무것도 받지 않는다");
    Hud::PreviewOptions o;
    o.mode = 1, h.previewOptions(o), h.prepareChat(g, in), settle(), h.prepareChat(g, in);
    check(asked == 0 && rows() == 1, "가리킬 때만이면 가리키기 전에는 받지 않는다");
    o.mode = 2, h.previewOptions(o), h.prepareChat(g, in);
    check(rows() == 9, "채팅 안이면 말 아래에 여덟 줄의 자리가 바로 생긴다. 다 받기 전에도");
    settle(), h.prepareChat(g, in);
    check(asked == 1 && rows() == 9, "다 받아도 자리는 그대로다");
    const StyledText* row = h.visibleChatLine(0);
    check(row && row->at(0).style.clickEvent && row->at(0).style.clickEvent->string("url") == "https://youtu.be/dQw4w9WgXcQ", "그림의 자리는 누를 수 있다");
    check(h.pictureOn(0) && h.pictureOn(7) && !h.pictureOn(8), "그림과 글을 가린다");
    o.lines = 4, h.previewOptions(o), h.prepareChat(g, in);
    check(rows() == 5, "그림의 높이를 줄이면 자리도 준다");
    o.lines = 8, o.mode = 0, h.previewOptions(o), h.prepareChat(g, in);
    check(rows() == 1, "끄면 자리도 없어진다");
    o.mode = 2, h.previewOptions(o);
    for (int i = 0; i < 300; i++) h.addChat(Component::literal("https://imgur.com/" + std::to_string(1000000 + i)));
    h.prepareChat(g, in), settle(), h.prepareChat(g, in);
    check(most <= 4 && !h.previews.busy(), "한꺼번에 많이 와도 넷씩 받는다");
    // ---- 팝업. 640x360 에서 가운데는 75%, 50% = (480, 180). 320x180 짜리 그림은 250 에 맞춰 250x140, 틀은 260x171
    HudInput plain;
    plain.millis = 1000;
    LinkPreviews::Link open;
    int rings = 0;
    h.chime = [&] { rings++; };
    auto paint = [&] { h.draw(g, plain, Hud::Chat); };
    auto show = [&] { paint(), settle(), paint(), plain.millis += 400, paint(); };
    auto at = [&](double x, double y) { return open = {}, h.clickPopup(x, y, open); };
    auto say = [&](const char* text) { h.addChat(Component::literal(text)), show(); };
    h.clearChat(), o.mode = 3, h.previewOptions(o);
    say("<Steve> https://youtu.be/dQw4w9WgXcQ");
    check(rings == 1 && at(357, 120) && open.key == "youtube/dQw4w9WgXcQ" && open.text == "<Steve> https://youtu.be/dQw4w9WgXcQ" && at(603, 253) && !at(340, 180) && !at(480, 90), "정한 자리에 뜨고, 그림을 누르면 연다");
    check(at(360, 104) && open.key.empty() && h.dragPopup(160, 134), "머리줄을 잡아 끈다");
    h.dropPopup(), show();
    check(!h.dragPopup(300, 300) && at(160, 200) && !open.key.empty() && !at(500, 200), "놓은 자리에 남는다");
    h.dropPopup(), h.clearChat();
    say("https://youtu.be/aaaaaaaaaa1"), say("https://youtu.be/aaaaaaaaaa2");
    check(at(400, 200) && open.key == "youtube/aaaaaaaaaa2" && at(357, 125) && open.key == "youtube/aaaaaaaaaa1", "새 것이 오른쪽 아래로 어긋나게 위에 쌓인다");
    check(at(620, 124) && open.key.empty(), "Close");
    show();
    check(at(400, 200) && open.key == "youtube/aaaaaaaaaa1", "닫은 것은 사라진다");
    say("https://youtu.be/aaaaaaaaaa3"), h.closePopup(), show();
    check(at(400, 200) && open.key == "youtube/aaaaaaaaaa1", "키로 새 것부터 닫는다");
    plain.millis += 30000, paint();
    check(!at(400, 200), "시간이 지나면 사라진다");
    // ---- 유튜브. 플레이어를 띄우는 일은 화면이 한다
    say("https://youtu.be/dQw4w9WgXcQ?t=43");
    check(!h.video() && at(400, 200), "누르기 전에는 재생하지 않는다");
    check(h.playVideo(open), "유튜브는 재생할 수 있다"), show();
    const auto playing = h.video();
    check(playing && playing->id == "dQw4w9WgXcQ" && playing->start == 43 && playing->box == GuiRect{355, 115, 250, 140}, "그 팝업에서 재생한다");
    plain.millis += 31000, paint();
    check(h.video().has_value(), "재생하는 동안은 시간이 지나도 남는다");
    say("https://imgur.com/bC1CARn");
    check(h.video() && h.video()->box == GuiRect{355, 115, 250, 140} && at(200, 200) && open.key == "imgur/bC1CARn", "새 팝업은 영상을 피해 옆에 뜬다");
    h.videoOver(false), show();
    check(!h.video() && at(357, 118) && open.key == "youtube/dQw4w9WgXcQ", "끝나면 썸네일로 돌아간다");
    h.playVideo(open = {"youtube/bbbbbbbbbbb", "", ""}), show(), h.videoOver(true), show();
    check(!h.playVideo(open) && !h.playVideo({"imgur/bC1CARn", "", ""}), "막아 둔 영상과 그림은 재생하지 않는다");
    h.clearChat(), o.autoplay = true, h.previewOptions(o), say("https://youtu.be/aaaaaaaaaa5");
    check(h.video() && h.video()->id == "aaaaaaaaaa5", "자동이면 올라오자마자 재생한다");
    say("https://youtu.be/aaaaaaaaaa6");
    check(h.video() && h.video()->id == "aaaaaaaaaa5", "보고 있는 것을 가로채지 않는다");
    h.closePopup(), h.closePopup(), show();
    check(!h.video(), "영상도 키로 닫힌다");
    h.clearChat(), o.mode = 0, h.previewOptions(o), rings = 0, say("https://youtu.be/aaaaaaaaaa8");
    check(!h.video() && !rings, "미리보기를 끄면 조용하다");
    std::printf("말 1만 6천 개일 때 한 번에 %.2f µs\n", us);
}

static int network() {  // verify_extras net: 진짜 사이트에서 받아 본다
    LinkPreviews p;
    for (const char* key : {"youtube/dQw4w9WgXcQ", "+youtube/dQw4w9WgXcQ", "imgur/bC1CARn", "+imgur/bC1CARn", "x/440322224407314432", "+x/440322224407314432"}) {
        const auto t = std::chrono::steady_clock::now();
        std::string why = "없음";
        std::optional<LinkPreviews::Picture> got;
        try { got = p.download(key); } catch (const std::exception& e) { why = e.what(); }
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t).count();
        bad += !got, std::printf("%s %s %s %lld ms\n", got ? "PASS" : "FAIL", key, got ? (std::to_string(got->image.width) + "x" + std::to_string(got->image.height) + ", " + std::to_string(got->file.size() / 1024) + " KB").c_str() : why.c_str(), static_cast<long long>(ms));
    }
    return bad;
}

int main(int argc, char**) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc > 1) return network();
    SetDllDirectoryW(L"dev\\natives");
    addons::enable({"previews"});  // 설정의 표를 만들기 전에
    settings(), links(), history();
    std::printf("%d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("verify_extras: %s\n", e.what());
    return 1;
}
