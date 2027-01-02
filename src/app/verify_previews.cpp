// 그림, 시계, 서버, 팩은 여기서 만든다. 실제 네트워크와 창은 쓰지 않는다.
#include "../addons/addons.h"
#include "../addons/previews/previews.h"
#include "../addons/previews/picture_screen.h"
#include "../chat_screen.h"
#include "../hud_feed.h"
#include "../option_screens.h"
#include "../pack.h"
#include "../version.h"
#include "../video_file.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>

using namespace mc;
namespace fs = std::filesystem;
using LP = LinkPreviews;
using C = PreviewConfig;
using P = addons::Previews;
static int bad = 0, count = 0;
static void check(bool ok, const char* what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what); }

static std::string read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
}
static void settings(const fs::path& home) {
    Options o;
    const auto& spec = addons::previews();
    check(spec.settings.size() == 1 && spec.settings[0].kind == addons::Setting::ButtonRow && spec.settings[0].open, "설정 단추 하나");
    const int keys[]{27, 29, 0, 45};
    const char* names[]{"dismiss", "dismiss_oldest", "close_video", "toggle"};
    for (int i = 0; i < 4; ++i) {
        const auto name = std::string("key.imgurpreview.") + names[i];
        check(o.keys.find(name) >= 0 && o.get("key_" + name) == KeyBinds::name(keys[i]), names[i]);
    }
    const auto path = home / "config/imgur-preview.json";
    fs::create_directories(path.parent_path());
    const auto options = home / "options.txt";
    std::ofstream(options) << "equilient.linkPreviews:2\nequilient.previewSound:false\nequilient.previewLines:13\nequilient.popupSize:340\n"
        "equilient.popupX:45\nequilient.popupY:70\nequilient.popupTime:111\nequilient.videoAutoplay:false\nequilient.videoVolume:25\n";
    o.load(options.u8string());
    C c;
    c.load(home, o);
    check(c.displayMode == C::CHAT_EMBED && !c.soundEnabled && c.chatLines == 13 && c.popupSize == 340 && c.popupPosX == 45 &&
          c.popupPosY == 70 && c.popupDuration == 111 && c.youtubePlayMode == C::CLICK && c.videoVolume == 25 && fs::exists(path), "이전 설정 아홉 가지");
    std::ofstream(path) << R"({
      "displayMode":"POPUP", "maxImages":6, "chatLines":9, "popupSize":300, "popupPosX":30, "popupPosY":40,
      "popupDuration":15, "youtubePreview":false, "youtubePlayMode":"AUTO", "videoVolume":60, "twitterPreview":false,
      "previewEnabled":false, "cacheEnabled":false, "gifAsStatic":true, "blockedUsers":["하늘","abc\"x"],
      "loadTimeoutSeconds":4, "timeoutBehavior":"FAIL_IMMEDIATELY", "stackDirection":"NW", "stackNewestFirst":false,
      "spreadMode":true, "spreadFromRight":true, "soundEnabled":true, "soundTiming":"ON_LOAD",
      "soundId":"minecraft:block.note_block.bell", "soundPitch":70, "fadeDuration":550, "dashClockwise":false,
      "dashSpeed":80, "dashThickness":3, "dashAlpha":130, "dashColor":"AC3466", "dashLength":2, "dashGap":7,
      "firstRun":false, "future":{"a":[null,12345678901234567890,true,"\\test\n"]}
    })";
    c.load(home, o);
    check(c.save(), "설정 저장");
    C d;
    d.load(home, o);
    check(d.displayMode == C::POPUP && d.maxImages == 6 && d.chatLines == 9 && d.popupSize == 300 && d.popupPosX == 30 && d.popupPosY == 40 &&
          d.popupDuration == 15 && !d.youtubePreview && d.youtubePlayMode == C::AUTO && d.videoVolume == 60 && !d.twitterPreview &&
          !d.previewEnabled && !d.cacheEnabled && d.gifAsStatic && d.blockedUsers == std::vector<std::string>{"하늘", "abc\"x"} &&
          d.loadTimeoutSeconds == 4 && d.timeoutBehavior == C::FAIL_IMMEDIATELY && d.stackDirection == C::NW && !d.stackNewestFirst &&
          d.spreadMode && d.spreadFromRight && d.soundEnabled && d.soundTiming == C::ON_LOAD && d.soundId == "minecraft:block.note_block.bell" &&
          d.soundPitch == 70 && d.fadeDuration == 550 && !d.dashClockwise && d.dashSpeed == 80 && d.dashThickness == 3 &&
          d.dashAlpha == 130 && d.dashColor == "AC3466" && d.dashLength == 2 && d.dashGap == 7 && !d.firstRun, "모드의 JSON 전체");
    d.reset();
    auto after = Json::parse(read(path));
    check(after.at("future").at("a").items()[1].numberText() == "12345678901234567890" && after.at("future").at("a").items()[3].string() == "\\test\n", "모르는 자료 그대로");
    check(!d.firstRun && d.blockedUsers.size() == 2 && d.previewEnabled && d.soundEnabled && d.soundPitch == 150 && d.popupSize == 250, "초기화해도 차단과 안내는 그대로");
    std::ofstream(path) << R"({"dashSpeed":0,"dashGap":999,"maxImages":-2,"dashColor":"z","popupSize":329,"youtubePlayMode":null,"blockedUsers":[null]})";
    c.load(home, o);
    check(c.dashSpeed == 10 && c.dashGap == 20 && c.maxImages == 1 && c.dashColor == "FFFFFF" && c.popupSize == 330 &&
          c.youtubePlayMode == C::AUTO && c.blockedUsers.empty(), "범위와 간격, 깨진 항목");
    std::ofstream(path) << "{bad";
    c.load(home, o);
    check(c.firstRun && c.maxImages == 20 && c.stackDirection == C::SE && c.youtubePlayMode == C::AUTO && c.timeoutBehavior == C::RETRY_ONCE &&
          Json::parse(read(path)).at("displayMode").string() == "POPUP", "깨진 설정이면 처음 값");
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
    Language language;
    C c;
    auto msg = Component::literal("<Me> x.com/name/status/123 youtu.be/abcdefghijk?t=4 imgur.com/a/ab cd (i.imgur.com/Ab_cd123.png)");
    Nbt click;
    click.type = Nbt::Compound;
    Nbt field;
    field.type = Nbt::String, field.text = "https://i.imgur.com/z9999.gif";
    click.fields.emplace_back("url", field);
    msg.style.clickEvent = std::make_shared<Nbt>(click);
    check(LP::find(msg, language).original == "https://i.imgur.com/Ab_cd123.png", "글이 클릭보다 먼저, 직접 주소가 먼저");
    msg.text = "x.com/name/status/123 youtu.be/abcdefghijk?t=4 imgur.com/gallery/aa";
    check(LP::find(msg, language).original == "https://imgur.com/a/aa", "앨범이 영상보다 먼저");
    msg.text = "x.com/name/status/123 youtu.be/abcdefghijk?x=1&start=53";
    auto a = LP::find(msg, language);
    check(a.youtube() && a.start == 53 && a.url == "https://www.youtube.com/watch?v=abcdefghijk", "유튜브 먼저, 시작 초");
    c.youtubePreview = false;
    check(LP::find(msg, language, c).thumbnail == "https://api.fxtwitter.com/name/status/123", "유튜브 끔");
    c.twitterPreview = false;
    check(LP::find(msg, language, c).thumbnail == "https://i.imgur.com/z9999l.gif", "X 끔, 클릭 이벤트");
    c.blockedUsers = {"", "nam", "하늘"};
    check(LP::find(msg, language, c).key.empty(), "말에 차단한 이름이 들어 있으면 클릭까지 막는다");
    msg.text = "하늘색";
    check(LP::find(msg, language, c).key.empty(), "한글 일부");
    msg.text = "NAME";
    check(!LP::find(msg, language, c).key.empty(), "대소문자 구분");
    c = C{};
    for (const auto& s : {"imgur.com/gallery/abc", "youtu.be/abcdefghijk?t=6s", "twitter.com/test_2/status/876", "imgur.com/hello"}) {
        click.fields.front().second.text = s;
        msg.style.clickEvent = std::make_shared<Nbt>(click);
        check(!LP::find(msg, language).key.empty() && LP::find(msg, language).key == LP::keyOf(s), s);
    }
    check(LP::parse("youtu.be/abcdefg_h-i?t=999999999999").start == 0 && LP::parse("youtube.com/live/abcdefghijk?t=23s").start == 23, "시작 초 범위");
    check(LP::parse("i.imgur.com/bC1CARn.gifv").thumbnail == "https://i.imgur.com/bC1CARn.mp4" &&
          LP::parse("i.imgur.com/bC1CARn.mp4").thumbnail == "https://i.imgur.com/bC1CARn.mp4", "영상 직접 주소");
    for (auto& host : {"i.imgur.com", "imgur.com", "img.youtube.com", "i.ytimg.com", "api.fxtwitter.com", "pbs.twimg.com", "video.twimg.com"})
        check(LP::allowed("https://" + std::string(host) + "/a"), host);
    for (auto& url : {"http://imgur.com/a", "https://imgur.com.bad/a", "https://x@imgur.com/a", "https://imgur.com@other/a",
         "https://imgur.com:444/a", "https://pbs.twimg.com\\other/a", "https://imgur.com/a\nother", "file:///tmp/a", "https://noembed.com/a"})
        check(!LP::allowed(url), "허용하지 않는 주소");
}

