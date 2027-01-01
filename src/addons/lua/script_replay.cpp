// Lua 의 replay: 접속을 파일로 남기고 알아본다 (docs/ADDONS.md 의 Recording). 적는 일은 본체(src/recording.cpp)가 한다
#include "script.h"

#include "../../recording.h"
#include "../../screen.h"
#include "../../server_packs.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ctime>

namespace mc::addons::lua {
namespace fs = std::filesystem;
namespace {

constexpr const char* kRecording = "equilient.recording";

std::string named(lua_State* l) {
    const std::string name = str(l, 1, 1024);
    if (!dataName(name) || !dataName(name + Recording::kEnding)) luaL_argerror(l, 1, "invalid name");  // 폴더 없이 이름 하나. 규칙은 file 과 같다
    return name;
}
fs::path folder(lua_State* l) {
    const View* v = script(l).owner.view();
    return v && !v->at.home.empty() ? v->at.home / Recording::kFolder : fs::path();
}

int arm(lua_State* l) {
    luaL_checktype(l, 1, LUA_TBOOLEAN);
    Running& r = script(l).owner;
    r.changes.record = lua_toboolean(l, 1) != 0;
    return r.refresh(false), 0;
}
void pushRecording(lua_State* l, const std::shared_ptr<Recording>& now) {
    Script& s = script(l);
    static int made = 0;
    const int id = *static_cast<int*>(lua_newuserdatauv(l, sizeof(int), 0)) = --made;
    luaL_setmetatable(l, kRecording);
    lua_rawgeti(l, LUA_REGISTRYINDEX, s.handles);
    for (auto i = s.recordings.begin(); i != s.recordings.end();) {  // Lua 가 버린 것을 놓는다 (script_shapes.cpp 의 sweep)
        const bool gone = lua_rawgeti(l, -1, i->first) == LUA_TNIL;
        lua_pop(l, 1), i = gone ? s.recordings.erase(i) : std::next(i);
    }
    s.recordings[id] = {now, now->progress};
    lua_pushvalue(l, -2), lua_rawseti(l, -2, id), lua_pop(l, 1);
}
std::shared_ptr<Recording> here(lua_State* l) {  // 앞에 있는 접속의 것
    const View* v = script(l).owner.view();
    return v ? v->at.ui.recording : nullptr;
}
int record(lua_State* l) {
    const std::string name = named(l);
    const auto now = here(l);
    if (const char* why = !now ? "not armed" : !script(l).owner.joined ? "not in a world" : now->begin(name)) return lua_pushnil(l), lua_pushstring(l, why), 2;
    return pushRecording(l, now), 1;
}
int recording(lua_State* l) {  // 이미 도는 녹화. 다시 읽은(F3+T) 애드온이 이어 받는다
    const auto now = here(l);
    if (!now || now->progress->stage != RecordingProgress::Running) return lua_pushnil(l), 1;
    pushRecording(l, now);
    return lua_pushlstring(l, now->name().data(), now->name().size()), 2;
}
int playing(lua_State* l) {  // 앞에 있는 것이 다시 보기면 그 세션. sessions 와 달리 창 위의 줄을 띄우지 않는다
    const View* v = script(l).owner.view();  // 다시 보기가 아니면 list 도 부르지 않는다. 그것만으로 줄이 생긴다
    if (v && v->at.ui.game.replaying && TabHost::now) for (const Tab& t : TabHost::now->list()) if (t.front && t.replay) return pushSession(l, t);
    return lua_pushnil(l), 1;
}
int rename(lua_State* l) {
    const std::string from = named(l), to = str(l, 2, 1024);
    if (!dataName(to) || !dataName(to + Recording::kEnding)) luaL_argerror(l, 2, "invalid name");
    const auto refuse = [&](const char* why) { return lua_pushboolean(l, 0), lua_pushstring(l, why), 2; };
    const fs::path at = folder(l), old = at / fs::u8path(from + Recording::kEnding), next = at / fs::u8path(to + Recording::kEnding);
    std::error_code none;
    if (at.empty() || fs::symlink_status(old, none).type() != fs::file_type::regular) return refuse("no such recording");
    if (Recording::busy(old)) return refuse("being recorded");
    const bool same = _wcsicmp(old.c_str(), next.c_str()) == 0;  // 대소문자만 바꾼다
    const auto claim = same ? std::shared_ptr<void>() : Recording::reserve(next);  // 막 시작해 아직 파일이 없는 이름도 있다
    if (!same && (!claim || fs::exists(fs::symlink_status(next, none)))) return refuse("name taken");
    if (!MoveFileExW(old.c_str(), next.c_str(), 0)) return refuse("the file could not be renamed");  // 다시 보는 중이면 잡혀 있다
    return lua_pushboolean(l, 1), 1;
}

const Script::Taped& mine(lua_State* l) { return script(l).recordings.at(*static_cast<int*>(luaL_checkudata(l, 1, kRecording))); }
int time(lua_State* l) { return lua_pushnumber(l, mine(l).progress->seconds()), 1; }
int size(lua_State* l) { return lua_pushinteger(l, mine(l).progress->bytes), 1; }
int state(lua_State* l) { return lua_pushstring(l, RecordingProgress::kStages[mine(l).progress->stage]), 1; }
int stop(lua_State* l) {
    const auto& which = mine(l);
    const auto on = which.progress->stage == RecordingProgress::Running ? which.on.lock() : nullptr;
    if (on) on->stop();
    return lua_pushboolean(l, on != nullptr), 1;
}

int list(lua_State* l) {
    std::vector<std::string> names;
    std::error_code error, gone;
    const fs::path at = folder(l);
    if (!at.empty() && fs::symlink_status(at, error).type() == fs::file_type::directory) for (fs::directory_iterator it(at, error), end; !error && it != end; it.increment(error)) {
        if (names.size() >= 65536) return luaL_error(l, "replay.list: too many files");
        if (!(names.size() & 63)) script(l).check(l);
        std::string name;
        try { name = it->path().filename().u8string(); } catch (const std::exception&) { continue; }  // 짝이 없는 글자
        const std::size_t stem = name.size() - std::min(name.size(), std::strlen(Recording::kEnding));
        if (_stricmp(name.c_str() + stem, Recording::kEnding) == 0 && dataName(name) && dataName(name.substr(0, stem)) && it->symlink_status(gone).type() == fs::file_type::regular) names.push_back(name.substr(0, stem));
    }
    std::sort(names.begin(), names.end());
    lua_createtable(l, int(names.size()), 0);
    int n = 0;
    for (const std::string& name : names) lua_pushlstring(l, name.data(), name.size()), lua_rawseti(l, -2, ++n);
    return 1;
}
int info(lua_State* l) {  // 머리만 읽는다. 쓰는 도중에 꺼진 것도 머리에는 마지막 1초쯤 앞까지 적혀 있다
    const std::string name = named(l);
    const fs::path at = folder(l);
    RecordingHead h;
    try {
        if (at.empty()) return lua_pushnil(l), 1;
        h = RecordingHead::read(at / fs::u8path(name + Recording::kEnding));
    } catch (const ProtocolError&) { return lua_pushnil(l), 1; }
    const auto text = [&](const char* key, const std::string& value) { lua_pushlstring(l, value.data(), value.size()), lua_setfield(l, -2, key); };
    lua_createtable(l, 0, 7);
    lua_pushnumber(l, h.length()), lua_setfield(l, -2, "length");
    lua_pushinteger(l, h.protocol), lua_setfield(l, -2, "protocol");
    lua_pushboolean(l, h.playable()), lua_setfield(l, -2, "playable");
    const fs::path file = at / fs::u8path(name + Recording::kEnding);
    std::error_code none;
    const auto size = fs::file_size(file, none);
    if (!none) lua_pushinteger(l, lua_Integer(size)), lua_setfield(l, -2, "size");
    lua_pushboolean(l, Recording::busy(file)), lua_setfield(l, -2, "recording");
    char date[32] = "";
    std::tm local{};
    if (const std::time_t t = h.date / 1000; !localtime_s(&local, &t)) std::strftime(date, sizeof date, "%Y-%m-%d %H:%M:%S", &local);  // client.date 와 같은 모양
    text("version", h.game), text("server", h.server), text("date", date);
    lua_createtable(l, int(h.packs.size()), 0);
    int n = 0;
    for (const auto& p : h.packs) {
        lua_createtable(l, 0, 2), text("hash", p.hash);
        lua_pushboolean(l, !p.hash.empty() && fs::is_regular_file(ServerPacks::place(at.parent_path(), p.id, p.hash), none)), lua_setfield(l, -2, "present");
        lua_rawseti(l, -2, ++n);
    }
    return lua_setfield(l, -2, "packs"), 1;
}

int open(lua_State* l) {
    const std::string name = named(l);
    const Script& s = script(l);
    if (!s.inKey && !s.inClick && !s.gesture) return luaL_error(l, "replay.open requires a key or click");
    const auto refuse = [&](const std::string& why) { return lua_pushnil(l), lua_pushlstring(l, why.data(), why.size()), 2; };
    if (!TabHost::now) return refuse("not available now");
    RecordingHead h;
    try {
        h = RecordingHead::read(folder(l) / fs::u8path(name + Recording::kEnding));
        if (!h.playable()) return refuse("made with Minecraft " + h.game);
    } catch (const ProtocolError&) { return refuse("no such recording"); }
    for (const Tab& t : TabHost::now->list()) if (t.replay) return refuse("a recording is open already");
    Tab t;
    t.id = TabHost::now->watch(name);
    t.name = name, t.state = "connecting", t.replay = true;
    if (Reel* r = TabHost::now->reel(t.id)) r->length = h.length();  // 바로 이어서 옮기라고 할 수 있게
    return t.id ? pushSession(l, t) : refuse("no free session");
}

}  // namespace

void openReplay(lua_State* l) {
    library(l, "replay", {{"arm", safe<arm>}, {"record", safe<record>}, {"list", safe<list>}, {"info", safe<info>}, {"open", safe<open>}, {"recording", safe<recording>}, {"playing", safe<playing>}, {"rename", safe<rename>}});
    luaL_newmetatable(l, kRecording);
    lua_newtable(l);
    for (const Entry& e : {Entry{"time", safe<time>}, Entry{"size", safe<size>}, Entry{"state", safe<state>}, Entry{"stop", safe<stop>}}) lua_pushcfunction(l, e.call), lua_setfield(l, -2, e.name);
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
    lua_pop(l, 1);
}

}  // namespace mc::addons::lua
