// 링크 미리보기 애드온 (src/addons/previews): 설정, 링크를 바르게 알아보는지, 그림의 자리와 팝업과 영상
//   verify_previews       받는 일은 흉내 낸다
//   verify_previews net   진짜 사이트에서 받아 본다
#include "../addons/addons.h"
#include "../addons/previews/previews.h"
#include "../game.h"
#include "../hud.h"
#include "../interaction.h"
#include "../nbt.h"
#include "../options.h"
#include "../pack.h"
#include "../screen.h"
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <thread>

using namespace mc;
static int bad = 0, count = 0;
static void check(bool ok, const char* what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what); }

static void settings() {
    const std::string file = "build/verify_previews.txt";
    const auto saved = [&](const Options& o) {
        o.save(file);
        std::ifstream in(file);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    Options o, again;
    const std::string before = saved(o);
    check(o.extra("linkPreviews") == 3 && o.extra("previewSound") == 1 && o.extra("popupX") == 75 && before.find("equilient.") == before.npos, "처음 값. 바꾸지 않은 것은 적지 않는다");
    check(o.get("key_key.equilient.previews") == "key.keyboard.minus", "켜고 끄는 키는 처음부터 -");
    o.extras["linkPreviews"] = 2, o.extras["previewSound"] = 0;
    check(saved(o).find("equilient.linkPreviews:2") != before.npos && again.load(file) && again.extra("linkPreviews") == 2 && again.extra("previewSound") == 0, "바꾼 것이 남는다");
    again.set("equilient.linkPreviews", "9"), again.set("equilient.previewSound", "true");
    check(saved(again) == before, "이상한 값이면 처음 값");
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

static void popups() {
    const auto packs = loadPackList("dev/packs.txt");
    const Resources resources({packs.at(0).resources});
    const Atlas atlas(resources, "minecraft:gui");
    FontManager fonts(resources, "dev/natives/freetype.dll");
    Font font(fonts);
    const Language language = Language::load(resources, "en_us");
    GuiGraphics g(1280, 720, 2, atlas, fonts, font, language);
    HudInput in;
    in.chat.focused = true;
    std::atomic<int> running{0}, most{0}, asked{0};
    Game game("data", nullptr);
    Interaction play(game);
    Options options;
    ScreenHost host{game, play, options};
    int rings = 0;
    host.sound = [&](const std::string&, float, float) { rings++; };
    Hud h;
    auto made = std::make_unique<addons::Previews>(ChatPlace{host, nullptr, "build", {}});
    addons::Previews& p = *made;
    h.guests.push_back(std::move(made));
    auto show = [&](const addons::Previews::Shown& o) { if (p.show(o)) h.relayChat(); };
    p.pictures.download = [&](const std::string& key) -> std::optional<LinkPreviews::Picture> {
        asked++;
        for (int now = ++running, m = most; now > m && !most.compare_exchange_weak(m, now);) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        running--;
        if (key == "youtube/aaaaaaaaaaa") return {};
        return LinkPreviews::Picture{Image{320, 180, std::vector<std::uint8_t>(320 * 180 * 4, 255)}, {}};
    };
    auto settle = [&] {
        for (int i = 0; i < 2000 && p.pictures.busy(); i++) p.pictures.poll([](const std::string&, const Image&) {}), std::this_thread::sleep_for(std::chrono::milliseconds(1));
    };
    auto rows = [&] { int n = 0; while (h.visibleChatLine(n)) n++; return n; };
    in.chat.width = 1;
    h.addChat(Component::literal("\u00a79https://youtu.be/dQw4w9WgXcQ"));
    h.prepareChat(g, in), settle(), h.prepareChat(g, in);
    check(asked == 0 && rows() == 1, "꺼져 있으면 아무것도 받지 않는다");
    addons::Previews::Shown o;
    o.mode = 1, show(o), h.prepareChat(g, in), settle(), h.prepareChat(g, in);
    check(asked == 0 && rows() == 1, "가리킬 때만이면 가리키기 전에는 받지 않는다");
    o.mode = 2, show(o), h.prepareChat(g, in);
    check(rows() == 9, "채팅 안이면 말 아래에 여덟 줄의 자리가 바로 생긴다. 다 받기 전에도");
    settle(), h.prepareChat(g, in);
    check(asked == 1 && rows() == 9, "다 받아도 자리는 그대로다");
    const StyledText* row = h.visibleChatLine(0);
    check(row && row->at(0).style.clickEvent && row->at(0).style.clickEvent->string("url") == "https://youtu.be/dQw4w9WgXcQ", "그림의 자리는 누를 수 있다");
    check(h.pressChat({-9, -9, 1}, 0) && h.pressChat({-9, -9, 1}, 7) && !h.pressChat({-9, -9, 1}, 8) && !h.pressChat({-9, -9, 1}, -1), "그림과 글을 가린다"), p.cleared();
    o.lines = 4, show(o), h.prepareChat(g, in);
    check(rows() == 5, "그림의 높이를 줄이면 자리도 준다");
    o.lines = 8, o.mode = 0, show(o), h.prepareChat(g, in);
    check(rows() == 1, "끄면 자리도 없어진다");
    o.mode = 2, show(o);
    for (int i = 0; i < 300; i++) h.addChat(Component::literal("https://imgur.com/" + std::to_string(1000000 + i)));
    h.prepareChat(g, in), settle(), h.prepareChat(g, in);
    check(most <= 4 && !p.pictures.busy(), "한꺼번에 많이 와도 넷씩 받는다");
    // ---- 팝업. 640x360 에서 가운데는 75%, 50% = (480, 180). 320x180 짜리 그림은 250 에 맞춰 250x140, 틀은 260x171
    HudInput plain;
    plain.millis = 1000;
    LinkPreviews::Link open;
    rings = 0;
    auto paint = [&] { h.draw(g, plain, Hud::Chat); };
    auto wait = [&] { paint(), settle(), paint(), plain.millis += 400, paint(); };
    auto at = [&](double x, double y) { return open = {}, p.click(x, y, open); };
    auto say = [&](const char* text) { h.addChat(Component::literal(text)), wait(); };
    h.clearChat(), o.mode = 3, show(o);
    say("<Steve> https://youtu.be/dQw4w9WgXcQ");
    check(rings == 1 && at(357, 120) && open.key == "youtube/dQw4w9WgXcQ" && open.text == "<Steve> https://youtu.be/dQw4w9WgXcQ" && at(603, 253) && !at(340, 180) && !at(480, 90), "정한 자리에 뜨고, 그림을 누르면 연다");
    check(at(360, 104) && open.key.empty() && p.dragged(160, 134), "머리줄을 잡아 끈다");
    p.released(), wait();
    check(!p.dragged(300, 300) && at(160, 200) && !open.key.empty() && !at(500, 200), "놓은 자리에 남는다");
    p.released(), h.clearChat();
    say("https://youtu.be/aaaaaaaaaa1"), say("https://youtu.be/aaaaaaaaaa2");
    check(at(400, 200) && open.key == "youtube/aaaaaaaaaa2" && at(357, 125) && open.key == "youtube/aaaaaaaaaa1", "새 것이 오른쪽 아래로 어긋나게 위에 쌓인다");
    check(at(620, 124) && open.key.empty(), "Close");
    wait();
    check(at(400, 200) && open.key == "youtube/aaaaaaaaaa1", "닫은 것은 사라진다");
    say("https://youtu.be/aaaaaaaaaa3"), p.close(), wait();
    check(at(400, 200) && open.key == "youtube/aaaaaaaaaa1", "키로 새 것부터 닫는다");
    plain.millis += 30000, paint();
    check(!at(400, 200), "시간이 지나면 사라진다");
    // ---- 유튜브. 플레이어를 띄우는 일은 화면이 한다
    say("https://youtu.be/dQw4w9WgXcQ?t=43");
    check(!p.video() && at(400, 200), "누르기 전에는 재생하지 않는다");
    check(p.play(open), "유튜브는 재생할 수 있다"), wait();
    const auto playing = p.video();
    check(playing && playing->id == "dQw4w9WgXcQ" && playing->start == 43 && playing->box == GuiRect{355, 115, 250, 140}, "그 팝업에서 재생한다");
    plain.millis += 31000, paint();
    check(p.video().has_value(), "재생하는 동안은 시간이 지나도 남는다");
    say("https://imgur.com/bC1CARn");
    check(p.video() && p.video()->box == GuiRect{355, 115, 250, 140} && at(200, 200) && open.key == "imgur/bC1CARn", "새 팝업은 영상을 피해 옆에 뜬다");
    p.videoOver(false), wait();
    check(!p.video() && at(357, 118) && open.key == "youtube/dQw4w9WgXcQ", "끝나면 썸네일로 돌아간다");
    p.play(open = {"youtube/bbbbbbbbbbb", "", ""}), wait(), p.videoOver(true), wait();
    check(!p.play(open) && !p.play({"imgur/bC1CARn", "", ""}), "막아 둔 영상과 그림은 재생하지 않는다");
    h.clearChat(), o.autoplay = true, show(o), say("https://youtu.be/aaaaaaaaaa5");
    check(p.video() && p.video()->id == "aaaaaaaaaa5", "자동이면 올라오자마자 재생한다");
    say("https://youtu.be/aaaaaaaaaa6");
    check(p.video() && p.video()->id == "aaaaaaaaaa5", "보고 있는 것을 가로채지 않는다");
    p.close(), p.close(), wait();
    check(!p.video(), "영상도 키로 닫힌다");
    h.clearChat(), o.mode = 0, show(o), rings = 0, say("https://youtu.be/aaaaaaaaaa8");
    check(!p.video() && !rings, "미리보기를 끄면 조용하다");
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
    settings(), links(), popups();
    std::printf("%d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("verify_previews: %s\n", e.what());
    return 1;
}