static Bytes gif(int countFrames = 4) {
    Bytes b{'G','I','F','8','9','a', 2,0,1,0,0x81,0,0, 0,0,0, 255,0,0, 0,255,0, 0,0,255};
    auto frame = [&](int x, int color, int disposal, int delay) {
        auto u = [](int v) { return std::uint8_t(v); };
        b.insert(b.end(), {0x21,0xf9,4,u(disposal * 4 + 1),u(delay),0,0,0,0x2c,u(x),0,0,0,1,0,1,0,0,
                           2,2,u(4 | (color << 3) | (5 << 6)),1,0});
    };
    frame(0,1,1,0), frame(1,2,3,2), frame(0,3,2,3), frame(1,1,1,4);
    for (int i = 4; i < countFrames; ++i) frame(i % 2, 1, 1, 1);
    b.push_back(0x3b);
    return b;
}

// 여섯 장: 갈수록 밝아지고, 위 반은 빨강, 아래 반은 파랑이 더해진다. 인코더가 없는 윈도우(N)면 거짓
static long movie(const fs::path& file) {  // 0 이면 됐다
    VideoFile video(file, {320, 240, 25, 4});
    for (int i = 0; i < 6; ++i) {
        VideoFile::Picture one(320 * 240 * 4);
        for (std::size_t p = 0; p < one.size(); p += 4) {
            const bool top = p / 4 / 320 >= 120;  // 맨 아래 줄부터다
            one[p] = std::uint8_t(i * 20 + (top ? 120 : 0)), one[p + 1] = std::uint8_t(i * 20), one[p + 2] = std::uint8_t(i * 20 + (top ? 0 : 120)), one[p + 3] = 0;
        }
        for (int n = 0; n < 5000 && !video.room() && video.stage() == VideoFile::Writing; n++) Sleep(1);
        video.add(std::move(one));
    }
    video.finish();
    for (int n = 0; n < 20000 && video.stage() == VideoFile::Writing; n++) Sleep(1);
    return video.stage() == VideoFile::Saved && video.written() == 6 ? 0 : video.error() ? video.error() : E_FAIL;
}

static bool spoken(const fs::path& file) {  // 2초: 1초에 화면이 하얘지고 삑 소리가 난다
    VideoFile video(file, {320, 240, 30, 4, true});
    for (int i = 0, at = 0; i < 60; ++i) {
        VideoFile::Sound pcm(std::size_t(VideoFile::kRate / 30) * 2);
        for (std::size_t s = 0; s < pcm.size(); s += 2, at++) if (at >= VideoFile::kRate) pcm[s] = pcm[s + 1] = std::int16_t(at / 24 % 2 ? 12000 : -12000);
        for (int n = 0; n < 5000 && !video.room() && video.stage() == VideoFile::Writing; n++) Sleep(1);
        video.add(VideoFile::Picture(320 * 240 * 4, std::uint8_t(i < 30 ? 0 : 255)), std::move(pcm));
    }
    video.finish();
    for (int n = 0; n < 20000 && video.stage() == VideoFile::Writing; n++) Sleep(1);
    return video.stage() == VideoFile::Saved;
}

