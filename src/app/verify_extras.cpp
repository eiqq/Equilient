// 바닐라에 없는 옵션: 안 쓰면 설정 파일이 바닐라와 같은지, 긴 채팅 기록이 맞고 빠른지, 링크를 바르게 알아보고 그림의 자리를 두는지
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
    check(zoom >= 0 && o.keys[zoom].key == 0 && !o.moreChatHistory, "처음에는 둘 다 꺼져 있다");
    for (const auto& l : before) check(l.find("equilient") == l.npos, "안 쓰면 설정 파일에 없다");
    o.keys.bind(zoom, KeyBinds::parse("key.keyboard.c")), o.moreChatHistory = true, o.zoomStrength = 7, o.linkPreviews = 2;
    check(saved(o).size() == before.size() + 4, "바꾼 것만 적는다");
    Options again;
    check(again.load(file) && again.moreChatHistory && again.zoomStrength == 7 && again.linkPreviews == 2 && again.keys[zoom].key == o.keys[zoom].key && again.keys[zoom].key != 0, "다시 읽는다");
    again.keys.reset(), again.moreChatHistory = false, again.set("equilient.zoom", "99"), again.set("equilient.linkPreviews", "0");  // 없는 배율이면 기본값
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
    h.previews.download = [&](const std::string& key) -> std::optional<Image> {
        asked++;
        for (int now = ++running, m = most; now > m && !most.compare_exchange_weak(m, now);) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        running--;
        if (key == "youtube/aaaaaaaaaaa") return {};
        return Image{320, 180, std::vector<std::uint8_t>(320 * 180 * 4, 255)};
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
    o.mode = 2, h.previewOptions(o), h.prepareChat(g, in), settle(), h.prepareChat(g, in);
    check(asked == 1 && rows() == 9, "자동이면 말 아래에 여덟 줄의 자리가 생긴다");
    const StyledText* row = h.visibleChatLine(0);
    check(row && row->at(0).style.clickEvent && row->at(0).style.clickEvent->string("url") == "https://youtu.be/dQw4w9WgXcQ", "그림의 자리는 누를 수 있다");
    check(h.pictureOn(0) && h.pictureOn(7) && !h.pictureOn(8), "그림과 글을 가린다");
    o.lines = 4, h.previewOptions(o), h.prepareChat(g, in), settle(), h.prepareChat(g, in);
    check(rows() == 5, "그림의 높이를 줄이면 자리도 준다");
    o.lines = 8, h.previewOptions(o), h.prepareChat(g, in);
    h.addChat(Component::literal("https://youtu.be/aaaaaaaaaaa"));
    h.prepareChat(g, in), settle(), h.prepareChat(g, in);
    check(rows() == 10, "못 받은 것은 자리를 만들지 않는다");
    o.mode = 0, h.previewOptions(o), h.prepareChat(g, in);
    check(rows() == 2, "끄면 자리도 없어진다");
    o.mode = 2, h.previewOptions(o);
    for (int i = 0; i < 300; i++) h.addChat(Component::literal("https://imgur.com/" + std::to_string(1000000 + i)));
    h.prepareChat(g, in), settle(), h.prepareChat(g, in);
    check(most <= 4 && !h.previews.busy(), "한꺼번에 많이 와도 넷씩 받는다");
    // ---- 팝업
    HudInput plain;
    LinkPreviews::Link open;
    auto show = [&] { h.draw(g, plain, Hud::Chat), settle(), h.draw(g, plain, Hud::Chat); };
    auto at = [&](double x, double y) { return open = {}, h.clickPopup(x, y, open); };
    h.clearChat(), o.mode = 3, h.previewOptions(o);
    h.addChat(Component::literal("https://youtu.be/dQw4w9WgXcQ")), show();
    // 640x360 에서 너비 30% = 192, 16:9 라 높이 108. 남는 자리의 75%, 50% = (336, 126)
    check(at(340, 200) && open.key == "youtube/dQw4w9WgXcQ" && !at(330, 200) && !at(340, 120), "팝업이 정한 자리에 뜨고 누르면 크게 본다");
    check(at(525, 128) && open.key.empty() && !at(340, 200), "x 를 누르면 닫힌다");
    show();
    check(!at(340, 200), "닫은 것은 다시 뜨지 않는다");
    for (const char* id : {"aaaaaaaaaa1", "aaaaaaaaaa2", "aaaaaaaaaa3", "aaaaaaaaaa4"}) h.addChat(Component::literal(std::string("https://youtu.be/") + id));
    show();
    check(at(340, 130) && open.key == "youtube/aaaaaaaaaa4" && at(340, 250) && open.key == "youtube/aaaaaaaaaa3", "새 것이 위에 쌓인다");
    h.closePopup(), show();
    check(at(340, 130) && open.key == "youtube/aaaaaaaaaa3", "키로 새 것부터 닫는다");
    for (int i = 0; i < 30 * 20 + 1; i++) h.tick(plain);
    show();
    check(!at(340, 130), "시간이 지나면 사라진다");
    // ---- 유튜브. 플레이어를 띄우는 일은 화면이 한다
    h.clearChat(), h.addChat(Component::literal("https://youtu.be/dQw4w9WgXcQ")), show();
    check(!h.video() && at(340, 200), "누르기 전에는 재생하지 않는다");
    open.url += "?t=43";
    check(h.playVideo(open), "유튜브는 재생할 수 있다"), show();
    auto playing = h.video();
    // 480x270 보다 작지 않게: 배율 2 에서 240x135. 위에 11 짜리 막대
    check(playing && playing->id == "dQw4w9WgXcQ" && playing->start == 43 && playing->box == GuiRect{300, 118, 240, 135}, "누르면 재생할 자리가 생긴다");
    for (int i = 0; i < 30 * 20 + 1; i++) h.tick(plain);
    show();
    check(h.video().has_value(), "재생하는 동안은 시간이 지나도 남는다");
    h.addChat(Component::literal("https://imgur.com/bC1CARn")), show();
    check(h.video() && h.video()->box == GuiRect{300, 118, 240, 135}, "새 팝업이 와도 영상은 제자리다");
    h.videoOver(false), show();
    check(!h.video() && at(340, 200) && open.key == "youtube/dQw4w9WgXcQ", "끝나면 썸네일로 돌아간다");
    h.playVideo(open), show();
    check(at(535, 110) && open.key.empty() && !h.video(), "x 를 누르면 영상도 닫힌다");
    h.playVideo(open = {"youtube/bbbbbbbbbbb", ""}), show(), h.videoOver(true), show();
    check(!h.playVideo(open) && !h.playVideo({"imgur/bC1CARn", ""}), "막아 둔 영상과 그림은 재생하지 않는다");
    h.clearChat(), o.autoplay = true, h.previewOptions(o), h.addChat(Component::literal("https://youtu.be/aaaaaaaaaa5")), show();
    check(h.video() && h.video()->id == "aaaaaaaaaa5", "자동이면 올라오자마자 재생한다");
    h.addChat(Component::literal("https://youtu.be/aaaaaaaaaa6")), show();
    check(h.video() && h.video()->id == "aaaaaaaaaa5", "보고 있는 것을 가로채지 않는다");
    h.clearChat(), o.mode = 2, h.previewOptions(o), h.addChat(Component::literal("https://youtu.be/aaaaaaaaaa7")), show();
    check(h.video() && h.video()->id == "aaaaaaaaaa7", "채팅 안에 보일 때도 자동으로 재생한다");
    h.clearChat(), o.mode = 0, h.previewOptions(o), h.addChat(Component::literal("https://youtu.be/aaaaaaaaaa8")), show();
    check(!h.video(), "미리보기를 끄면 재생하지 않는다");
    std::printf("말 1만 6천 개일 때 한 번에 %.2f µs\n", us);
}

static int network() {  // verify_extras net: 진짜 사이트에서 받아 본다
    LinkPreviews p;
    for (const char* key : {"youtube/dQw4w9WgXcQ", "+youtube/dQw4w9WgXcQ", "imgur/bC1CARn", "+imgur/bC1CARn", "x/440322224407314432", "+x/440322224407314432"}) {
        const auto t = std::chrono::steady_clock::now();
        std::string why = "없음";
        std::optional<Image> image;
        try { image = p.download(key); } catch (const std::exception& e) { why = e.what(); }
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t).count();
        bad += !image, std::printf("%s %s %s %lld ms\n", image ? "PASS" : "FAIL", key, image ? (std::to_string(image->width) + "x" + std::to_string(image->height)).c_str() : why.c_str(), static_cast<long long>(ms));
    }
    return bad;
}

int main(int argc, char**) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc > 1) return network();
    SetDllDirectoryW(L"dev\\natives");
    settings(), links(), history();
    std::printf("%d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("verify_extras: %s\n", e.what());
    return 1;
}
