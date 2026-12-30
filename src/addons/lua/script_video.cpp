// Lua 의 video: 유튜브 영상 하나를 게임 창 위의 플레이어로 띄우거나 그림으로 그려 세계에 세우고, 영상의 작은 그림을 받는다 (docs/ADDONS.md 의 Videos)
//   유튜브의 규칙(Required Minimum Functionality): 임베드 플레이어 그대로(광고도), 200 x 200 픽셀 이상, 안 보이면 멈춘다, 저절로 트는 것은 한 번에 하나.
//   가리지 말라는 조항은 숨겨 놓고 조회수를 올리는 것을 막으려는 것이라, 유저가 들어간 서버에서 기둥 같은 것에 가려지는 것은 해당하지 않는다고 본다 (2026-12-30 제작자)
#include "script.h"
#include "../video_player.h"
#include "../../app_name.h"
#include "../../http.h"
#include "../../menu_screens.h"
#include "../../picture_file.h"
#include "../../words.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <cmath>
#include <thread>

namespace mc::addons::lua {

struct Film {  // video.play 한 번
    enum State { Asking, Loading, Playing, Paused, Ended, Failed } state = Loading;
    int serial = 0;  // Lua 가 쥔 v 와 짝짓는다
    std::string id, captions;
    double start = 0;
    int volume = 100, error = 0;
    int x = 0, y = 0, w = 0, h = 0;  // GUI 픽셀. 아직 정하지 않았으면 너비가 0
    bool asked = false;
    int picture = 0;                 // 그림으로 그릴 때의 높이
    unsigned drawn = 0, onHud = 0;   // 그림: 마지막으로 그린 틱 + 1
    int uploaded = 0;                // 그림: 장면을 올려 둔 화면 (View::serial)
    Image image;
    std::unique_ptr<VideoPlayer> player;
    Clock::time_point since;
};

struct Thumbs {  // 받아 둔 작은 그림들. 자리 64개를 돌려 쓴다
    struct Job { std::atomic<bool> done{false}; std::optional<Image> image; };
    struct One { std::string id; std::shared_ptr<Job> job; unsigned used = 0; int shown = 0; };
    std::array<One, 64> all;
};

namespace {

constexpr const char* kFilm = "equilient.video";
int serials = 0;
Clock::time_point made;  // 플레이어를 마지막으로 켠 때

std::string number(lua_State* l, int index) {  // 유튜브의 영상 번호
    const std::string id = str(l, index, 64);
    if (id.size() != 11 || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != id.npos) luaL_error(l, "'%s' is not a YouTube video id", id.c_str());
    return id;
}
std::string sceneName(const Running& r) { return "equilient:addon/" + std::string(r.package.addon.id) + "/video"; }
std::string consent(const Running& r) { return "videoAllowed." + std::string(r.package.addon.id); }  // options.txt 에 두는 이름. 애드온이 고칠 수 없는 곳이다

Film* mine(lua_State* l, int index = 1) {  // 그사이에 끝낸 영상이면 nullptr
    const int serial = *static_cast<int*>(luaL_checkudata(l, index, kFilm));
    Film* f = script(l).owner.film.get();
    return f && f->serial == serial ? f : nullptr;
}

int play(lua_State* l) {
    Script& s = script(l);
    Running& on = s.owner;
    luaL_checktype(l, 1, LUA_TTABLE);
    auto f = std::make_shared<Film>();
    if (!option(l, 1, "id")) return luaL_error(l, "video.play needs an id");
    f->id = number(l, -1), lua_pop(l, 1);
    if (option(l, 1, "start")) f->start = range(l, -1, 0, 1e6), lua_pop(l, 1);
    if (option(l, 1, "volume")) f->volume = int(std::lround(range(l, -1, 0, 100))), lua_pop(l, 1);
    if (option(l, 1, "picture")) f->picture = integer(l, -1, 200, 1080), lua_pop(l, 1);
    if (option(l, 1, "captions")) {
        f->captions = str(l, -1, 16), lua_pop(l, 1);
        for (const char c : f->captions) if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-') return luaL_error(l, "captions: a language code such as \"ko\" is expected");
    }
    const View* v = on.view();
    if (!on.joined || !v || !v->at.window || on.noVideo) return lua_pushnil(l), 1;
    for (Running* r = runningHead; r; r = r->next) r->film.reset();
    f->serial = ++serials;
    if (v->at.ui.options.get(consent(on)) != "true") f->state = Film::Asking;
    *static_cast<int*>(lua_newuserdatauv(l, sizeof(int), 0)) = f->serial;
    luaL_setmetatable(l, kFilm);
    on.film = std::move(f);
    return 1;
}
int place(lua_State* l) {
    const int x = whole(l, 2), y = whole(l, 3), w = whole(l, 4, 1, 20000), h = whole(l, 5, 1, 20000);
    Film* f = mine(l);
    if (f && f->picture) return luaL_error(l, "this video is a picture. Draw it with w:image or g:image");
    if (f) f->x = x, f->y = y, f->w = w, f->h = h;
    return 0;
}
int seek(lua_State* l) {
    const double to = range(l, 2, 0, 1e6);
    if (Film* f = mine(l)) f->player ? f->player->seek(to) : void(f->start = to);
    return 0;
}
int volume(lua_State* l) {
    const int to = int(std::lround(range(l, 2, 0, 100)));
    if (Film* f = mine(l)) f->volume = to;
    return 0;
}
int stop(lua_State* l) {
    if (mine(l)) script(l).owner.film.reset();
    return 0;
}
int state(lua_State* l) {
    static const char* const kNames[] = {"asking", "loading", "playing", "paused", "ended", "failed"};
    const Film* f = mine(l);
    lua_pushstring(l, f ? kNames[f->state] : "stopped");
    return f && f->error > 0 ? (lua_pushinteger(l, f->error), 2) : 1;
}
int time(lua_State* l) {
    const Film* f = mine(l);
    const double at = f && f->player ? f->player->time() : -1;
    return at < 0 ? lua_pushnil(l) : lua_pushnumber(l, at), 1;
}

int thumbnail(lua_State* l) {
    const std::string id = number(l, 1);
    Running& on = script(l).owner;
    View* v = on.view();
    if (!v || !v->at.texture) return lua_pushnil(l), 1;
    if (!on.thumbs) on.thumbs = std::make_shared<Thumbs>();
    auto& all = on.thumbs->all;
    Thumbs::One *one = nullptr, *oldest = &all[0];
    int coming = 0;
    for (auto& t : all) {
        if (t.id == id) one = &t;
        if (t.used < oldest->used) oldest = &t;
        coming += t.job && !t.job->done;
    }
    if (!one) {  // 방금까지 쓰던 자리는 뺏지 않는다. 예순넷이 넘게 그리면 서로 밀어내며 끝없이 받게 된다
        if (coming >= 4 || (!oldest->id.empty() && on.ticks - oldest->used < 200)) return lua_pushnil(l), 1;
        one = oldest, *one = {id, std::make_shared<Thumbs::Job>()};
        std::thread([job = one->job, id] {
            try {
                const Bytes raw = httpGet("https://i.ytimg.com/vi/" + id + "/mqdefault.jpg", {{"User-Agent", APP_NAME}}, 1u << 20, {}, [](std::string_view url) { return url.rfind("https://i.ytimg.com/", 0) == 0; });
                job->image = decodePicture(raw, 320, 180);
            } catch (const std::exception&) {}
            job->done = true;
        }).detach();
    }
    one->used = on.ticks;
    if (!one->job->done || !one->job->image) return lua_pushnil(l), 1;
    const std::string name = "equilient:addon/" + std::string(on.package.addon.id) + "/video/" + std::to_string(one - all.data());
    if (one->shown != v->serial) one->shown = v->serial, v->at.texture(name, *one->job->image);
    return lua_pushlstring(l, name.data(), name.size()), 1;
}

}  // namespace

bool scene(lua_State* l, int index, std::string& name) {
    if (!luaL_testudata(l, index, kFilm)) return false;
    Script& s = script(l);
    Film* f = mine(l, index);
    if (!f) return true;
    if (!f->picture) luaL_error(l, "this video lies on top of the window. Use video.play{picture = 720} to draw it");
    f->drawn = s.owner.ticks + 1;
    if (s.canvas) f->onHud = f->drawn;
    if (f->uploaded == s.owner.view()->serial) name = sceneName(s.owner);
    return true;
}

void openVideo(lua_State* l) {
    library(l, "video", {{"play", safe<play>}, {"thumbnail", safe<thumbnail>}});
    luaL_newmetatable(l, kFilm);
    lua_newtable(l);
    for (const Entry& e : std::initializer_list<Entry>{{"place", safe<place>}, {"seek", safe<seek>}, {"volume", safe<volume>}, {"stop", safe<stop>}, {"state", safe<state>}, {"time", safe<time>}})
        lua_pushcfunction(l, e.call), lua_setfield(l, -2, e.name);
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
    lua_pop(l, 1);
}

bool View::film(int scale, bool seen) {  // 프레임마다
    Film* f = on.film.get();
    if (!f) return false;
    const Screen* open = at.ui.now ? at.ui.now() : nullptr;
    if (f->state == Film::Asking) {  // 처음 한 번. 다른 화면이 닫힌 다음에
        if (open || std::exchange(f->asked, true) || !at.ui.open) return false;
        const std::string name = on.package.addon.name.now();
        at.ui.open(menus::confirm(at.ui, Component::literal(phrase("Play YouTube videos?", "유튜브 영상을 틀까요?")),
            Component::literal(name + phrase(" wants to play YouTube videos in the game window.\nYouTube then sees your IP address, as when you watch in a browser.", " 애드온이 게임 창 안에서 유튜브 영상을 틀려고 합니다.\n브라우저로 볼 때처럼 유튜브가 IP 주소를 알게 됩니다.")),
            [&r = on, &ui = at.ui, serial = f->serial](bool yes) {
                if (yes) {
                    ui.options.set(consent(r), "true");
                    if (ui.saveControls) ui.saveControls();
                } else r.noVideo = true;
                if (r.film && r.film->serial == serial) yes ? void(r.film->state = Film::Loading) : r.film.reset();
                if (ui.open) ui.open(nullptr);
            }));
        return false;
    }
    if (f->state >= Film::Ended) return false;
    const HWND window = static_cast<HWND>(at.window);
    RECT area{};
    GetClientRect(window, &area);
    // 창 위의 것: 채팅, 칸이 있는 화면, 애드온의 화면에서는 그대로 보인다. 일시 정지나 묻는 창은 가리지 않는다. 그림: 애드온이 그리는 동안
    const bool shown = f->picture ? f->drawn && on.ticks + 1 - f->drawn <= 10 && !IsIconic(window) : f->w && !IsIconic(window) && area.right >= 200 && area.bottom >= 200 && (seen || (open && (open->guestScreen() || open->slotItem(0))));
    const int w = std::clamp(f->w * scale, 200, std::max(200, int(area.right))), h = std::clamp(f->h * scale, 200, std::max(200, int(area.bottom)));
    const int x = std::clamp(f->x * scale, 0, std::max(0, int(area.right) - w)), y = std::clamp(f->y * scale, 0, std::max(0, int(area.bottom) - h));
    const int loud = int(std::lround(f->volume * std::clamp(at.ui.options.soundVolumes[0], 0., 1.)));
    if (!f->player) {
        if (!shown || Clock::now() - made < std::chrono::milliseconds(500)) return false;  // 틱마다 새로 틀어도 브라우저를 그만큼 켜지는 않는다
        made = Clock::now();
        try {
            f->player = std::make_unique<VideoPlayer>(window, "dev/natives/WebView2Loader.dll", std::filesystem::temp_directory_path() / APP_NAME / "webview2", f->picture);
        } catch (const std::exception&) { return f->state = Film::Failed, false; }
        f->player->play(f->id, int(f->start), loud, f->captions), f->since = Clock::now();
    }
    f->player->setVolume(loud);
    if (const std::string url = f->player->takeLink(); seen && at.ui.link && url.find(f->id) != url.npos) at.ui.link("https://www.youtube.com/watch?v=" + f->id);  // 제목을 눌렀다
    using P = VideoPlayer::State;
    const P now = f->player->state();
    const auto passed = std::chrono::duration<double>(Clock::now() - f->since).count();
    f->player->place(x, y, w, h, shown && (f->picture || now == P::Playing || now == P::Paused || (f->player->ready() && passed > .4)));
    const bool painted = f->picture && at.texture && f->player->picture(f->image);
    if (painted) at.texture(sceneName(on), f->image), f->uploaded = serial;
    f->state = now == P::Playing ? Film::Playing : now == P::Paused ? Film::Paused : now == P::Ended ? Film::Ended : now == P::Failed || now == P::Closed || (passed > 20 && now == P::Opening) ? Film::Failed : Film::Loading;
    if (f->state >= Film::Ended) f->error = std::max(0, f->player->error()), f->player.reset(), f->uploaded = 0;
    return painted && f->onHud && on.ticks + 1 - f->onHud <= 10;
}

}  // namespace mc::addons::lua