static void media(const fs::path& home) {
    LP::Progress progress;
    auto decode = [&](Bytes b, bool still = false) { return LP::decode(std::make_shared<Bytes>(std::move(b)), 960, still, progress); };
    auto p = decode(gif());
    check(p && p->frames.size() == 4 && p->frames[0].width == 2 && p->frames[0].height == 1, "GIF 논리 화면과 프레임");
    if (p && p->frames.size() == 4) {
        check(p->ends == std::vector<int>{100,120,150,190} && p->index(99) == 0 && p->index(100) == 1 && p->index(149) == 2 &&
              p->index(189) == 3 && p->index(190) == 0, "GIF 지연과 되풀이");
        check(p->frames[1].rgba == Bytes{255,0,0,255,0,255,0,255} && p->frames[2].rgba == Bytes{0,0,255,255,0,0,0,0} &&
              p->frames[3].rgba == Bytes{0,0,0,0,255,0,0,255}, "GIF 유지, 이전 화면, 배경으로");
    }
    p = decode(gif(), true);
    check(p && p->frames.size() == 1, "GIF 정지");
    p = decode(gif(310));
    check(p && p->frames.size() == 300, "GIF 300 프레임");
    auto broken = gif();
    broken[6] = 0;
    check(!decode(broken) && !decode({1,2,3}), "0과 망가진 그림");
    broken[6] = broken[7] = 255;
    check(!decode(broken) && !decode(Bytes((16 << 20) + 1)), "너무 큰 그림과 파일");
    const auto path = home / "test.mp4";
    fs::remove(path);
    if (const long hr = movie(path); hr == long(0xC00D5212) || hr == long(0xC00D36B4) || hr == REGDB_E_CLASSNOTREG)  // MF_E_TOPO_CODEC_NOT_FOUND, MF_E_INVALIDMEDIATYPE
        std::printf("SKIP MP4 encoder unavailable (0x%08lx)\n", hr), check(!fs::exists(path), "적지 못한 영상은 남지 않는다");
    else if (hr) std::printf("MP4 (0x%08lx)\n", hr), check(false, "시험용 MP4 만들기");
    else {
        fs::remove(home / "spoken.mp4");
        check(spoken(home / "spoken.mp4"), "소리가 든 영상");
        const auto parts = [&] { int n = 0; for (const auto& e : fs::directory_iterator(home)) n += e.path().filename().u8string().find(".part") != std::string::npos; return n; };
        check(!parts() && movie(path) == long(0x800700b7) && !parts(), "이미 있는 파일은 덮지 않는다");
        std::ofstream(home / "gone.part.mp4") << "mine";
        { VideoFile late(home / "late.mp4", {320, 240, 25, 4}); late.add(VideoFile::Picture(320 * 240 * 4)), late.finish(), late.drop(); }
        check(parts() == 1 && read(home / "gone.part.mp4") == "mine", "다 넣은 뒤에 그만두어도 적다 만 것이 남지 않고, 비슷한 이름의 남의 것은 그대로다");
        { VideoFile(home / "gone.mp4", {320, 240, 25, 4}).add(VideoFile::Picture(320 * 240 * 4)); }
        check(!fs::exists(home / "gone.mp4") && parts() == 1, "그만둔 영상은 남지 않는다");
        auto s = read(path);
        Bytes mp4(s.begin(), s.end());
        p = decode(mp4);
        const auto close = [&](int frame, int y, int r, int g, int b) {
            const Image& one = p->frames[std::size_t(frame)];
            const auto* at = &one.rgba[std::size_t(y * one.width + one.width / 2) * 4];
            const bool ok = std::abs(at[0] - r) < 12 && std::abs(at[1] - g) < 12 && std::abs(at[2] - b) < 12;
            return ok || (std::printf("  %d장 %d줄: %d %d %d, 바란 것 %d %d %d\n", frame, y, at[0], at[1], at[2], r, g, b), false);
        };
        check(p && p->frames.size() == 6 && p->ends.back() == 240 && p->frames[0].width == 320 && close(0, 40, 120, 0, 0) && close(0, 200, 0, 0, 120) && close(5, 40, 220, 100, 100) && close(5, 200, 100, 100, 220), "MF 동영상 색, 크기, 25fps, 위와 아래");
        p = decode(mp4, true);
        check(p && p->frames.size() == 1, "MP4 정지");
        for (const std::string url : {"i.imgur.com/abcdefg.mp4", "imgur.com/abcdefg.gifv", "x.com/name/status/28"}) {
            p = LP::fetch(LP::parse(url), false, false, {}, progress, [&](const std::string& address) {
                if (address.find("api.fxtwitter.com") == std::string::npos) return mp4;
                std::string json = R"({"tweet":{"media":{"videos":[{"type":"gif","url":"https://video.twimg.com/test.mp4"}]}}})";
                return Bytes(json.begin(), json.end());
            });
            check(p && p->frames.size() == 6, url.c_str());
        }
    }
}

static void settle(LP& p, std::int64_t now) {
    for (int n = 0; n < 5000 && p.busy(); ++n) {
        p.poll(now);
        if (p.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(!p.busy(), "받기 끝");
}
static void loader() {
    const auto link = LP::parse("https://i.imgur.com/a1234.gif?foo=https://else.invalid");
    LP::Progress progress;
    auto resolve = [&](const char* message, const std::string& answer, const std::string& expected) {
        std::vector<std::string> urls;
        auto pic = LP::fetch(LP::parse(message), false, false, {}, progress, [&](const std::string& url) {
            urls.push_back(url);
            return urls.size() == 1 ? Bytes(answer.begin(), answer.end()) : gif();
        });
        check(expected.empty() ? !pic && urls.size() == 1 : pic && urls.size() == 2 && urls[1] == expected, message);
    };
    resolve("imgur.com/a/alpha", R"(<meta property="og:video" content="https://i.imgur.com/hello.gif">)", "https://i.imgur.com/hello.gif");
    resolve("imgur.com/gallery/title-abc", R"(<meta property="og:image" content="https://i.imgur.com/abcde.jpg?x=1">)", "https://i.imgur.com/abcde.jpg");
    resolve("imgur.com/a/other", "https://i.imgur.com/abcde.jpg https://i.imgur.com/fghij.gif", "https://i.imgur.com/fghij.gif");
    resolve("imgur.com/a/bad", R"(<meta property="og:image" content="https://imgur.com.attacker.test/x">)", "");
    resolve("x.com/n/status/12", R"({"tweet":{"media":{"photos":[{"url":"https://pbs.twimg.com/a"}]}}})", "https://pbs.twimg.com/a");
    resolve("x.com/n/status/13", R"({"tweet":{"media":{"videos":[{"type":"video","thumbnail_url":"https://pbs.twimg.com/b"}]}}})", "https://pbs.twimg.com/b");
    resolve("x.com/n/status/14", R"({"tweet":{"media":{"mosaic":{"formats":{"jpeg":"https://pbs.twimg.com/c"}}}}})", "https://pbs.twimg.com/c");
    resolve("x.com/n/status/15", R"({"tweet":{"media":{"external":{"thumbnail_url":"https://pbs.twimg.com/d"}}}})", "https://pbs.twimg.com/d");
    resolve("x.com/n/status/16", R"({"tweet":{"media":{"photos":[{"url":"http://pbs.twimg.com/a"}]}}})", "");
    resolve("x.com/n/status/17", R"({"tweet":{"possibly_sensitive":true,"media":{"photos":[{"url":"https://pbs.twimg.com/a"}]}}})", "");
    LP p;
    int uploads = 0;
    std::atomic<int> calls{0};
    p.upload = [&](const std::string&, const Image&) { ++uploads; };
    p.network = [&](const std::string& url) {
        if (url == "https://i.imgur.com/a1234l.gif") ++calls;
        return gif();
    };
    p.get(link, 0), settle(p, 0);
    check(!uploads && calls == 1 && p.lookup(link) && p.lookup(link)->state == LP::Preview::Ready, "주소를 다시 짓고, 안 보이면 올리지 않는다");
    p.visible(link, 0), p.visible(link, 50), p.visible(link, 100);
    check(uploads == 2, "달라진 프레임만 올린다");
    p.reload(p.upload), p.visible(link, 100);
    check(uploads == 3, "자원을 다시 읽은 뒤 같은 프레임도 한 번 올린다");
    p.visible(link, 0, false, false, true), p.visible(link, 100, false, false, true);
    check(uploads == 3, "가려진 동안에는 움직이는 그림을 넘기지 않는다");
    p.reload(p.upload), p.visible(link, 100, false, false, true), p.visible(link, 0, false, false, true);
    check(uploads == 4, "가려져 있어도 한 번도 안 올린 그림은 올린다"), uploads = 3;
    p.poll(30101);
    check(!p.lookup(link), "30초 동안 보이지 않으면 푼 그림을 버린다");
    p.get(link, 30200), settle(p, 30200);
    check(calls == 1, "남은 캐시로 다시 읽는다");
    p.book->clearCache(), p.get(link, 33000, false, true), settle(p, 33000);
    check(calls == 2, "캐시 비우기");
    p.book->config.cacheEnabled = false;
    p.get(link, 37000, false, true), settle(p, 37000);
    check(calls == 3, "캐시 끔");
    p.clear();
    p.network = [](const std::string&) -> Bytes { throw std::runtime_error("오프라인"); };
    p.get(link, 0), settle(p, 1);
    check(p.get(link, 1).state == LP::Preview::Failed, "네트워크 오류");
    p.clear();
    auto gate = std::make_shared<std::atomic<bool>>(false);
    p.network = [gate](const std::string&) {
        while (!*gate) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return gif();
    };
    p.get(link, 0), p.poll(0), p.poll(9999);
    check(!p.get(link, 9999).retry, "정해진 시간 전");
    p.poll(10000);
    check(p.get(link, 10000).retry && std::string(p.get(link, 10000).status()) == "status.retrying", "한 번 재시도");
    p.poll(20000);
    check(p.get(link, 20000).state == LP::Preview::TimedOut, "다시 시간 초과");
    *gate = true;
    settle(p, 20001);
    check(p.get(link, 20001).state == LP::Preview::TimedOut, "늦은 응답 무시");
    p.clear(), p.book->config.timeoutBehavior = C::FAIL_IMMEDIATELY;
    p.get(link, 0), p.poll(10000);
    check(p.get(link, 10000).state == LP::Preview::TimedOut && !p.get(link, 10000).retry, "즉시 실패");
    p.clear();
    std::atomic<int> running{0}, most{0};
    p.network = [&](const std::string&) {
        const int num = ++running;
        int prior = most;
        while (prior < num && !most.compare_exchange_weak(prior, num)) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        --running;
        return gif();
    };
    for (int i = 0; i < 5000; ++i) p.get(LP::parse("imgur.com/" + std::to_string(1000000 + i)), 0);
    settle(p, 0);
    check(most <= 4 && most > 0 && !p.lookup(LP::parse("imgur.com/1000000")) && p.lookup(LP::parse("imgur.com/1004999")), "오천 개, 네 개씩, 오래된 것부터 버린다");
    // 같은 메모리로 큰 응답 여러 개를 흉내 낸다.
    LP crowded;
    auto big = std::make_shared<Bytes>(gif());
    big->resize(15u << 20);
    crowded.network = [](const std::string&) { return Bytes{}; };
    for (int i = 0; i < 14; ++i) {
        const auto item = LP::parse("imgur.com/" + std::to_string(2000000 + i));
        crowded.book->cache[item.thumbnail] = big;
        crowded.get(item, 0);
    }
    settle(crowded, 0);
    const auto& old = crowded.visible(LP::parse("imgur.com/2000000"), 1);
    const auto& recent = crowded.visible(LP::parse("imgur.com/2000013"), 1);
    check(old.picture && old.picture->frames.size() == 1 && recent.picture && recent.picture->frames.size() == 4 &&
          !crowded.busy(), "메모리가 모자라면 오래된 그림을 다시 받지 않고 첫 프레임만 남긴다");
}

static Resources makePack(const fs::path& folder) {
    const fs::path assets = folder / "assets/minecraft";
    fs::create_directories(assets / "font");
    fs::create_directories(assets / "lang");
    std::ofstream(assets / "font/default.json") << R"({"providers":[{"type":"space","advances":{" ":4}}]})";
    std::ofstream(assets / "lang/en_us.json") << "{}";
    return Resources({Pack::open(folder, true)});
}

static void screens(const fs::path& home) {
    const auto resources = makePack(home / "pack");
    const Atlas atlas(resources, "minecraft:gui");
    FontManager fonts(resources, "dev/natives/freetype.dll");
    Font font(fonts);
    const Language language = Language::load(resources, "en_us");
    Game game("data", nullptr);
    Interaction play(game);
    Options options;
    ScreenHost host{game, play, options};
    host.language = &language, host.font = &font, host.resources = &resources, host.serverName = "Test Realm";
    std::int64_t now = 1000;
    host.millis = [&] { return now; };
    int packets = 0, rings = 0, uploads = 0;
    std::string lastSound, opened;
    float pitch = 0;
    host.sound = [&](const std::string& id, float, float f) { if (id != "minecraft:ui.button.click") ++rings, lastSound = id, pitch = f; };
    host.send = [&](int, const Writer&) { ++packets; };
    host.browse = [&](const std::string& url) { opened = url; };
    std::unique_ptr<Screen> current;
    std::vector<std::unique_ptr<Screen>> previous;
    host.now = [&] { return current.get(); };
    host.open = [&](std::unique_ptr<Screen> next) {
        if (current) current->closed(), previous.push_back(std::move(current));
        current = std::move(next);
        if (current) current->layout(640, 360);
    };
    auto drawScreen = [&] {
        GuiGraphics g(1280, 720, 2, atlas, fonts, font, language);
        if (current) current->draw(g, 0, 0, 0);
    };
    auto click = [&](int x, int y) {
        if (!current) return false;
        const MousePress press{double(x), double(y), 1};
        auto* screen = current.get();
        auto took = screen->pressed(press);
        if (screen == current.get()) screen->released(press), screen->tick();
        return took;
    };
    auto title = [&] { return current && current->screenTitle() ? current->screenTitle()->text : ""; };
    HudFeed feed(game, options);
    auto& h = feed.hud;
    ChatPlace place{host, nullptr, home, [&](const std::string&, const Image&) { ++uploads; }, &feed};
    addons::enable({});
    h.guests = addons::chat(place);
    check(h.guests.empty() && host.clientCommands.empty() && !fs::exists(home / "config/imgur-preview.json"), "애드온을 끄면 명령어, 손님, 설정 파일 없음");
    addons::enable({"previews"});
    h.guests = addons::chat(place);
    auto& p = dynamic_cast<P&>(*h.guests.front());
    C& c = p.config();
    auto& media = *p.pictures;
    const auto picture = home / "image.png";
    Image{320, 180, Bytes(320 * 180 * 4, 255)}.save(picture);
    auto file = read(picture);
    auto requests = std::make_shared<std::atomic<int>>(0);
    media.network = [data = Bytes(file.begin(), file.end()), requests](const std::string&) { ++*requests; return data; };
    auto paint = [&] {
        GuiGraphics g(1280, 720, 2, atlas, fonts, font, language);
        HudInput in;
        in.millis = now, in.chat.focused = true, in.chat.width = 1;
        if (p.settings({})) h.relayChat();
        h.draw(g, in, Hud::Chat);
    };
    auto settleView = [&] {
        paint(), settle(media, now), p.frame(2, true), paint();
        now += 400, paint();
    };
    auto say = [&](std::string message, Hud::ChatSource source = Hud::ChatSource::Player) {
        h.addChat(Component::literal(std::move(message)), {}, 0, source);
        settleView();
    };
    auto type = [&](const char* name) {
        int i = options.keys.find(std::string("key.imgurpreview.") + name);
        options.keys.tap(i, nullptr, false);
        p.keys(options, h);
    };
    auto fresh = [&] { h.clearChat(); now += 2500; };
    auto rows = [&] { int n = 0; while (h.visibleChatLine(n)) ++n; return n; };
    auto history = media.book;
    check(c.firstRun && history->history.empty() && *requests == 0, "월드에 들어가기 전에는 안내 없음");
    game.replaying = true, p.keys(options, h), settleView(), p.keys(options, h);
    check(c.firstRun && history->history.empty() && *requests == 0, "다시 보기에서는 안내를 쓰지 않는다. 다음 서버에서 보인다");
    game.replaying = false, p.keys(options, h), settleView(), p.keys(options, h);
    check(!c.firstRun && history->history.size() == 1 && history->history[0].link.text == "Imgur Preview Guide" &&
          history->history[0].link.thumbnail == "https://i.imgur.com/bC1CARn.png", "첫 실행 안내 한 번");
    C again;
    again.load(home, options);
    check(!again.firstRun, "첫 실행 저장");
    fresh();
    type("toggle"), say("imgur.com/alpha");
    check(!c.previewEnabled && p.entries().empty() && *requests == 1, "토글 끔");
    type("toggle");
    c.blockedUsers = {"금지"};
    say("imgur.com/alpha [금지]"), say("금지 imgur.com/abcde", Hud::ChatSource::Server);
    check(p.entries().empty() && history->history.size() == 1, "채팅과 시스템 말 차단");
    rings = 0;
    say("<Me> imgur.com/alpha x.com/user/status/123");
    check(p.entries().size() == 1 && rings == 1 && lastSound == "minecraft:entity.item.pickup" && pitch == 1.5f, "자기 말 하나, 처음 소리");
    say("imgur.com/alpha");
    check(p.entries().size() == 1 && rings == 1, "2초 안에 같은 그림");
    now += 1200;
    say("imgur.com/alpha", Hud::ChatSource::Server);
    check(p.entries().size() == 2 && rings == 2, "2초가 지나면 같은 그림도 다시");
    c.soundTiming = C::ON_LOAD, c.soundId = "minecraft:block.note_block.bell", c.soundPitch = 80;
    h.addChat(Component::literal("imgur.com/bravo")), paint();
    check(rings == 2, "받기 전에는 조용");
    settleView();
    check(rings == 3 && pitch == .8f && lastSound == c.soundId, "받은 뒤 한 번, 피치");
    c.soundId = "INVALID ID";
    p.overlay(Component::literal("imgur.com/charlie"), h), settleView();
    check(rings == 3 && p.entries().size() == 4, "잘못된 소리, 서버 겹침말");
    const auto found = history->search("REALM");
    check(found.size() == 5 && found.front().link.key == "imgur/charlie" && history->search("<me>").size() == 1 &&
          history->search("I.IMGUR.COM/BRAVO").size() == 1 && history->search("absent").empty(), "기록의 차례, 서버, 말, 주소 검색");
    fresh(), c.reset(), c.youtubePlayMode = C::CLICK;
    say("imgur.com/apple"), say("imgur.com/berry");
    const int dx[]{0,1,1,1,0,-1,-1,-1}, dy[]{-1,-1,0,1,1,1,0,-1};
    for (int i = 0; i < 8; ++i) {
        c.stackDirection = C::Direction(i), paint();
        const auto& items = p.entries();
        check(items.size() == 2 && items[0].x == 480 && items[0].y == 180 &&
              items[1].x == 480 + 20 * dx[i] && items[1].y == 180 + 20 * dy[i] &&
              items[1].picture == GuiRect{355 + 20 * dx[i], 115 + 20 * dy[i], 250, 140}, "여덟 방향");
    }
    c.stackDirection = C::SE, c.stackNewestFirst = false, paint();
    check(p.entries()[0].picture == GuiRect{355,115,250,140} && p.entries()[1].picture == GuiRect{375,135,250,140}, "그리는 순서만 뒤집는다");
    check(p.pressed({400,200,1}, nullptr) && current, "그림 누르면 크게 보기");
    now += 300, settle(media, now), drawScreen(), click(360,340);
    check(opened == "https://i.imgur.com/berry.jpg", "메시지 주소 대신 번호로 연다");
    if (current) {
        check(current->scrolled(320,160,0,1) && current->pressed({320,160,1}) && current->dragged({350,160,1},30,0) &&
              current->released({350,160,1}) && current->key({79}) && current->key({39}), "크게 보기에서 휠, 끌기, 화살표와 0");
        auto copies = std::make_shared<std::atomic<int>>(0);
        media.clipboard = [copies](const Image& frame) {
            if (frame.width == 320 && frame.height == 180 && frame.rgba.size() == 320 * 180 * 4) ++*copies;
            return true;
        };
        const auto wait = [&](auto ready) {
            for (int i = 0; i < 1000 && !ready(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            drawScreen();
            return ready();
        };
        click(175,340);
        check(wait([&] {
            if (!fs::exists(home / "imgur-downloads")) return false;
            for (const auto& f : fs::directory_iterator(home / "imgur-downloads"))
                if (f.path().extension() == ".png" && f.path().filename().u8string().find("imgur_") == 0 && read(f.path()) == file) return true;
            return false;
        }), "다운로드 폴더와 PNG 내용");
        check(current && current->key({6,'c',{64}}) && wait([&] { return *copies == 1; }), "Ctrl+C로 그림 복사");
        click(260,340);
        check(wait([&] { return *copies == 2; }), "클립보드 단추");
    }
    if (current) current->key({41});
    check(!current && p.pressed({360,104,1}, nullptr) && p.dragged(160,134), "머리줄을 끈다");
    p.released(), paint();
    check(!p.dragged(300,300) && p.entries()[0].x == 280 && p.entries()[0].y == 210, "놓은 곳에 남는다");
    const auto close = p.entries()[1].close;
    check(p.pressed({double(close.x + 2), double(close.y + 2), 3}, nullptr) && p.entries()[1].closing, "닫기 단추");
    now += 701, paint();
    check(p.entries().size() == 1, "닫기 페이드 뒤 청소");
    fresh(), c.stackNewestFirst = true, c.spreadMode = true;
    say("imgur.com/abcde"), say("imgur.com/fghij");
    for (int i = 0; i < 60; ++i) p.arrange(640, 360);
    check(p.entries().size() == 2 && p.entries()[0].x == 135 && p.entries()[0].y == 90 &&
          p.entries()[1].x == 403 && p.entries()[1].y == 90, "왼쪽 펼침 5, 8");
    c.spreadFromRight = true;
    for (int i = 0; i < 60; ++i) p.arrange(640, 360);
    check(p.entries()[0].x == 505 && p.entries()[0].y == 90 && p.entries()[1].x == 237 && p.entries()[1].y == 90, "오른쪽 펼침");
    say("imgur.com/third");
    for (int i = 0; i < 100; ++i) p.arrange(640, 480);
    check(p.entries()[2].x == 505 && p.entries()[2].y == 269, "다음 줄 펼침");
    for (int i = 0; i < 100; ++i) p.arrange(320, 180);
    check(p.entries()[0].x == 265 && p.entries()[0].y == 45 && p.entries()[1].x == 157 &&
          p.entries()[2].x == 265 && p.entries()[2].y == 134, "작은 창의 펼침 축소");
    type("dismiss"), type("dismiss_oldest");
    check(p.entries()[2].closing && p.entries()[0].closing && !p.entries()[1].closing, "최신순, 오래된순 키");
    fresh(), c.spreadMode = false, c.maxImages = 2, c.popupDuration = 3, c.fadeDuration = 500;
    say("imgur.com/first"), say("imgur.com/second"), say("imgur.com/third");
    check(p.entries().size() == 2 && p.entries().front().link.key == "imgur/second", "최대 개수");
    now = p.entries().back().appeared + 2501;
    paint();
    check(p.entries().back().closing && p.entries().back().picture.w, "사라지기 500ms 전");
    now += 499, paint();
    check(!p.entries().back().picture.w, "3초가 지나면 보이지 않는다");
    now += 601, paint();
    check(p.entries().empty(), "만료 뒤 청소");

    fresh(), c.reset();
    h.addChat(Component::literal("imgur.com/dashes")), paint();
    now += 400 + (100 - now % 100) + 20;
    c.dashThickness = 3, c.dashSpeed = 10;
    const auto dashes = [&](bool clockwise, int alpha, GuiRect wanted) {
        GuiGraphics g(1280,720,2,atlas,fonts,font,language);
        HudInput in;
        in.millis = now;
        c.dashClockwise = clockwise, c.dashAlpha = alpha;
        p.beforeChat(g,in);
        for (auto& e : g.elements()) if (e.kind == "fill" && e.bounds == wanted) return true;
        return false;
    };
    check(dashes(true,200,{399,118,5,3}) && dashes(false,200,{397,118,3,3}) && !dashes(true,0,{399,118,5,3}), "파선의 방향, 속도, 굵기, 길이, 투명도");
    fresh(), c.reset(), c.youtubePlayMode = C::CLICK, options.soundVolumes[0] = .5;
    say("https://youtu.be/dQw4w9WgXcQ?t=43");
    check(!p.video() && p.pressed({409,200,1}, nullptr), "눌러야 재생");
    paint();
    auto playing = p.video();
    check(playing && playing->start == 43 && playing->id == "dQw4w9WgXcQ" && playing->volume == 25 &&
          playing->box == GuiRect{355,115,250,140} && p.scrolled(401,151,1) && !p.scrolled(30,30,-1), "시작 시간, 전체 음량, 자리와 휠");
    now += 31000, paint();
    check(bool(p.video()), "영상이 나오면 남아 있다");
    type("close_video");
    check(!p.video() && !p.entries().empty(), "영상만 닫기");
    c.youtubePlayMode = C::AUTO;
    say("youtu.be/aaaaaaaaaa1"), say("youtu.be/aaaaaaaaaa2");
    check(p.video() && p.video()->id == "aaaaaaaaaa2" && std::count_if(p.entries().begin(), p.entries().end(), [](auto& e){ return e.video; }) == 1, "마지막 영상 하나만 자동");
    p.videoOver("video.error (150)"), now += 5001, p.frame(2,true);
    check(!p.video(), "영상 오류 5초");
    fresh(), c.displayMode = C::CHAT_EMBED;
    say("imgur.com/embed");
    check(rows() == 9 && p.entries().empty() && !h.pressChat({8,200,1}, 0) && h.pressChat({8,300,1}, 0) && current, "채팅 여덟 줄, 누른 곳");
    host.open(nullptr);
    c.chatLines = 4, paint();
    check(rows() == 5, "채팅 줄 수 변경");
    p.overlay(Component::literal("imgur.com/other"), h), settleView();
    check(rows() == 9, "겹침말은 그림 자리만");
    fresh(), c.displayMode = C::HOVER;
    const int prior = *requests;
    say("sender imgur.com/hover");
    check(rows() == 1 && *requests == prior, "가리키기 전에는 받지 않는다");
    {
        GuiGraphics g(1280,720,2,atlas,fonts,font,language);
        h.hoverChat(g,0,6,300);
        check(!media.busy(), "보낸 이 위에는 가리키기 없음");
        const int x = 6 + font.width(StyledText{{{}, U"sender "}});
        h.hoverChat(g,0,x,300), settle(media, now), h.hoverChat(g,0,x,300);
        check(*requests == prior + 1, "가리키면 받는다");
        p.chatOverlay(g,9,130,20);
    }
    check(P::historyButton(360,20,60) == GuiRect{4,124,68,14} && p.pressed({6,128,1}, nullptr) && title() == "imgurpreview.screen.history", "채팅 위 기록 단추");
    drawScreen();
    if (current) {
        click(120,34), current->typed('h'), current->typed('o'), current->typed('v'), drawScreen();
        check(click(200,70) && current && !current->screenTitle(), "기록 검색과 크게 보기");
        if (current) current->key({41});
        check(title() == "imgurpreview.screen.history", "기록으로 돌아옴");
    }
    host.open(nullptr);
    PictureView view;
    check(view.box(640,360,320,180,1) == GuiRect{160,70,320,180}, "크게 보기 가운데");
    view.scale(1,50,-10), view.pan(20,-5);
    check(view.box(640,360,320,180,1) == GuiRect{138,49,384,216}, "커서 중심 확대와 끌기");
    view.scale(100,0,0);
    check(view.zoom == 8, "최대 확대");
    view.scale(-100,20,20);
    check(view.zoom == 1 && !view.panX && !view.panY && !view.box(600,400,0,0,1).w, "축소할 때 원래 자리와 0 크기");
    ChatSession session(host);
    session.commands.update(host, "/imgur-pre");
    check(session.commands.result.suggestions.size() == 1 && session.commands.result.suggestions[0].text == "imgur-preview-config", "클라이언트 명령어 완성");
    host.open(std::make_unique<ChatScreen>(host, session, h, "/imgur-p"));
    auto* chat = static_cast<ChatScreen*>(current.get());
    chat->key({43,9}), chat->key({43,9});
    check(chat->editor().value() == "/imgur-preview-config", "Tab으로 명령어 완성");
    chat->key({40,13});
    check(!packets && title() == "imgurpreview.screen.config", "Enter로 설정. 서버에 보내지 않음");
    session.runCommand("/imgur-preview-config");
    session.submit("/imgur-preview-config ignored");
    check(!packets && title() == "imgurpreview.screen.config", "클릭 명령어나 인자가 있어도 보내지 않음");
    session.submit("/normal");
    check(packets == 1, "다른 명령어는 그대로");
    c.reset(), drawScreen();
    click(392,68);
    check(c.displayMode == C::CHAT_EMBED, "설정 표시 방식");
    click(392,68), click(392,68);
    check(c.displayMode == C::POPUP, "가리킬 때 다음은 팝업");
    click(341,94);
    check(c.maxImages == 1, "슬라이더 최솟값");
    click(320,268);
    check(title() == "imgurpreview.screen.blocklist", "차단 목록 열기");
    if (title() == "imgurpreview.screen.blocklist") {
        drawScreen();
        for (int i = 0; i < 2; ++i) {
            click(217,40);
            for (char ch : std::string("  User  ")) current->typed(ch);
            click(403,40);
        }
        check(c.blockedUsers == std::vector<std::string>{"금지", "User"}, "공백과 중복을 빼고 차단");
        drawScreen(), click(432,92);
        check(c.blockedUsers == std::vector<std::string>{"금지"}, "차단 해제");
        click(217,40);
        for (char32_t ch : std::u32string(U"하")) current->typed(ch);
        current->preedit(Preedit{"늘", 1, 0});
        click(403,40);
        check(c.blockedUsers == std::vector<std::string>{"금지", "하늘"}, "조합 중인 한글까지 차단");
        drawScreen(), click(432,92);
        click(300,340);
    }
    check(title() == "imgurpreview.screen.config", "설정으로 돌아옴");
    if (current) {
        current->scrolled(200,60,0,-100), drawScreen(), click(300,310);
        check(c.maxImages == 20 && c.displayMode == C::POPUP, "목록 아래 초기화");
    }
    host.open(nullptr);
    bool back = false;
    addons::previews().settings[0].open(host, home, [&] { back = true; }, nullptr);
    click(320,340);
    check(back, "설정의 완료 단추");
    host.open(nullptr);
    OptionHooks hooks;
    hooks.directory = home / "resourcepacks";
    hooks.save = [] {};  // 정하지 않으면 지금 폴더에 options.txt 를 적는다
    host.open(optionScreen(host, OptionPage::Equilient, hooks));
    click(310,47);  // 켠 애드온이 이것뿐이라 첫 줄이다
    check(title() == "imgurpreview.screen.config", "실제 애드온 옵션에서 설정으로");
    click(320,340);
    check(current && title() != "imgurpreview.screen.config", "완료하면 애드온 옵션으로 복귀");
    host.open(nullptr);
    for (const auto mode : {C::CHAT_EMBED, C::POPUP}) {  // 메뉴를 열어 둔 동안 그림이 오면 자주·검정 바둑판이 보였다
        fresh(), c.reset(), c.displayMode = mode, paint();
        const int before = uploads;
        h.addChat(Component::literal(mode == C::POPUP ? "imgur.com/menu2" : "imgur.com/menu1"));
        paint(), settle(media, now), p.frame(2, false), paint(), now += 400, paint();
        check(uploads == before + 1, "메뉴에 가려진 동안 온 그림도 그리기 전에 올린다");
        now += 400, paint(), p.frame(2, true), paint();
        check(uploads == before + 1, "메뉴를 닫은 뒤 다시 올리지 않는다");
    }
    fresh(), c.reset(), say("imgur.com/final");
    const int sent = uploads;
    h.guests = addons::chat(place);
    auto& next = dynamic_cast<P&>(*h.guests.front());
    GuiGraphics g(1280,720,2,atlas,fonts,font,language);
    HudInput in;
    in.millis = now;
    h.draw(g,in,Hud::Chat);
    check(next.entries().size() == 1 && uploads > sent && !next.config().firstRun, "자원 다시 읽기와 안내 중복 방지");
    next.config().youtubePlayMode = C::AUTO;
    h.addChat(Component::literal("youtu.be/abcdefghijk"));
    const auto drawVideo = [&] {
        GuiGraphics scene(1280,720,2,atlas,fonts,font,language);
        in.millis = now;
        h.draw(scene,in,Hud::Chat);
    };
    drawVideo(), settle(*next.pictures, now), now += 400, drawVideo();
    check(bool(next.video()), "서버 전환 직전 재생");
    next.left();
    check(next.entries().empty() && !next.video(), "서버 전환");
    const auto slow = LP::parse("imgur.com/waiting");
    auto gate = std::make_shared<std::atomic<bool>>(false);
    next.pictures->network = [gate](const std::string&) {
        while (!*gate) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return gif();
    };
    host.open(pictureScreen(host, next.pictures, slow));
    next.pictures->poll(now);
    check(next.pictures->busy() && current->key({41}) && !current, "받는 중이라도 바로 닫는다");
    previous.clear();
    *gate = true;
    settle(*next.pictures, now);
}
int main() try {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    SetConsoleOutputCP(CP_UTF8);
    SetDllDirectoryW(L"dev\\natives");
    addons::enable({"previews"});
    std::vector<fs::path> old;  // 브라우저가 쥐고 있어 지난번에 못 지운 것
    for (const auto& e : fs::directory_iterator("build")) if (e.path().filename().string().rfind("preview-check-", 0) == 0) old.push_back(e.path());
    for (const auto& p : old) { std::error_code busy; fs::remove_all(p, busy); }
    const auto home = fs::absolute(fs::path("build") / ("preview-check-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64())));
    fs::create_directories(home);
#if MC >= 260400
    // 26.3 표만 있는 작업 폴더에서는 26.4가 읽는 항목을 시험용 사본에 더한다.
    if (read("data/lobby_options.tsv").find("improvedFog\t") == std::string::npos) {
        const auto root = fs::current_path();
        fs::create_directories(home / "data");
        for (const auto* name : {"codes", "keys", "options", "controls", "presets"}) {
            const auto file = fs::path("data") / ("lobby_" + std::string(name) + ".tsv");
            fs::copy_file(file, home / file);
        }
        std::ofstream(home / "data/lobby_options.tsv", std::ios::app) << "\nimprovedFog\ttrue\n";
        fs::current_path(home);
        Options init;
        fs::current_path(root);
    }
#endif
    const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    settings(home / "settings"), links(), media(home), loader(), screens(home / "client");
    if (SUCCEEDED(com)) CoUninitialize();
    std::printf("%d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("verify_previews: %s\n", e.what());
    return 1;
}
