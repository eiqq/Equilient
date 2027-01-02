// 빌드 없이 넣는 애드온 (src/addons/lua): 꾸러미와 addon.json, 켜고 끄기, 키와 설정, 가두기, 시간과 메모리의 한도, Lua 에 내준 것 모두
// 창 없이 build/loader_check 안에서 해 본다. 예제(examples/addons)도 읽어 돌려 본다
#include "../skins.h"
#include "../third_person.h"
#include "../addons/addons.h"
#include "../menu_screens.h"
#include "../sound.h"
#include "../particles.h"
#include "../addons/lua/script.h"
#include "../block_group.h"
#include "../block_models.h"
#include "../chat_screen.h"
#include "../container_screen.h"
#include "../debug_screen.h"
#include "../dialog_screen.h"
#include "../entity_look.h"
#include "../widgets.h"
#include "../encode.h"
#include "../gen/packet_ids.h"
#include "../game.h"
#include "../gizmos.h"
#include "../hands.h"
#include "../hud_feed.h"
#include "../instances.h"
#include "../interaction.h"
#include "../item_codec.h"
#include "../item_tooltip.h"
#include "../physics.h"
#include "../mesher.h"
#include "../options.h"
#include "../pack.h"
#include "../picture_file.h"
#include "../player.h"
#include "../play.h"
#include "../http.h"
#include "../lobby_screens.h"
#include "../recording.h"
#include "../replay.h"
#include "../server_packs.h"
#include "../screen.h"
#include "../server_list.h"
#include "../session.h"
#include "../toasts.h"
#include "../version.h"
#include "../option_screens.h"
#include "../world_options.h"
#include <atomic>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <sstream>
#include <thread>
#include <winsock2.h>
#include <windows.h>
#include <winioctl.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <regex>
#include <thread>

using namespace mc;
namespace fs = std::filesystem;
namespace lua = mc::addons::lua;
static int bad = 0, count = 0;
static const fs::path project = fs::current_path();
static void check(bool ok, const std::string& what) {
    count++, bad += !ok;
    if (!ok) std::printf("틀림: %s\n", what.c_str());
}
static fs::path kRoot = "build/loader_check";  // 뒤에 이 exe 의 폴더 이름이 붙는다. 여러 판을 함께 검사해도 섞이지 않게
static int only = -1;  // 딸린 프로세스에서: 이 덫 하나만 해 본다 (traps)
static void put(const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()), std::ofstream(p, std::ios::binary) << text; }
static std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
static std::string manifest(const std::string& id, const std::string& more = {}) { return "{\"api\": 1, \"id\": \"" + id + "\", \"name\": \"" + id + "\"" + more + "}"; }

// 누르지 않고 담은 진짜 zip. claim: 마지막 파일의 머리에 적을 풀린 크기 (펴기 전에 크기를 보는지)
static std::string zip(const std::vector<std::pair<std::string, std::string>>& files, std::uint32_t claim = 0) {
    const auto crc = [](const std::string& s) {
        std::uint32_t c = 0xffffffff;
        for (const unsigned char b : s) {
            c ^= b;
            for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320 & (0 - (c & 1)));
        }
        return ~c;
    };
    const auto u16 = [](std::string& to, std::uint32_t v) { to += char(v & 255), to += char(v >> 8 & 255); };
    const auto u32 = [&](std::string& to, std::uint32_t v) { u16(to, v & 0xffff), u16(to, v >> 16); };
    std::string out, central;
    for (const auto& [name, data] : files) {
        const bool lie = claim && &data == &files.back().second;
        const std::uint32_t at = std::uint32_t(out.size()), size = std::uint32_t(data.size()), sum = crc(data);
        for (std::string* to : {&out, &central}) {
            u32(*to, to == &out ? 0x04034b50 : 0x02014b50);
            if (to == &central) u16(*to, 20);
            u16(*to, 20), u16(*to, 0), u16(*to, lie ? 8 : 0), u16(*to, 0), u16(*to, 0);
            u32(*to, sum), u32(*to, size), u32(*to, lie ? claim : size), u16(*to, std::uint32_t(name.size())), u16(*to, 0);
            if (to == &central) u16(*to, 0), u16(*to, 0), u16(*to, 0), u32(*to, 0), u32(*to, at);
            *to += name;
        }
        out += data;
    }
    const std::uint32_t start = std::uint32_t(out.size()), n = std::uint32_t(files.size());
    out += central;
    u32(out, 0x06054b50), u16(out, 0), u16(out, 0), u16(out, n), u16(out, n), u32(out, std::uint32_t(central.size())), u32(out, start), u16(out, 0);
    return out;
}
static std::string dot() {  // 1x1 PNG
    static const unsigned char kPng[] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 0x0d, 0x49, 0x48, 0x44, 0x52, 0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0, 0x1f, 0x15, 0xc4, 0x89,
                                         0, 0, 0, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x64, 0x60, 0xf8, 0x5f, 0x0f, 0, 0x02, 0x87, 0x01, 0x80, 0xeb, 0x47, 0xba, 0x92,
                                         0, 0, 0, 0, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
    return {reinterpret_cast<const char*>(kPng), sizeof kPng};
}
static std::string iphone(std::uint32_t w) {  // 애플식 PNG (CgBI 가 IHDR 앞에 온다). 16~23번째 바이트는 1 x 1 로 보이지만 진짜 크기는 w x 1
    const auto u32 = [](std::string& to, std::uint32_t v) { for (int i = 24; i >= 0; i -= 8) to += char(v >> i & 255); };
    const auto chunk = [&](std::string& to, const char* type, const std::string& data) { u32(to, std::uint32_t(data.size())), to += type, to += data, u32(to, 0); };
    std::string out = dot().substr(0, 8), head, data, row(1 + w * 4, '\0');
    u32(head, w), u32(head, 1), head += std::string("\x08\x06\0\0\0", 5);
    data += '\x01', data += char(row.size() & 255), data += char(row.size() >> 8), data += char(~row.size() & 255), data += char(~row.size() >> 8 & 255), data += row;  // 누르지 않은 deflate 한 덩이
    chunk(out, "CgBI", std::string("\0\0\0\1\0\0\0\1", 8)), chunk(out, "IHDR", head), chunk(out, "IDAT", data), chunk(out, "IEND", "");
    return out;
}

// Lua 조각을 그 애드온의 상태에서 돌리고 돌려준 것을 글로 준다. 오류가 났거나 꺼져 있으면 "!"
static std::string ask(lua::Script& s, const std::string& code, int ms = lua::kCallMs) {
    std::string out = "!";
    s.call([&](lua_State* l) {
        if (luaL_loadbufferx(l, code.data(), code.size(), "=check", "t") != LUA_OK) lua_error(l);
        lua_call(l, 0, 1);
        std::size_t size = 0;
        const char* text = luaL_tolstring(l, -1, &size);
        out.assign(text, size);
    }, ms);
    return out;
}

static void empty() {  // 아무것도 읽기 전에
    check(!addons::Controls::leaving && !addons::depart({addons::Departure::Lost},{},nullptr).delay(), "애드온 없이 떠나기");
    const fs::path none = kRoot / "none/addons";
    const std::size_t before = addons::active().size();
    addons::load(none, {});
    check(addons::packages(none).empty() && addons::active().size() == before && !fs::exists(kRoot / "none"), "폴더가 없으면 아무것도 없고 만들지도 않는다");
    fs::create_directories(none);
    addons::load(none, {});
    check(addons::packages(none).empty() && addons::active().size() == before && fs::is_empty(none), "폴더가 비어 있어도");
}

static void packages() {  // 런처가 보는 것: addon.json 만 읽는다
    const fs::path at = kRoot / "broken";
    const auto folder = [&](const std::string& name, const std::string& json, const std::string& code = "print('hi')") {
        put(at / name / "addon.json", json);
        if (!code.empty()) put(at / name / "main.lua", code);
    };
    folder("a_notjson", "{nope");
    folder("b_noapi", R"({"id": "noapi", "name": "x"})");
    folder("c_newapi", "{\"api\": " + std::to_string(lua::kApi + 1) + ", \"id\": \"newapi\", \"name\": \"x\"}");
    folder("d_badid", R"({"api": 1, "id": "Bad Id", "name": "x"})");
    folder("e_device", R"({"api": 1, "id": "con", "name": "x"})");
    folder("f_noname", R"({"api": 1, "id": "noname"})");
    folder("g_wrongmc", R"({"api": 1, "id": "wrongmc", "name": "x", "minecraft": ["1.8"]})");
    folder("h_badkey", R"({"api": 1, "id": "badkey", "name": "x", "keys": [{"id": "k", "name": "K", "default": "nosuchkey"}]})");
    const auto toggles = [](int n) {
        std::string out;
        for (int i = 0; i < n; i++) out += ",{\"type\": \"toggle\", \"id\": \"s" + std::to_string(i) + "\", \"name\": \"S\"}";
        return out;
    };
    folder("titled", R"({"api": 1, "id": "titled", "name": "Titled", "settings": [{"type": "header", "name": {"en": "Chat", "ko": "채팅"}})" + toggles(64) + R"(, {"type": "header", "name": "Last"}]})");
    folder("titled_many", R"({"api": 1, "id": "toomany", "name": "x", "settings": [{"type": "header", "name": "T"})" + toggles(65) + "]}");
    folder("titled_none", R"({"api": 1, "id": "nameless", "name": "x", "settings": [{"type": "header"}]})");
    folder("i_badset", R"({"api": 1, "id": "badset", "name": "x", "settings": [{"type": "knob", "id": "s", "name": "S"}]})");
    folder("j_nomain", manifest("nomain"), "");
    folder("k_biglua", manifest("biglua"), std::string(lua::kScriptBytes + 1, ' '));
    put(at / "l_notzip.eqa", "this is not a zip");
    put(at / "m_nojson.eqa", zip({{"main.lua", "print('hi')"}}));
    put(at / "n_huge.eqa", zip({{"addon.json", manifest("huge")}, {"main.lua", "print('hi')"}, {"textures/big.png", "x"}}, 100u << 20));
    folder("o_twin1", manifest("twin"));
    folder("p_twin2", manifest("twin"));
    folder("q_builtin", manifest("previews"));
    folder("r_fine", R"({"api": 1, "id": "fine", "name": {"en": "Fine", "ko": "좋음"}, "description": {"en": "Works.", "ko": "됩니다."}, "version": "1.2", "author": "Alex", "minecraft": ["1.8", ")" MC_NAME R"("]})");
    folder("s_slider", R"({"api": 1, "id": "slider", "name": "x", "settings": [{"type": "slider", "id": "s", "name": "S", "min": 5, "max": 1}]})");
    // 일부러 고약하게 만든 것
    folder("t_bytes", "{\"api\": 1, \"id\": \"bytes\", \"name\": \"" + std::string(300, '\x80') + "\"}");
    folder("t_deep", std::string(100000, '['));
    folder("t_num", R"({"api": 1e999, "id": "num", "name": "x"})");
    folder("t_set", R"({"api": 1, "id": "set", "name": "x", "settings": [{"type": "slider", "id": "s", "name": "S", "min": -1e999, "max": 5, "step": 0}]})");
    std::string lost = zip({{"addon.json", manifest("lost")}, {"main.lua", ""}});
    lost.replace(lost.size() - 6, 4, "\xf0\xff\xff\xff");  // 목록이 파일 밖에 있다고 적힌 zip
    put(at / "u_far.eqa", lost);
    folder("v_text", manifest("badtext", R"(,"settings":[{"id":"s","name":"S","type":"text","max":1,"default":"ab"}])"));
    folder("w_host", manifest("badhost", R"(,"web":["127.0.0.1"])"));
    folder("x_host", manifest("duplicate", R"(,"web":["api.example.com","API.EXAMPLE.COM"])"));
    put(at / ".hidden/addon.json", "{");
    put(at / "notes.txt", "x");
    put(at / "plain/readme.txt", "x");
    const std::string tooNew = "addon.json: needs api " + std::to_string(lua::kApi + 1) + ", but this Equilient has api " + std::to_string(lua::kApi) + ". Look for a newer version of the add-on";
    const std::pair<const char*, const char*> kWant[] = {
        {"a_notjson", "addon.json: not valid JSON"}, {"b_noapi", "addon.json: \"api\" is missing"}, {"c_newapi", tooNew.c_str()},
        {"d_badid", "addon.json: \"id\" must be 1 to 32"}, {"e_device", "addon.json: \"id\" must be"}, {"f_noname", "addon.json: \"name\" is missing"},
        {"g_wrongmc", "addon.json: made for Minecraft 1.8, this is " MC_NAME}, {"h_badkey", "there is no key key.keyboard.nosuchkey"},
        {"i_badset", "\"type\" must be toggle, slider, choice, text or header"}, {"j_nomain", "main.lua: the file is missing"}, {"k_biglua", "main.lua: larger than 1 MB"},
        {"l_notzip.eqa", "not a zip file"}, {"m_nojson.eqa", "addon.json: the file is missing"}, {"n_huge.eqa", "larger than 64 MB unpacked"}, {"o_twin1", ""},
        {"p_twin2", "addon.json: another add-on already uses the id twin"}, {"q_builtin", "addon.json: another add-on already uses the id previews"}, {"r_fine", ""},
        {"s_slider", "settings: s: "}, {"t_bytes", "\"name\" is empty"}, {"t_deep", "addon.json: not valid JSON"}, {"t_num", "\"api\" must be a whole number"}, {"t_set", "settings: s: "}, {"titled", ""}, {"titled_many", "a list of at most 64"}, {"titled_none", "\"name\" is missing"}, {"u_far.eqa", "not a zip file"},
        {"v_text", "invalid default text"}, {"w_host", "invalid or repeated host"}, {"x_host", "invalid or repeated host"}};
    const auto found = addons::packages(at);
    check(found.size() == std::size(kWant), "점으로 시작하는 것, 꾸러미가 아닌 폴더와 파일은 보지 않는다: " + std::to_string(found.size()));
    for (std::size_t i = 0; i < found.size() && i < std::size(kWant); i++) {
        const auto& [file, why] = kWant[i];
        check(found[i]->file == file && (*why ? found[i]->problem.find(why) != std::string::npos : found[i]->problem.empty()), std::string(file) + " -> " + found[i]->file + ": " + found[i]->problem);
    }
    if (found.size() == std::size(kWant)) {
        const addons::Package& fine = *found[17];
        {
            const addons::Addon& a = found[23]->addon;
            const auto text = [&](const std::string& key) { for (const addons::Text& w : a.texts) if (w.key == key) return std::string(w.words.english) + "|" + w.words.hangul; return std::string(); };
            using S = addons::Setting;
            check(a.settings.size() == 67 && a.settings[1].kind == S::Header && a.settings[1].id == std::string("titled.-1") && a.settings[2].kind == S::Toggle && a.settings[66].kind == S::Header &&
                  text("options.equilient.titled.-1") == "Chat|채팅" && text("options.equilient.titled.-2") == "Last|Last", "설정 사이의 제목. 64개에 세지 않는다");
        }
        for (const char* v : kVersions) {
            const bool fits = std::string(v) == MC_NAME;
            check(!fine.addon.without.count(v) == fits && lua::one(at / "r_fine", v)->problem.empty() == fits, std::string("버전별로 켤 수 있는 패키지: ") + v);
        }
        check(fine.version == "1.2" && fine.author == "Alex" && fine.addon.id == std::string("fine") && fine.addon.name.english == std::string("Fine") && fine.addon.name.hangul == std::string("좋음") &&
              fine.addon.about.english == std::string("Works.") && fine.addon.about.hangul == std::string("됩니다."), "이름, 설명, 버전, 만든 이. 두 언어 모두");
        check(found[0]->addon.name.english == std::string("a_notjson"), "읽지 못한 것은 파일 이름으로 보인다");
        check(std::strlen(found[19]->addon.name.english) <= 64, "글자가 아닌 바이트로 된 이름도 길이를 자른다: " + std::to_string(std::strlen(found[19]->addon.name.english)));
    }
    korean = true;
    const auto hangul = addons::packages(at);
    check(hangul.size() > 15 && hangul[2]->problem.find("애드온의 새 판을 찾아 보세요") != std::string::npos && hangul[15]->problem.find("이미 쓰는 id") != std::string::npos, "까닭은 한국어로도");
    korean = false;

    const fs::path many = kRoot / "many";
    for (int i = 0; i < 258; i++) put(many / ("p" + std::to_string(1000 + i)) / "addon.json", manifest("p" + std::to_string(1000 + i))), put(many / ("p" + std::to_string(1000 + i)) / "main.lua", "");
    check(addons::packages(many).size() == 256, "256개까지");
}

static void launcher() {  // instance.json 의 off 와 끌어다 놓기
    const fs::path at = kRoot / "instances";
    const std::set<std::string> off{"sleepy", "zzz"};
    Instances all(at, MC_NAME);
    const fs::path home = all.list.at(0).home, card = home.parent_path() / "instance.json";
    all.equip(0, {"previews"}, MC_NAME, off);
    const std::string written = slurp(card);
    check(written.find("\"off\"") != written.npos && written.find("\"sleepy\"") != written.npos && written.find("\"zzz\"") != written.npos, "끈 패키지를 적어 둔다: " + written);
    Instances again(at, MC_NAME);
    check(again.list.at(0).version == MC_NAME && again.list[0].off == off && again.list[0].addons == std::set<std::string>{"previews"} && Instances::at(home).off == off, "다시 읽어도 그대로");
    again.rename(again.copy(0, "Copy"), "Renamed");
    bool kept = false;
    for (const Instance& one : again.list) kept |= one.name == "Renamed" && one.version == MC_NAME && one.off == off && one.addons == std::set<std::string>{"previews"};
    check(kept, "베끼고 이름을 바꿔도 함께 간다");
    all.equip(0, {"previews"}, MC_NAME, {});
    check(slurp(card).find("\"off\"") == std::string::npos && Instances::at(home).off.empty(), "끈 것이 없으면 적지 않는다");

    const fs::path from = kRoot / "drop", to = home / "addons";
    put(from / "zipped.eqa", zip({{"addon.json", manifest("zipped")}, {"main.lua", "print('old')"}}));
    put(from / "folder/addon.json", manifest("folder")), put(from / "folder/main.lua", "print('old')"), put(from / "folder/sub/more.lua", "return 1");
    put(from / "picture.png", dot()), put(from / "plain/readme.txt", "x");
    check(addons::adopt(from / "zipped.eqa", to) && addons::adopt(from / "folder", to) && !addons::adopt(from / "picture.png", to) && !addons::adopt(from / "plain", to), "꾸러미만 받는다");
    check(fs::exists(to / "zipped.eqa") && fs::exists(to / "folder/sub/more.lua") && !fs::exists(to / "picture.png") && !fs::exists(to / "plain"), "인스턴스의 addons 폴더로 베낀다");
    put(from / "folder/main.lua", "print('new')"), fs::remove(from / "folder/sub/more.lua"), put(to / "other.txt", "mine");
    check(addons::adopt(from / "folder", to) && slurp(to / "folder/main.lua") == "print('new')" && !fs::exists(to / "folder/sub/more.lua") && slurp(to / "other.txt") == "mine", "같은 이름은 바꾸고 다른 것은 건드리지 않는다");
    const auto listed = addons::packages(to);
    check(listed.size() == 2 && listed[0]->problem.empty() && listed[1]->problem.empty(), "베낀 것이 목록에 나온다");

    // 폴더 안의 정션(밖을 가리키는 폴더 링크): 읽지도 베끼지도 않는다
    put(kRoot / "secret/peek.lua", "return 'leaked'"), put(from / "linked/addon.json", manifest("linked")), put(from / "linked/main.lua", "");
    std::system(("mklink /J \"" + (from / "linked/out").make_preferred().string() + "\" \"" + (kRoot / "secret").make_preferred().string() + "\" >nul 2>nul").c_str());
    check(fs::exists(from / "linked/out/peek.lua") && !Pack::open(from / "linked", true)->has("out/peek.lua"), "꾸러미 폴더 안의 정션은 읽지 않는다");
    bool barred = false, refused = false;
    try { addons::adopt(from / "linked", to); } catch (const std::exception&) { barred = true; }
    check(barred && !fs::exists(to / "linked") && !fs::exists(to / ".linked"), "정션이 든 폴더는 받지 않는다. 따라가서 베끼지 않는다");
    put(home / "sentinel.txt", "x");
    try { refused = !addons::adopt(from / "folder" / ".", to); } catch (const std::exception&) {}
    check(refused && fs::exists(home / "sentinel.txt") && fs::exists(to / "zipped.eqa"), "이름이 . 인 길은 받지 않는다. 인스턴스의 폴더를 지우지 않는다");
}

static const char* const kHello = R"lua(
seen, failed = {}, {}
local function try(name, f, ...)
  local ok, err = pcall(f, ...)
  if not ok then failed[#failed + 1] = name .. ": " .. tostring(err) end
end
loaded = require("sub.file").n + require("sub.file").n

client.on("join", function() seen.join = (seen.join or 0) + 1 end)
client.on("leave", function() seen.leave = true end)
client.on("dimension", function(name) seen.dimension = type(name) end)
client.on("chat", function(text) seen.chat = text end)
client.on("key", function(id, pressed)
  seen.key = (seen.key or "") .. id .. (pressed and "+" or "-")
  if pressed then seen.copied = pcall(client.copy, "copied text") end
end)
net.on("hello:ping", function(data) seen.ping = data end)

client.on("tick", function()
  seen.ticks = (seen.ticks or 0) + 1
  if seen.ticks > 1 then return end
  try("message", chat.show, "§ahello")
  try("actionbar", hud.actionbar, "bar")
  try("title", hud.title, "Title", {subtitle = "Sub", fade_in = 1, stay = 2, fade_out = 3})
  try("sound", sound.play, "minecraft:block.note_block.pling", {volume = 1, pitch = 1})
  try("sound of the package", sound.play, "sounds/ding.ogg")
  seen.escape = pcall(sound.play, "sounds/../addon.json")
  seen.screen = screen.is_open()
  seen.time = math.type(client.time())
  seen.date = client.date("%H:%M"):match("^%d%d:%d%d$") ~= nil and pcall(client.date, "%Q") == false and pcall(client.date, "%") == false
  seen.fps = math.type(client.fps())
  seen.language = client.language()
  seen.app, seen.minecraft = client.version()
  seen.copy = pcall(client.copy, "x")
  print("log line", 1)
  seen.name = player.name()
  seen.pos = table.concat({player.pos()}, " ")
  seen.rotation = table.concat({player.rotation()}, " ")
  seen.velocity = table.concat({player.velocity()}, " ")
  seen.health = table.concat({player.health()}, " ")
  seen.food = select("#", player.food())
  seen.xp = select("#", player.xp())
  seen.armor = player.armor()
  seen.air = table.concat({player.air()}, " ")
  seen.gamemode = player.gamemode()
  seen.moves = tostring(player.sneaking()) .. tostring(player.sprinting()) .. tostring(player.on_ground())
  seen.selected = player.selected()
  local item = player.item("mainhand")
  seen.item = item and (item.id .. " " .. item.count .. " " .. tostring(item.damage) .. " " .. tostring(item.max_damage) .. " " .. item.name)
  seen.same = player.item(1).id
  seen.empty = tostring(player.item(5)) .. tostring(player.item("offhand")) .. tostring(pcall(player.item, 37)) .. tostring(pcall(player.item, "tail"))
  seen.head = player.item("head").id
  seen.effects = #player.effects()
  local t = player.target()
  seen.target = t and (t.type .. " " .. t.id .. " " .. t.x .. " " .. t.y .. " " .. t.z)
  seen.clock = select("#", world.time())
  seen.weather = world.weather()
  seen.dim = tostring(world.dimension())
  seen.biome = tostring(world.biome())
  seen.address = server.address()
  seen.latency = server.ping()
  local list = server.players()
  seen.players = #list .. " " .. list[1].name .. " " .. list[1].ping
  seen.sent = net.send("hello:pong", "data")
  seen.vanilla = pcall(net.send, "minecraft:brand", "x") or pcall(net.on, "minecraft:register", print) or pcall(net.send, "nocolon", "x")
  seen.down = key.down("toggle")
  seen.nokey = pcall(key.down, "nope")
  seen.camera = camera.view()
  camera.view(2)
  try("particle", particles.spawn, "minecraft:flame", {x = 1, y = 2, z = 3, vy = 0.1})
  seen.settings = tostring(setting("shadow")) .. " " .. setting("size") .. " " .. setting("corner")
  seen.nosetting = pcall(setting, "nope")
end)

client.on("draw_hud", function(g)
  seen.huds = (seen.huds or 0) + 1
  pen = g
  local w, h = g:size()
  seen.size = w .. "x" .. h
  seen.width = g:width("abc")
  seen.text = g:text("abc", 1, 1, 0xff0000, true)
  try("fill", g.fill, g, 0, 0, 10, 10, 0x80000000)
  try("gradient", g.gradient, g, 0, 0, 10, 10, 0xffffff, 0x000000)
  try("outline", g.outline, g, 0, 0, 10, 10, 0xffffff)
  try("image", g.image, g, "textures/dot.png", 0, 0, 8, 8)
  try("image of the game", g.image, g, "minecraft:textures/gui/title/minecraft.png", 0, 0, 8, 8, 0, 0, 1, 1)
  try("sprite", g.sprite, g, "hud/heart/full", 0, 0, 9, 9)
  try("item", g.item, g, "minecraft:diamond", 20, 20, true)
  try("item from the player", g.item, g, player.item("mainhand"), 40, 20, true)
  seen.outside = pcall(g.image, g, "textures/../addon.json", 0, 0, 1, 1) or pcall(g.image, g, "textures/none.png", 0, 0, 1, 1)
  seen.popped = pcall(g.pop, g) or pcall(g.unclip, g)
  g:push() g:move(3, 4) g:scale(2) g:rotate(90) g:pop()
  g:clip(0, 0, 5, 5) g:unclip()
  if smooth then g:smooth() end
  g:push() g:move(500, 500) g:clip(0, 0, 1, 1)
  if failing then error("hud failed") end
end)
)lua";

// 팩이 없는 검사 환경에서도 같은 글자·그림·블록 모델 경로를 거친다
static Resources testResources(bool fixture) {
    if (!fixture && fs::exists(project/"dev/packs.txt")) return loadPackList(project/"dev/packs.txt").at(0).resources;
    const auto path = kRoot / "resources", root = path / "assets/minecraft";
    if (!fs::exists(root)) {
        std::puts("offline resource fixture");
        put(root / "lang/en_us.json", R"({"entity.minecraft.cat":"Cat","entity.minecraft.horse":"Horse","item.minecraft.diamond_sword":"Diamond Sword",
            "chat_screen.title":"Chat Screen","key.keyboard.space":"Space","options.generic_value":"%s: %s","options.on":"On","options.off":"Off",
            "gui.experience.level":"%s","chat.type.text":"<%s> %s","gui.done":"Done","key.keyboard.unknown":"Not bound"})");
        put(root / "font/default.json", R"({"providers":[{"type":"space","advances":{" ":4}}]})");
        put(root / "atlases/blocks.json", R"({"sources":[{"type":"directory","source":"block","prefix":"block/"}]})");
        put(root / "atlases/gui.json", R"({"sources":[{"type":"directory","source":"gui/sprites","prefix":""}]})");
        for (const char* name : {"grass","foliage","dry_foliage"}) put(root / "textures/colormap" / (std::string(name)+".png"), dot());
        for (const auto* name : {"hotbar","hotbar_selection","crosshair","armor_full","food_full","heart/full","heart/container","jump_bar_background","experience_bar_background"})
            put(root / "textures/gui/sprites/hud" / (std::string(name)+".png"), dot());
        fs::create_directories(root / "textures/block");
        for (const std::string name : {"stone","oak_log","grass_block"}) {
            put(root / "blockstates" / (name+".json"), "{\"variants\":{\"\":{\"model\":\"block/"+name+"\"}}}");
            put(root / "models/block" / (name+".json"), "{\"textures\":{\"particle\":\"block/"+name+"\"},\"elements\":[{\"from\":[0,0,0],\"to\":[16,16,16],\"faces\":{\"up\":{\"texture\":\"#particle\",\"tintindex\":0}}}]}");
            Image image{1,1,{180,180,180,255}};
            if (name=="oak_log") image.rgba={130,90,40,255};
            image.save(root / "textures/block" / (name+".png"));
        }
    }
    return Resources({Pack::open(path)});
}

static SoundBank samples();

struct Bench {  // 작은 가짜 세계와 화면
    Resources resources;
    Atlas atlas{resources, "minecraft:gui"};
    FontManager fonts{resources, project/"dev/natives/freetype.dll"};
    Font font{fonts};
    Language language = Language::load(resources, "en_us");
    GuiGraphics g{1280, 720, 2, atlas, fonts, font, language};
    HudInput in;
    Game game{"data", nullptr};
    Interaction play{game};
    Options options;  // 패키지를 읽은 다음에 만든다. 키와 설정이 여기에 든다
    ScreenHost host{game, play, options};
    HudFeed feed{game, options};
    std::vector<std::string> sounds, copied, textures;
    SoundEngine audio{samples(), {{}, "", false, 255}};  // 소리 장치 없이
    SoundEngine* heard = &audio;
    std::vector<Bytes> sent;
    int camera = 0;
    HitResult hit;
    ChatPlace place{host, nullptr, kRoot / "home", [this](const std::string& id, const Image&) { textures.push_back(id); }, &feed};

    explicit Bench(bool fixture=false) : resources(testResources(fixture)) {
        in.chat.focused = true;
        g.resolveItem = [](const ItemStack&, const ItemContext&, ItemRender&) {};  // 아이템의 모델 없이
        host.language = &language, host.address = "example.org", host.font = &font, host.resources = &resources;
        host.sound = [this](const std::string& id, float, float) { sounds.push_back(id); };
        place.sound = [this] { return heard; };
        place.offer = &SoundEngine::offer;
        host.copy = [this](const std::string& text) { copied.push_back(text); };
        game.playerId = 1, game.gameMode = 1, game.myUuid[0] = 7;
        Entity& me = game.entities.add(1, game.registries.id("minecraft:entity_type", "player"));
        me.uuid = game.myUuid, me.pos = {10.5, 64, -3.5}, me.old = {10.5, 64, -4}, me.yRot = 270, me.xRot = 12, me.onGround = true;
        packet::PlayerInfo& info = game.players[game.myUuid];
        Nbt name;
        name.type = Nbt::String, name.text = "Tester";
        info.profile.type = Nbt::Compound, info.profile.fields.emplace_back("name", name), info.listed = true, info.latency = 42;
        Nbt worn;
        worn.type = Nbt::Int, worn.integer = 5;
        play.inventory.item(0) = newItemStack("minecraft:diamond_sword"), play.inventory.item(0).components["minecraft:damage"] = worn;
        play.inventory.item(39) = newItemStack("minecraft:iron_helmet");
        hit.type = HitResult::Block, hit.pos = {1, 2, 3}, feed.hit = &hit;
    }
    addons::Bridge bridge() {
        return {game, options.keys, [this](const Bytes& body) { sent.push_back(body); }, [this] { return host.now && host.now(); }, [this] { return camera; }, [this](int to) { camera = to; }, [] { return static_cast<ParticleEngine*>(nullptr); }};
    }
    lua::View& view(const std::string& id) {
        for (const auto& guest : feed.hud.guests)
            if (auto* v = dynamic_cast<lua::View*>(guest.get()); v && v->on.package.addon.id == id) return *v;
        throw std::runtime_error("붙지 않은 애드온: " + id);
    }
    lua::Script& script(const std::string& id) {
        if (!view(id).on.script) throw std::runtime_error("돌지 않는 애드온: " + id);
        return *view(id).on.script;
    }
    bool frame() {  // 프레임 하나: 붙은 것들이 화면을 다시 그리라고 했는가
        bool changed = false;
        for (const auto& guest : feed.hud.guests) changed |= guest->frame(2, true);
        return changed;
    }
    void draw() { for (const auto& guest : feed.hud.guests) guest->draw(g, in); }
    std::u32string line(int row) {  // 채팅의 아래에서 row 번째 줄
        feed.hud.prepareChat(g, in);
        std::u32string all;
        if (const StyledText* text = feed.hud.visibleChatLine(row)) for (const StyledRun& run : *text) all += run.text;
        return all;
    }
    std::string body(std::size_t i) const { return i < sent.size() ? std::string(sent[i].begin(), sent[i].end()) : std::string(); }
};

static void sandbox(Bench& w, addons::Link& link) {  // 가두기와 한도. 죽을 때마다 새 상태로
    lua::View& v = w.view("probe");
    const auto fresh = [&]() -> lua::Script& { return v.on.shows.clear(), v.on.start(), *v.on.script; };
    const auto ms = [](const auto& since) { return std::chrono::duration_cast<std::chrono::milliseconds>(lua::Clock::now() - since).count(); };
    lua::Script* s = &fresh();
    check(ask(*s, "return tostring(io) .. tostring(os) .. tostring(debug) .. tostring(package) .. tostring(dofile) .. tostring(loadfile) .. tostring(collectgarbage) .. tostring(string.dump)") == "nilnilnilnilnilnilnilnil",
          "io, os, debug, package, dofile, loadfile, collectgarbage, string.dump 은 없다");
    check(ask(*s, "return tostring(load('\\27Lua')) .. tostring(load('\\27LuaT\\0', 'x', 'b')) .. tostring(load(function() local once = not done done = true return once and '\\27Lua' or nil end))") == "nilnilnil",
          "load 는 글이 아닌 코드를 읽지 않는다");
    check(ask(*s, "return load('return 7', 'x', 'b')() + load(function() local once = not again again = true return once and 'return 1' or nil end)() + load('return v', 'x', 't', {v = 2})()") == "10", "글로 된 코드는 읽는다");
    check(ask(*s, "return tostring(pcall(require, '..secret')) .. tostring(pcall(require, 'sub..file')) .. tostring(pcall(require, '/sub/file')) .. tostring(pcall(require, 'C:\\\\x')) .. tostring(pcall(require, 'sub/file')) .. "
                  "tostring(pcall(require, '')) .. tostring(pcall(require, 'nothere'))") == "falsefalsefalsefalsefalsefalsefalse", "require 는 꾸러미 밖으로 나가지 못한다");
    check(ask(*s, "local a, b = require('sub.file'), require('sub.file') return tostring(a == b) .. a.n .. count") == "true11", "require 는 한 번만 돌린다");
    check(ask(*s, "return tostring(tostring({}) == tostring({})) .. tostring(tostring(print) == tostring(pcall)) .. tostring(string.format('%p', {}) == string.format('%p', {}))") == "truetruetrue", "주소가 새지 않는다");
    check(ask(*s, "return tostring(getmetatable(pen or 0)) .. type(client) .. type(player) .. type(world) .. type(server) .. type(net) .. type(save) .. type(json)") == "niltabletabletabletabletabletabletable", "내준 것들");
    check(ask(*s, "return select('#', math.randomseed()) .. select('#', math.randomseed(7)) .. math.type(math.random(6))") == "00integer" &&
          ask(*s, "math.randomseed(42) local a = math.random(1000) math.randomseed(42) return a == math.random(1000)") == "true", "math.randomseed 는 씨앗(상태의 주소가 섞인 것)을 돌려주지 않는다");
    check(ask(*s, "return 1 + 1") == "2" && !s->off, "여기까지 꺼지지 않았다");

    ask(*s, "for i = 1, 2 do client.on('tick', function() local t = client.time() while client.time() - t < 30 do end end) end");
    link.tick();
    check(!s->off, "한 사건을 듣는 함수 둘이 합쳐 60 ms: 괜찮다");
    ask(*s, "client.on('tick', function() local t = client.time() while client.time() - t < 60 do end end)");
    link.tick();
    check(s->off, "듣는 함수들은 100 ms 를 나눠 쓴다. 함수를 늘려 한도를 늘리지 못한다");

    const struct { const char *code, *what; int ms; } kEndless[] = {
        {"while true do end", "끝없이 도는 것", 100},
        {"while true do pcall(function() while true do end end) end", "pcall 로 삼키며 도는 것", 100},
        {"pcall(function() while true do pcall(function() while true do end end) end end) return 1", "겹겹이 삼키는 것", 100},
        {"local co = coroutine.wrap(function() while true do end end) co()", "코루틴 안에서 도는 것", 100},
        {"local co = coroutine.create(function() while true do pcall(error) end end) while true do coroutine.resume(co) end", "코루틴을 되살리며 도는 것", 100},
        {"return ('a'):rep(60):match(('a*'):rep(60) .. 'b')", "끝나지 않는 패턴", 100},
        {"return #string.rep('x', 1e9)", "큰 글자", 5000},
        {"local t = {} for i = 1, 1e9 do t[i] = ('x'):rep(100) .. i end", "커지는 표", 20000},
        {"local s = 'x' while true do s = s .. s end", "두 배씩 커지는 글자", 5000},
    };
    for (const auto& [code, what, limit] : kEndless) {
        s = &fresh();
        const auto since = lua::Clock::now();
        const std::string got = ask(*s, code, limit);
        const auto took = ms(since);
        check(got == "!" && s->off && s->used <= lua::kMemory && (limit > 100 || took < 1500) && v.on.shows.size() == 2, std::string(what) + ": 멈추고 끈다 (" + std::to_string(took) + " ms, " + std::to_string(s->used >> 20) + " MB)");
        check(ask(*s, "return 1") == "!", std::string(what) + ": 꺼진 뒤에는 부르지 않는다");
    }
    s = &fresh();
    check(ask(*s, "return tostring(pcall(string.rep, 'x', 1e9)) .. #string.rep('x', 1000)") == "false1000" && !s->off, "스스로 받아 낸 메모리 부족은 그대로 돈다");

    s = &fresh();
    for (int i = 0; i < 3; i++) ask(*s, "boom()");
    check(!s->off && v.on.shows.size() == 1, "같은 오류는 한 번만 알린다");
    w.frame();
    check(w.line(0) == U"[Probe] main.lua:3: kaboom", "채팅에 [이름] 파일:줄: 까닭");
    for (int i = 0; i < 6; i++) ask(*s, "error('other " + std::to_string(i) + "')");
    check(!s->off && v.on.shows.size() == 6 && ask(*s, "return 5") == "5", "아홉 번까지는 계속 돈다");
    ask(*s, "error('the last')");
    check(s->off && v.on.shows.size() == 8, "열 번째에 끄고 그렇게 알린다");
    w.frame();
    check(w.line(0).find(U"errors") != std::u32string::npos, "끈 까닭 (Switched off until the next reload (F3+T): too many errors)");

    s = &fresh();
    check(ask(*s, "return json.encode({a = {b = {1, 2, {c = true}}}, n = 1.5, i = 42})") != "!", "json.encode");
    check(ask(*s, "local t = json.decode(json.encode({a = {b = {1, 2, {c = true}}}, n = 1.5, i = -42, s = '한글 \"q\" \\\\ \\n', e = {}, big = 2^53}))"
                  "return t.a.b[1] + t.a.b[2] .. tostring(t.a.b[3].c) .. t.n .. math.type(t.n) .. t.i .. math.type(t.i) .. t.s .. type(t.e) .. math.type(t.big)") ==
              "3true1.5float-42integer한글 \"q\" \\ \ntablefloat", "json 을 오가도 그대로");
    check(ask(*s, "local t = json.decode('{\"u\": \"\\\\ud55c\\\\uae00\", \"l\": [1, 2.5, 1e3, false], \"z\": null, \"o\": {}}') return t.u .. #t.l .. t.l[2] .. t.l[3] .. tostring(t.l[4]) .. tostring(t.z)") == "한글42.51000falsenil", "json.decode: 유니코드와 숫자");
    check(ask(*s, "local t = {} t.t = t local u = {{}} u[1][1] = u return tostring(pcall(json.encode, t)) .. tostring(pcall(json.encode, u)) .. tostring(pcall(json.encode, {1, nil, 3, k = 1})) .. tostring(pcall(json.encode, {[{}] = 1}))"
                  " .. tostring(pcall(json.encode, print)) .. tostring(pcall(json.encode, 0/0)) .. tostring(pcall(json.decode, '{')) .. tostring(pcall(json.decode, ('['):rep(100000)))") == "falsefalsefalsefalsefalsefalsefalsefalse",
          "json: 자기를 담은 표, 섞인 표, 함수, nan, 깨진 글은 거절한다");
    check(ask(*s, "local same = {1} return json.encode({same, same}) .. json.encode({}) .. json.encode('a\\0b')") == "[[1],[1]]{}\"a\\u0000b\"", "json: 같은 표를 두 번 담는 것은 된다");

    const fs::path kept = kRoot / "home/addons-data/probe.json";
    check(ask(*s, "return next(save.get()) == nil") == "true" && !fs::exists(kept), "save: 처음에는 비어 있고 파일도 없다");
    check(ask(*s, "save.set({n = 3, list = {1, 2}, s = '한글'}) local t = save.get() return t.n .. #t.list .. t.s") == "32한글" && fs::exists(kept), "save: 적고 읽는다");
    s = &fresh();
    check(ask(*s, "local t = save.get() return t.n .. #t.list .. t.s") == "32한글", "save: 다시 읽어도 남아 있다");
    check(ask(*s, "return tostring(pcall(save.set, {s = string.rep('x', 1100000)})) .. tostring(pcall(save.set, 1)) .. save.get().n") == "falsefalse3" && fs::file_size(kept) < 100, "save: 1 MB 를 넘으면 거절하고 옛것이 남는다");
    put(kept, "{broken");
    s = &fresh();
    check(ask(*s, "return next(save.get()) == nil") == "true", "save: 깨진 파일은 빈 것으로");
    std::set<std::string> made;
    for (const auto& f : fs::recursive_directory_iterator(kRoot / "home")) if (f.is_regular_file() && f.path().string().find("addons-data") != std::string::npos) made.insert(f.path().filename().string());
    check(made == std::set<std::string>{"probe.json"}, "save 말고는 아무것도 만들지 않는다");
}

// ---- 악의를 품은 애드온이 해 볼 만한 것 (dev/기록/애드온_로더_보안검토.md) ----
// 덫: 시간 한도를 벗어나 게임을 세우려는 것. 틀리면 끝나지 않으니 하나씩 딸린 프로세스(자기 자신)에서 해 보고, 30초가 지나면 그것만 끝낸다
// want 가 "!" 이면 시간을 다 쓴 것으로 끝나고 꺼져야 한다. 아니면 그 값을 돌려주고 계속 돌아야 한다
static const struct Trap { const char *code, *what, *want; int ms; } kTraps[] = {
    {"xpcall(function() while true do end end, function() while true do end end)", "xpcall 의 오류 처리 함수에서 도는 것", "!", 100},
    {"setmetatable({}, {__gc = function() while true do end end}) while true do local t = {1} end", "__gc 에서 도는 것", "!", 100},
    {"keep = setmetatable({}, {__gc = function() while true do end end}) return 1", "상태를 닫을 때 __gc 에서 도는 것", "1", 100},
    {"local co = coroutine.wrap(function() local x <close> = setmetatable({}, {__close = function() while true do end end}) while true do end end) co()", "죽은 코루틴의 __close 에서 도는 것", "!", 100},
    {"local function spawn(depth) if depth < 40 then for i = 1, 50 do coroutine.resume(coroutine.create(spawn), depth + 1) end end end spawn(0)", "1000 명령을 넘지 않는 코루틴을 끝없이 만드는 것", "!", 100},
    {"table.move({}, 1, 2^60, 2)", "table.move 로 2^60 칸 옮기기", "!", 100},
    {"table.insert(setmetatable({}, {__len = function() return 2^60 end}), 1, 0)", "길이를 속인 표에 table.insert", "!", 100},
    {"return #string.rep('', 2^62)", "빈 글을 2^62 번 되풀이하기", "0", 100},
    {"local a = ('a'):rep(2^23) return a:find(('a'):rep(2^22) .. 'b', 1, true)", "긴 글에서 긴 글 찾기", "!", 100},
    {"local big = ('9'):rep(3e7) while true do pcall(function() return big | 0 end) end", "아주 긴 글을 숫자로 바꾸기", "!", 100},
    {"local keep = {} for i = 1, 5e5 do keep[i] = {i} end while true do pcall(string.rep, 'x', 1e9) end", "메모리가 모자랄 때마다 도는 전체 수거", "!", 2000},
    {"local big = ('z'):rep(3e7) while true do tonumber(big, 36) end", "tonumber 에 긴 글", "!", 100},
    {"local big = ('x'):rep(3e7) while true do utf8.len(big) end", "utf8.len 에 긴 글", "!", 100},
    {"local big = ('a'):rep(3e7) while true do pcall(string.find, big, '[^b]*b') end", "오류를 삼키며 긴 패턴을 되풀이하기", "!", 100},
    {"local big = ('a=1 '):rep(5e6) while true do pcall(load, big) end", "큰 코드를 되풀이해 읽기", "!", 100},
    {"local s = ('x'):rep(2e7) while true do local t = s .. 'y' end", "큰 글을 되풀이해 잇기", "!", 100},
};
static void trap(Bench& w, const Trap& t) {  // 딸린 프로세스에서
    lua::View& v = w.view("probe");
    v.on.start();
    const auto since = lua::Clock::now();
    const std::string got = ask(*v.on.script, t.code, t.ms);
    const bool off = v.on.script->off;
    v.on.start();  // 옛 상태를 닫는 데에도 한도가 있어야 한다
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(lua::Clock::now() - since).count();
    // 끊겨야 하는 것은 꺼졌으면 된다. 한도를 막 넘긴 부름은 답을 돌려준 뒤에 꺼지기도 한다
    check((*t.want == '!' ? off : got == t.want && !off) && took < t.ms + 1400, std::string(t.what) + ": " + got + (off ? " 꺼짐 " : " 켜짐 ") + std::to_string(took) + " ms");
}
static void traps() {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    for (std::size_t i = 0; i < std::size(kTraps); i++) {
        std::wstring line = L"\"" + std::wstring(self) + L"\" " + std::to_wstring(i);
        STARTUPINFOW start{};
        start.cb = sizeof start;
        PROCESS_INFORMATION made{};
        std::fflush(stdout);
        if (!CreateProcessW(self, line.data(), nullptr, nullptr, TRUE, 0, nullptr, project.c_str(), &start, &made)) return check(false, "딸린 프로세스를 띄우지 못함");
        const bool done = WaitForSingleObject(made.hProcess, 30000) == WAIT_OBJECT_0;
        DWORD code = 1;
        if (!done) TerminateProcess(made.hProcess, 1);
        else GetExitCodeProcess(made.hProcess, &code);
        CloseHandle(made.hThread), CloseHandle(made.hProcess);
        check(done && code == 0, std::string(kTraps[i].what) + (done ? ": 틀림 (위에 적힘)" : ": 30초가 지나도 멈추지 않음"));
    }
}

static void hostile(Bench& w, addons::Link& link) {  // 멈추지는 않는 것들: 깊은 부름, 이상한 값, 본체의 메모리와 디스크와 서버를 괴롭히기
    lua::View& v = w.view("probe");
    const fs::path pack = kRoot / "home/addons/probe", kept = kRoot / "home/addons-data/probe.json";
    const auto fresh = [&]() -> lua::Script& { return v.on.shows.clear(), v.on.start(), *v.on.script; };
    const auto painted = [&](lua::Script& s) { return link.tick(), w.frame(), v.draw(w.g, w.in), ask(s, "return tostring(painted)"); };
    lua::Script* s = &fresh();
    check(ask(*s, R"lua(local n = 0
      local function count(ok) if not ok then n = n + 1 end end
      local function deep() return (('a'):gsub('.', deep)) end
      local function calls() local ok = pcall(calls) return ok end
      local function grows() return 1 + grows() end
      count(pcall(deep)) count(pcall(grows)) calls()
      count(pcall(table.sort, {3, 2, 1, 5, 4, 7, 6, 9, 8, 0}, function() return true end))
      count(pcall(string.match, ('a'):rep(300), ('(a'):rep(250)))
      count(pcall(json.decode, ('['):rep(600) .. (']'):rep(600)))
      count(load(('('):rep(300) .. '1' .. (')'):rep(300)))
      count(pcall(error, setmetatable({}, {__tostring = function() error('again') end})))
      count(pcall(coroutine.wrap(function() error({}) end)))
      local co = coroutine.create(function() local x <close> = setmetatable({}, {__close = function() error('closing') end}) coroutine.yield() end)
      coroutine.resume(co) count(coroutine.close(co))
      count(load('\27Lua', 'x', 'bt')) count(load(coroutine.wrap(function() coroutine.yield('\27Lua') end)))
      return n > 5)lua", 3000) == "true" && !s->off, "깊이 들어가는 부름(gsub, pcall, 패턴, json, 괄호), 오류 안의 오류, 닫다가 나는 오류: 오류로 끝나고 계속 돈다");
    for (const char* thrown : {"setmetatable({}, {__tostring = function() error('again') end})", "setmetatable({}, {__tostring = function() return 1 end})", "nil", "coroutine.create(print)", "print"})
        check(ask(*s, std::string("error(") + thrown + ")") == "!", "글이 아닌 오류");
    check(!s->off && ask(*s, "return 1") == "1", "글이 아닌 오류 다섯 번을 견딘다");

    s = &fresh();
    ask(*s, "error(('x'):rep(200000))");
    w.frame();
    check(w.line(10).find(U"xxxx") == std::u32string::npos, "아주 긴 오류의 글은 잘라서 알린다");

    ask(*s, R"lua(paint = function(g)
      local big = pcall(g.sprite, g, 'hud/heart/full', 0, 0, 1000000, 1000000)
      local much = true
      for i = 1, 100 do much = much and pcall(g.text, g, ('x'):rep(1000), 0, 0) end
      for _, bad in ipairs({0/0, 1/0, -1/0, 2^63, 1e308}) do
        pcall(g.fill, g, bad, bad, bad, bad, 0) pcall(g.text, g, 'x', bad, bad) pcall(g.scale, g, bad, bad) pcall(g.rotate, g, bad) pcall(g.move, g, bad, bad)
        pcall(g.image, g, 'textures/dot.png', 0, 0, 1, 1, bad, bad, bad, bad) pcall(g.clip, g, bad, bad, bad, bad) pcall(g.item, g, {id = 'minecraft:stone', count = bad, damage = bad}, bad, bad)
      end
      local deep = true
      for i = 1, 9 do deep = deep and pcall(g.push, g) end
      for i = 1, 10 do g:scale(10000) end
      g:rotate(45) g:clip(0, 0, 5, 5) g:fill(0, 0, 9, 9, 0) g:item('minecraft:nope', 0, 0, true) g:item({id = 'minecraft:stone', damage = 7}, 0, 0, true)
      g:sprite('no/such', 0, 0, 4, 4) g:image('minecraft:textures/../../x.png', 0, 0, 1, 1)
      return tostring(big) .. tostring(much) .. tostring(deep)
    end)lua");
    bool balanced = false;
    const std::string limits = painted(*s);
    try { w.g.pop(); } catch (const std::logic_error&) { balanced = true; }
    check(limits == "falsefalsefalse" && balanced, "hud: 끝없이 깔리는 그림, 너무 많은 글, 본체보다 깊은 push 는 거절한다. nan 과 inf 는 견딘다: " + limits);

    put(pack / "textures/iphone.png", iphone(2049));
    s = &fresh();
    ask(*s, "paint = function(g) return pcall(g.image, g, 'textures/iphone.png', 0, 0, 8, 8) end");
    const std::string big = painted(*s);
    check(big == "false" && w.textures.back().find("iphone") == std::string::npos, "크기를 숨긴 PNG (2049 x 1 인데 머리는 1 x 1 로 보인다) 는 올리지 않는다: " + big);

    s = &fresh();
    check(ask(*s, R"lua(chat.show('\xff\xfe\xf0') hud.actionbar('\xc3') hud.title('\xe3\x81', {subtitle = '\xf0\x9f\x98'})
      pcall(sound.play, 'minecraft:x', {volume = 0/0, pitch = 1/0}) pcall(particles.spawn, 'minecraft:flame', {x = 1e308, y = -1e308, z = 0, vx = 1e308}) pcall(particles.spawn, 'x', {x = 0/0, y = 0, z = 0}) pcall(camera.view, 0/0)
      pcall(player.item, 2^53) pcall(hud.title, 'x', {subtitle = 'y', fade_in = 1/0}) pcall(client.date, '%') pcall(client.date, '%Z') pcall(client.date, ('%A'):rep(32))
      pcall(net.send, 'minecraft:brand', 'x') pcall(net.send, 'a:b\0c', 'x') pcall(setting, '\0') pcall(key.down, ('k'):rep(100))
      return tostring(pcall(json.encode, ('\1'):rep(5000000))))lua") == "false", "이상한 값들, 그리고 json.encode 는 큰 글을 부풀리지 않는다");
    link.tick(), w.frame();
    check(!w.line(0).empty() && !s->off, "글자가 아닌 바이트로 된 말도 채팅에 놓인다");

    const std::size_t sent = w.sent.size();
    const std::string flood = ask(*s, "local n = 0 for i = 1, 64 do if net.send('probe:x', ('x'):rep(32767)) then n = n + 1 end end return n");
    link.tick();
    check(flood != "!" && std::atoi(flood.c_str()) <= 8 && w.sent.size() - sent <= 8, "net.send: 1초에 보낼 수 있는 양에 한도가 있다: " + flood);

    fs::remove(kept);
    const std::string last = ask(*s, "for i = 1, 50 do save.set({n = i}) end return save.get().n"), once = slurp(kept);
    check(last == "50" && once == "{\"n\":1}", "save.set 을 되풀이해도 디스크에는 1초에 한 번만 쓴다: " + last + " " + once);
    s = &fresh();
    const std::string late = slurp(kept);
    check(late == "{\"n\":50}", "미뤄 둔 것은 상태를 닫을 때 쓴다: " + late);
    fs::remove(kept), fs::create_directories(kept);  // 쓸 수 없게
    const std::string why = ask(*s, "local ok, why = pcall(save.set, {a = 1}) return tostring(ok) .. tostring(why)");
    check(why.rfind("false", 0) == 0 && why.find("loader_check") == why.npos && why.find("addons-data") == why.npos, "쓰지 못한 까닭에 폴더의 길(윈도우 사용자 이름이 든다)이 나오지 않는다: " + why);
    fs::remove_all(kept);
}

static const char* const kCutting = R"lua(
local job = ...
local r = assert(replay.read(job.from))
local w, why = replay.write(job.to, r)
if not w then return worker.send(why) end
local quiet = {}
for _, name in ipairs{"system_chat", "player_chat", "disguised_chat", "set_action_bar_text", "sound"} do quiet[assert(replay.packet(name))] = true end
local began, n = job.first == nil, 0
for seconds, kind, id, data in r.next, r do
  if job.last and seconds > job.last then break end
  if not began and kind == "tick" and seconds >= job.first then w:add(seconds, "start") began = true end
  if job.first == nil or (kind ~= "start" and (began or kind ~= "play" or not quiet[id])) then w:add(seconds, kind, id, data) n = n + 1 end
end
worker.send(n)
local ok, bad = w:close()
worker.send(ok and "closed" or bad)
)lua";
static void hired(const fs::path& at) {  // 일꾼이 돌릴 것들 (workers)
    put(at / "echo.lua", "local first, rest = ... worker.send{first=first, n=select('#',...)} for v in worker.receive do if v=='end' then break end worker.send(v) end");
    put(at / "broken.lua", "worker.send('before')\nlocal x = nil\nx.y = 1");
    put(at / "busy.lua", "worker.send('on') while true do pcall(function() while true do end end) end");
    put(at / "flood.lua", "local big=('x'):rep(1<<20) for i=1,200 do worker.send(big) end");
    put(at / "endless.lua", "while true do worker.send('x') end");
    put(at / "alone.lua", "worker.send(world==nil and player==nil and chat==nil and client==nil and net==nil and web==nil and camera==nil and replay.open==nil and replay.record==nil and file~=nil and json~=nil and bytes~=nil and crypto~=nil and worker.start==nil) "
                            "file.write('made.txt','by a worker') worker.send(file.read('made.txt')) worker.send(require('lib').answer) worker.send(pcall(require,'other:x')) worker.send(worker.receive(0)==nil) worker.send(select(2,pcall(worker.send,print)))");
    put(at / "lib.lua", "return {answer=42}"), put(at / "cut.lua", kCutting);
}

static void game() {
    const fs::path home = kRoot / "home", at = home / "addons";
    put(at / "hello/addon.json", R"({"api": 1, "id": "hello", "name": {"en": "Hello", "ko": "인사"}, "description": {"en": "Says hello.", "ko": "인사를 합니다."}, "version": "1.0", "author": "Steve", "minecraft": [")" MC_NAME R"("],
        "keys": [{"id": "toggle", "name": {"en": "Show or hide"}, "default": "h"}, {"id": "free", "name": "Free"}],
        "settings": [{"type": "toggle", "id": "shadow", "name": "Shadow", "default": true, "help": "Draws the text with a shadow."},
                     {"type": "slider", "id": "size", "name": {"en": "Size", "ko": "크기"}, "min": 1, "max": 4, "step": 1, "default": 2, "unit": "x"},
                     {"type": "choice", "id": "corner", "name": "Corner", "options": ["Top left", {"en": "Top right", "ko": "오른쪽 위"}], "default": 1}]})");
    put(at / "hello/main.lua", kHello), put(at / "hello/sub/file.lua", "count = (count or 0) + 1\nreturn {n = count}"), put(at / "hello/textures/dot.png", dot()), put(at / "hello/sounds/ding.ogg", "OggS");
    put(at / "zipped.eqa", zip({{"addon.json", manifest("zipped")}, {"lib/util.lua", "return {twice = function(n) return n * 2 end}"},
                                {"main.lua", "value = require('lib.util').twice(21)\nclient.on('tick', function() ticks = (ticks or 0) + 1 end)"}}));
    put(at / "sleepy/addon.json", manifest("sleepy")), put(at / "sleepy/main.lua", "error('must not run')");
    put(at / "broken/addon.json", "{"), put(at / "broken/main.lua", "error('must not run')");
    put(at / "probe/addon.json", R"({"api": 1, "id": "probe", "name": "Probe"})"), put(at / "probe/sub/file.lua", "count = (count or 0) + 1\nreturn {n = count}");
    put(at / "probe/main.lua", "client.on('draw_hud', function(g) pen = g if paint then painted = paint(g) end end)\nfunction boom()\n  error('kaboom')\nend");
    put(at / "evil.eqa", zip({{"addon.json", manifest("evil")}, {"main.lua", "got = tostring(pcall(require, '..up')) .. tostring(pcall(require, 'sub\\\\back')) .. tostring(pcall(require, 'C:/abs')) .. tostring(pcall(require, 'lie'))"},
                              {"../up.lua", "return 1"}, {"sub\\back.lua", "return 1"}, {"C:/abs.lua", "return 1"}, {"lie.lua", "return 1"}}, 1000));  // 이상한 이름들, 그리고 크기를 속인 파일
    put(at / "kit/addon.json", manifest("kit", R"(,"keys":[{"id":"hot","name":"Hot","default":"h"}],
        "web":["api.example.com","other.example.com","refused.example.com"],
        "settings":[{"type":"text","id":"words","name":"Words","default":"ok","max":4},
                    {"type":"text","id":"key","name":"API key","secret":true}])"));
    put(at / "kit/main.lua", "return"), hired(at / "kit");
    put(at / "kit/pictures/dot.png", dot());
    for (const char* example : {"coords", "armor", "minimap"}) fs::copy(project / "examples/addons" / example, at / example, fs::copy_options::recursive);
    put(at / "finder/addon.json", R"json({
  "api": 1,
  "id": "finder",
  "name": {"en": "Block finder", "ko": "블록 찾기"},
  "description": {"en": "Outlines nearby chests and ores through walls.", "ko": "벽 너머의 상자와 광석에도 테두리를 그립니다."},
  "version": "1.0",
  "author": "Equilient",
  "keys": [
    {"id": "toggle", "name": {"en": "Switch the finder on or off", "ko": "블록 찾기 켜기/끄기"}, "default": "o"}
  ],
  "settings": [
    {"type": "slider", "id": "radius", "name": {"en": "Radius", "ko": "반경"}, "min": 4, "max": 32, "step": 4, "default": 16},
    {"type": "toggle", "id": "chests", "name": {"en": "Chests", "ko": "상자"}, "default": true},
    {"type": "toggle", "id": "diamond", "name": {"en": "Diamond ore", "ko": "다이아몬드 광석"}, "default": true},
    {"type": "toggle", "id": "gold", "name": {"en": "Gold ore", "ko": "금 광석"}, "default": false}
  ]
})json");
    put(at / "finder/main.lua", R"lua(local shown = true
client.on("key", function(id, down)
  if id == "toggle" and down then shown = not shown end
end)

client.on("draw_world", function(w)
  local x, y, z = player.pos()
  if not shown or not x then return end
  local ids, colors = {}, {}
  local function add(name, color)
    local id = "minecraft:" .. name
    ids[#ids + 1], colors[id] = id, color
  end
  if setting("chests") then
    add("chest", 0xff9933)
    add("trapped_chest", 0xff5533)
  end
  for ore, color in pairs({diamond = 0x48ffec, gold = 0xffdb44}) do
    if setting(ore) then
      add(ore .. "_ore", color)
      add("deepslate_" .. ore .. "_ore", color)
    end
  end
  if #ids == 0 then return end

  local r = setting("radius")
  local blocks = world.scan(x - r, y - r, z - r, x + r, y + r, z + r, ids, 512)
  w:through(true)
  for _, b in ipairs(blocks) do
    local dx, dy, dz = b.x + 0.5 - x, b.y + 0.5 - y, b.z + 0.5 - z
    if dx * dx + dy * dy + dz * dz <= r * r then
      w:box(b.x, b.y, b.z, b.x + 1, b.y + 1, b.z + 1, colors[b.id])
    end
  end
end))lua");

    addons::enable({});
    addons::load(at, {"sleepy"});
    std::set<std::string> on;
    const addons::Addon* hello = nullptr;
    for (const addons::Addon* a : addons::active()) on.insert(a->id), hello = a->id == std::string("hello") ? a : hello;
    check(on == std::set<std::string>{"armor", "coords", "evil", "finder", "hello", "kit", "minimap", "probe", "zipped"} && hello,"멀쩡하고 끄지 않은 것만 돈다 (폴더와 zip, 예제 셋)");
    if (!hello) return;
    const auto said = [&](const std::string& key, const std::string& english, const std::string& hangul) {
        for (const addons::Text& t : hello->texts) if (t.key == key) return t.words.english == english && t.words.hangul == hangul;
        return false;
    };
    check(hello->name.english == std::string("Hello") && hello->name.hangul == std::string("인사") && hello->about.hangul == std::string("인사를 합니다."), "이름과 설명은 두 언어로");
    check(said("key.addon.hello.toggle", "Show or hide", "Show or hide") && said("key.category.addon.hello", "Hello", "인사") && said("options.equilient.hello.", "Hello", "인사") &&
          said("options.equilient.hello.size", "Size", "크기") && said("options.equilient.hello.shadow.tooltip", "Draws the text with a shadow.", "Draws the text with a shadow.") &&
          said("options.equilient.hello.corner.2", "Top right", "오른쪽 위"), "키와 설정의 글. 한쪽만 적으면 둘 다 그것");

    Bench w;
    Options& o = w.options;
    const std::string file = (kRoot / "options.txt").string();
    const auto saved = [&](const Options& which) { return which.save(file), slurp(file); };
    const std::string before = saved(o);
    check(o.get("key_key.addon.hello.toggle") == "key.keyboard.h" && o.get("key_key.addon.hello.free") == "key.keyboard.unknown" && o.get("key_key.addon.coords.toggle") == "key.keyboard.f6", "키와 처음 값: " + o.get("key_key.addon.hello.free"));
    check(o.extra("hello.shadow") == 1 && o.extra("hello.size") == 2 && o.extra("hello.corner") == 1 && o.extra("coords.corner") == 1 && before.find("equilient.hello") == before.npos, "설정의 처음 값. 바꾸지 않은 것은 적지 않는다");
    o.extras["hello.size"] = 3, o.extras["hello.corner"] = 2, o.extras["hello.shadow"] = 0;
    Options again;
    const std::string changed = saved(o);
    check(changed.find("equilient.hello.size:3") != changed.npos && changed.find("equilient.hello.corner:2") != changed.npos && changed.find("equilient.hello.shadow:false") != changed.npos && again.load(file) && again.extra("hello.size") == 3 &&
          again.extra("hello.corner") == 2 && again.extra("hello.shadow") == 0, "바꾼 설정이 equilient.<애드온>.<설정> 으로 남는다");
    again.set("equilient.hello.size", "9"), again.set("equilient.hello.corner", "0");
    check(again.extra("hello.size") == 2 && again.extra("hello.corner") == 1, "이상한 값이면 처음 값");
    o.extras["hello.size"] = 2, o.extras["hello.corner"] = 1, o.extras["hello.shadow"] = 1;

    check(!fs::exists(home / "addons-data"), "켜기만 해서는 아무것도 만들지 않는다");
    w.feed.hud.guests = addons::chat(w.place);
    check(ask(w.script("evil"), "return got") == "falsefalsefalsefalse", "zip 안의 이상한 이름과 크기를 속인 파일은 읽히지 않는다: " + ask(w.script("evil"), "return got"));
    check(w.feed.hud.guests.size() == 9 && w.script("hello").used > 0 && ask(w.script("hello"), "return loaded .. count") == "21" && ask(w.script("zipped"), "return value") == "42", "첫 장면에서 Lua 가 돈다. zip 안의 require 도");

    {  // 접속 하나
        addons::Link link(w.bridge());
        lua::Script& s = w.script("hello");
        check(ask(s, "return tostring(player.pos()) .. tostring(player.name()) .. tostring(server.ping()) .. tostring(world.weather()) .. tostring(net.send('hello:pong', 'x'))") == "nilnilnilnilfalse", "월드 밖에서는 nil");
        link.event(addons::Join);
        check(ask(s, "return seen.join") == "1" && w.body(0) == std::string("\x12minecraft:register", 19) + "hello:ping", "join, 듣는 채널을 minecraft:register 로 알린다");
        if (only >= 0) return trap(w, kTraps[std::size_t(only) % std::size(kTraps)]);
        link.tick();
        check(ask(s, "return table.concat(failed, '; ')") == "", "틱: 모든 함수를 한 번씩: " + ask(s, "return table.concat(failed, '; ')"));
        const std::pair<const char*, const char*> kSeen[] = {
            {"seen.name", "Tester"}, {"seen.pos", "10.5 64.0 -3.5"}, {"seen.rotation", "-90.0 12.0"}, {"seen.velocity", "0.0 0.0 0.5"}, {"seen.health", "20.0 20.0 0.0"}, {"seen.food", "2"}, {"seen.xp", "2"},
            {"seen.armor", "0"}, {"seen.air", "300 300"}, {"seen.gamemode", "creative"}, {"seen.moves", "falsefalsetrue"}, {"seen.selected", "1"}, {"seen.item", "minecraft:diamond_sword 1 5 1561 Diamond Sword"},
            {"seen.same", "minecraft:diamond_sword"}, {"seen.empty", "nilnilfalsefalse"}, {"seen.head", "minecraft:iron_helmet"}, {"seen.effects", "0"}, {"seen.target", "block minecraft:air 1 2 3"}, {"seen.weather", "clear"},
            {"seen.dim", "nil"}, {"seen.biome", "nil"}, {"seen.address", "example.org"}, {"seen.latency", "42"}, {"seen.players", "1 Tester 42"}, {"seen.sent", "true"}, {"seen.vanilla", "false"}, {"seen.down", "false"},
            {"seen.nokey", "false"}, {"seen.camera", "1"}, {"seen.settings", "true 2 1"}, {"seen.nosetting", "false"}, {"seen.screen", "false"}, {"seen.time", "integer"}, {"seen.date", "true"}, {"seen.fps", "integer"},
            {"seen.language", "en_us"}, {"seen.app", "0.1.0"}, {"seen.minecraft", MC_NAME}, {"seen.copy", "false"}, {"seen.escape", "false"}, {"seen.ticks", "1"}};
        for (const auto& [what, want] : kSeen) check(ask(s, std::string("return ") + what) == want, std::string(what) + " = " + ask(s, std::string("return ") + what));
        check(w.camera == 1 && w.body(1) == std::string("\x0ahello:pong", 11) + "data" && w.sent.size() == 2, "시점을 바꾸고 추가 신호를 보낸다. 바닐라의 채널로는 못 보낸다");
        const auto played = w.audio.takeStarts();
        check(played.size() == 2 && played[0].id == "minecraft:block.note_block.pling" && played[1].id == "equilient:addon/hello/1/sounds/ding.ogg", "소리: 게임의 것과 꾸러미의 것");
        w.hit.type = HitResult::Entity, w.hit.entity = 2;
        w.game.entities.add(2, w.game.registries.id("minecraft:entity_type", "cat"));
        check(ask(s, "local t = player.target() return t.type .. ' ' .. t.id .. ' ' .. t.name .. tostring(t.x)") == "entity minecraft:cat Catnil", "겨눈 엔티티는 종류와 이름만");
        w.hit.type = HitResult::Miss;
        check(ask(s, "return tostring(player.target())") == "nil", "겨눈 것이 없으면 nil");

        check(w.frame() && !w.frame(), "틱이 지나면 HUD 를 한 번 다시 그리게 한다");
        check(w.line(0) == U"hello" && ask(s, "return tostring(seen.chat)") == "nil", "chat.show 는 채팅에 보이고, 자기 말은 chat 으로 오지 않는다");
        w.feed.hud.addChat(Component::literal("from the server"), {}, 0, Hud::ChatSource::Server);
        check(w.line(0) == U"from the server" && ask(s, "return seen.chat") == "from the server", "서버가 보낸 말은 chat 으로 온다");

        w.draw();
        check(ask(s, "return table.concat(failed, '; ')") == "", "hud: g 의 모든 함수를 한 번씩: " + ask(s, "return table.concat(failed, '; ')"));
        check(ask(s, "return seen.size .. ' ' .. tostring(seen.width > 0 and seen.width == seen.text) .. tostring(seen.outside) .. tostring(seen.popped) .. seen.huds") == "640x360 truefalsefalse1", "hud: 크기, 글의 너비, 꾸러미 밖의 그림과 짝 없는 pop 은 오류");
        check(w.textures == std::vector<std::string>{"equilient:addon/hello/1/textures/dot.png"} && !w.g.elements().empty(), "꾸러미의 그림은 한 번 올린다");
        bool balanced = false, unclipped = false;
        try { w.g.pop(); } catch (const std::logic_error&) { balanced = true; }
        try { w.g.disableScissor(); } catch (const std::logic_error&) { unclipped = true; }
        check(balanced && unclipped, "닫지 않은 push 와 clip 은 되돌린다");
        const std::size_t drawn = w.g.elements().size();
        w.draw(), w.draw();
        check(ask(s, "return seen.huds") == "1" && w.g.elements().size() == drawn * 3 && w.textures.size() == 1, "틱이 지나기 전에는 Lua 를 다시 부르지 않고 같은 것을 그린다");
        check(ask(s, "return tostring(pcall(pen.fill, pen, 0, 0, 1, 1, 0)) .. tostring(pcall(pen.size, {})) .. tostring(pcall(pen.size)) .. tostring(getmetatable(pen)) .. type(pen)") == "falsefalsefalsefalseuserdata",
              "g 는 hud 를 다루는 동안에만 되고 속을 볼 수 없다");
        link.tick();
        check(w.frame(), "다음 틱");
        ask(s, "smooth = true");
        w.draw();
        w.in.until = 1000;
        w.draw();
        check(ask(s, "return seen.huds") == "3" && w.in.until == 0 && !w.frame(), "g:smooth 뒤에는 프레임마다 다시 그린다");
        ask(s, "smooth, failing = false, true");
        const std::size_t told = w.view("hello").on.shows.size();
        link.tick(), w.frame();
        const std::size_t whole = w.g.elements().size();
        w.view("hello").draw(w.g, w.in);
        balanced = unclipped = false;
        try { w.g.pop(); } catch (const std::logic_error&) { balanced = true; }
        try { w.g.disableScissor(); } catch (const std::logic_error&) { unclipped = true; }
        check(w.g.elements().size() == whole && balanced && unclipped && w.view("hello").on.shows.size() == told + 1 && !s.off, "hud 가 틀리면 그리다 만 것을 버리고 알린다");
        ask(s, "failing = false");
        w.draw();
        check(w.script("coords").errors == 0 && w.script("armor").errors == 0 && w.script("zipped").errors == 0 && s.errors == 1 && ask(w.script("coords"), "return 1") == "1", "예제 둘이 오류 없이 그린다");

        const int h = KeyBinds::parse("key.keyboard.h");
        const auto keys = [&] { for (const auto& guest : w.feed.hud.guests) guest->keys(o, w.feed.hud); };
        o.keys.click(h), o.keys.set(h, true), keys();
        check(ask(s, "return seen.key .. tostring(key.down('toggle')) .. tostring(seen.copied)") == "toggle+truetrue" && w.copied == std::vector<std::string>{"copied text"}, "키를 누름. 이때만 client.copy 가 된다");
        keys(), o.keys.set(h, false), keys();
        o.keys.click(h), keys();
        check(ask(s, "return seen.key") == "toggle+toggle-toggle+toggle-", "뗌, 그리고 한 틱 안에 눌렀다 뗀 것");
        check(ask(w.script("coords"), "return tostring(save.get().shown)") == "nil", "남의 키에는 답하지 않는다");

        link.payload(Writer().utf("hello:ping").raw("abc", 3).data);
        link.payload(Writer().utf("hello:other").raw("zzz", 3).data);
        link.event(addons::Dimension);
        check(ask(s, "return seen.ping .. seen.dimension") == "abcstring", "서버의 추가 신호와 차원 바뀜");

        // 다시 읽기 (F3+T): 월드 안에서
        put(at / "hello/main.lua", std::string(kHello) + "\nmarker = 2\n");
        const std::size_t sentBefore = w.sent.size();
        addons::reload();
        check(ask(s, "return tostring(marker)") == "nil", "다음 장면까지는 옛것이 돈다");
        w.feed.hud.guests = addons::chat(w.place);
        lua::Script& next = w.script("hello");
        check(ask(next, "return tostring(marker) .. tostring(seen.ticks) .. tostring(seen.join)") == "2nilnil" && w.view("hello").on.generation == 2, "다시 읽으면 새 상태");
        link.tick(), w.frame(), w.draw();
        check(ask(next, "return seen.join .. ' ' .. seen.ticks .. ' ' .. seen.huds") == "1 1 1" && w.sent.size() > sentBefore && w.body(sentBefore).find("hello:ping") != std::string::npos, "월드 안이었으면 join 과 채널을 다시 알린다");
        const auto replayed = w.audio.takeStarts();
        check(w.textures.back() == "equilient:addon/hello/2/textures/dot.png" && !replayed.empty() && replayed.back().id == "equilient:addon/hello/2/sounds/ding.ogg", "그림과 소리도 다시 읽는다");

        sandbox(w, link);
        hostile(w, link);

        link.event(addons::Leave);
        check(ask(next, "return tostring(seen.leave) .. tostring(net.send('hello:pong', 'x')) .. tostring(player.pos())") == "truefalsenil", "leave. 그 뒤에는 보내지 못한다");
    }
    const lua::Running& left = w.view("hello").on;
    w.feed.hud.guests.clear();
    check(left.views.empty() && left.script && !left.joined, "장면이 사라져도 Lua 상태는 남는다");
}


static void terrain(Bench& w) {
    auto& game = w.game;
    Writer dim, biome, login;
    dim.utf("dimension_type").varint(1).utf("overworld").boolean(true).u8(Nbt::Compound)
        .u8(Nbt::Int).u16(5).raw("min_y",5).i32(-16).u8(Nbt::Int).u16(6).raw("height",6).i32(128)
        .u8(Nbt::Byte).u16(12).raw("has_skylight",12).u8(1).u8(0);
    biome.utf("worldgen/biome").varint(1).utf("plains").boolean(true).u8(Nbt::Compound)
        .u8(Nbt::Compound).u16(7).raw("effects",7).u8(Nbt::Int).u16(11).raw("water_color",11).i32(0x2579ab)
        .u8(Nbt::Int).u16(11).raw("grass_color",11).i32(0x45ca68).u8(0).u8(0);
    game.registries.readRegistryData(Reader(dim.data)), game.registries.readRegistryData(Reader(biome.data));
    login.i32(1).boolean(false).varint(0).varint(1).varint(8).varint(8).u8(0).u8(0).u8(0).varint(0).utf("overworld").i64(0);
    game.world.handle(packets::play_in::LOGIN, Reader(login.data));
    const auto id = [&](const char* block) { return game.blocks.defaultState(std::string("minecraft:") + block); };
    Writer body;
    for (int i = 0; i < 8; i++) body.u16(i < 5 ? 4096 : 0).u16(0).u8(0).varint(i < 5 ? id("stone") : 0).u8(0).varint(0);
    for (int x = -4; x < 4; x++) for (int z = -4; z < 4; z++) {
        Writer chunk;
        chunk.i32(x).i32(z).varint(1).varint(1).varint(32);
        for (int i = 0; i < 32; i++) chunk.i64(0x5050505050505050LL);
        chunk.varint(int(body.data.size())).raw(body.data.data(), body.data.size());
        for (int i = 0; i < 7; i++) chunk.varint(0);
        game.world.handle(packets::play_in::LEVEL_CHUNK_WITH_LIGHT, Reader(chunk.data));
    }
    for (int i = 0; i < 12; i++) game.world.update();
    game.world.setBlock({-1, 64, -1}, id("oak_log"));
    game.world.setBlock({0, 64, 0}, id("water"));
    game.world.setBlock({1, 64, 0}, id("grass_block"));
    game.world.setBlock({10, 65, -4}, id("chest"));
    game.world.setBlock({11, 59, -4}, id("diamond_ore"));
    game.world.setBlock({-1, -1, 0}, id("diamond_ore"));
    game.world.setBlock({0, 0, 0}, id("diamond_ore"));
    game.world.setBlock({2, 66, 2}, id("torch"));
    game.world.update();
    auto& cat = game.entities.add(7, game.registries.id("minecraft:entity_type", "cat"));
    cat.old = {11, 63, -5}, cat.pos = {13, 65, -3}, cat.yRot = 80, cat.xRot = 10;
    cat.data[entityField("Entity.DATA_SHARED_FLAGS_ID")] = 34;
    cat.data[entityField("LivingEntity.DATA_HEALTH_ID")] = 7.5f;
    cat.equipment["mainhand"] = newItemStack("minecraft:apple", 2);
    cat.equipment["head"] = newItemStack("minecraft:iron_helmet");
    cat.equipment["offhand"] = newItemStack("minecraft:shield");
    game.entities.add(8, game.registries.id("minecraft:entity_type", "item"));
    check(game.world.loadedChunks() == 64 && game.world.heightAt(World::Surface, -1, -1) == 65, "작은 세계: 청크 64개, 높이표와 바뀐 블록");
}

static void timing(lua::Script& s, const char* label, const char* code, const char* expected) {
    const auto start = lua::Clock::now();
    const auto answer = ask(s, code);
    const auto ms = std::chrono::duration<double, std::milli>(lua::Clock::now() - start).count();
    std::printf("timing %s %.3f ms\n", label, ms);
    check(answer == expected && !s.off && ms < lua::kCallMs, std::string(label) + " 한 번의 부름 안에 끝남: " + answer);
}

static void queries(Bench& w) {
    auto& s = w.script("kit");
    check(ask(s, R"lua(
        local y, id = world.top(-0.5, -1)
        return world.block(-0.5, 64.9, -1) == "minecraft:oak_log" and world.state(-1,64,-1).axis == "y"
          and y == 64 and id == "minecraft:oak_log" and world.block(0,-16,0) == "minecraft:stone"
          and next(world.state(0,0,1)) == nil and world.block(0,111,0) == "minecraft:air"
          and world.state(10,65,-4).waterlogged == "false" and world.top(0,0) == 64
    )lua") == "true", "block, state, top: 음수 좌표, 공기, 여러 속성, 높이표");
    check(ask(s, R"lua(
        local grass = world.color(1,64,0)
        return world.biome() == "minecraft:plains" and world.biome(0,0,0) == world.biome()
          and world.color(0,64,0) == 0x2579ab and world.color(0,100,0) == nil
          and grass > 0 and grass < 0xffffff and (grass >> 8 & 255) > (grass & 255)
          and world.color(0,63,0) ~= world.color(-1,64,-1)
    )lua") == "true", "biome, color: 바이옴의 물과 잔디, 서로 다른 윗면");
    const auto& world = w.game.world;
    check(ask(s, "local a,b=world.light(2,66,2) return a..','..b") == std::to_string(world.blockLight(2,66,2)) + "," + std::to_string(world.skyLight(2,66,2)), "light: 블록 빛과 하늘빛");
    check(ask(s, R"lua(
        for _, f in ipairs{world.block, world.state, world.light, world.biome, world.color} do
          assert(f(64,64,0) == nil and f(0,112,0) == nil and f(0,-17,0) == nil)
          for _, x in ipairs{0/0, 1/0, -1/0, 2^50, -1e200} do
            assert(not pcall(f,x,10,1) and not pcall(f,1,x,10) and not pcall(f,1,10,x))
          end
        end
        return world.top(64,0)==nil and not pcall(world.top,0/0,1) and not pcall(world.top,1,1e100)
          and not pcall(world.entity,2^48) and not pcall(world.entity,0/0)
    )lua") == "true", "없는 청크, 높이 밖, NaN과 너무 큰 좌표");
    check(ask(s, R"lua(
        ores = {"minecraft:diamond_ore","minecraft:unknown"}
        local a = world.scan(0,0,0,-1,-1,0,ores)
        return #a==2 and a[1].x==-1 and a[1].y==-1 and a[1].z==0 and a[1].id==ores[1]
           and a[2].x==0 and #world.scan(-1,-1,0,0,0,0,ores,1)==1
           and #world.scan(64,0,0,80,15,15,{"minecraft:air"})==0
           and #world.scan(0,0,0,15,15,31,{"minecraft:stone"})==4096
           and #world.scan(0,80,0,15,95,15,{"minecraft:air"},3)==3
    )lua") == "true", "scan: 경계를 넘는 양 끝, 뒤집은 범위, 팔레트, 공기, 결과 상한");
    check(ask(s, R"lua(
        local function bad(...) return not pcall(world.scan,0,0,0,...) end
        local t = {} for i=1,65 do t[i]=ores[1] end
        return bad(128,0,0,ores) and bad(0,-128,0,ores) and bad(0,0,128,ores)
          and bad(0/0,0,0,ores) and bad(0,1e30,0,ores) and bad(1,1,1,t)
          and bad(1,1,1,{}) and bad(1,1,1,{false}) and bad(1,1,1,ores,0)
          and bad(1,1,1,ores,4097) and bad(1,1,1,ores,2^45)
    )lua") == "true", "scan: 세 변 128칸, 64종, 4096개 한도");
    check(ask(s, R"lua(
        local list, cat = world.entities(), world.entity(7)
        return #list==2 and list[1].number==7 and list[1].mainhand==nil and list[2].health==nil
          and cat.id=="minecraft:cat" and cat.name=="Cat" and cat.invisible and cat.sneaking and cat.health==7.5
          and cat.x==13 and cat.y==65 and cat.z==-3 and cat.yaw==80 and cat.pitch==10
          and cat.head.id=="minecraft:iron_helmet" and cat.mainhand.count==2 and cat.offhand.id=="minecraft:shield"
          and not cat.chest and not world.entity(1) and not world.entity(-1)
    )lua") == "true", "entities, entity: 자신은 빼고, 이름, 위치, 상태와 양손, 갑옷");
    timing(s, "world.block x 100000", "local n=0 for i=1,100000 do if world.block(i%128-64,63,(i//128)%128-64)=='minecraft:stone' then n=n+1 end end return n", "100000");
    timing(s, "world.scan 128^3 x 50", "local n=0 for i=1,50 do n=n+#world.scan(-64,-16,-64,63,111,63,ores) end return n", "150");
    for (int i=0; i<300; i++) w.game.world.setBlock({32+(i&15),32+(i>>8),32+((i>>4)&15)},i+1);
    w.game.world.setBlock({47,40,47},w.game.blocks.defaultState("minecraft:diamond_ore"));
    check(world.section({2,2,2})->blocks.states().empty() &&
          ask(s,"return #world.scan(32,32,32,47,47,47,ores)")=="1", "팔레트가 없는 직접 저장 구역도 검색");
}

static void drawings(Bench& w, addons::Link& link) {
    auto& v = w.view("kit");
    auto& s = *v.on.script;
    check(ask(s, R"lua(
        client.on("draw_world",function(w)
          pen=w
          visits=(visits or 0)+1
          if animate then w:smooth() end
          local cat = world.entity(7)
          local x, y, z = player.pos()
          w:line(cat.x,cat.y,cat.z,x,y,z,0x102030,2)
          w:through(true)
          w:box(5,2,7,1,1,1,0x00ff00,0x40102030)
          w:text("hello",1,2,3,0x8000ff00,2)
          assert(not pcall(w.line,w,0/0,1,1,1,1,1,1))
          assert(not pcall(w.box,w,1,1,1,1,1,1e30,0))
          assert(not pcall(w.text,w,"hi",1,1,1,1,1/0))
        end)
        client.on("draw_world",function(w) w:line(0,0,0,1,1,1) end)
        return true
    )lua") == "true", "world 사건 등록");
    const auto& marks = v.sketch(0.5f);
    check(marks.size()==4 && marks[0].a[0]==12 && marks[0].b[2]==-3.75 && marks[0].size==2 && !marks[0].top && marks[1].top && marks[1].a[0]==1 && marks[1].b[0]==5 &&
          marks[1].fill==0x40102030 && marks[1].color==0xff00ff00 && marks[2].top && marks[2].text.size()==1 && marks[2].text.front().text==U"hello" && marks[2].size==2 && !marks[3].top, "도형과 글, 카메라 보간, through는 다음 함수에 남지 않음");
    v.sketch(0.9f);
    check(ask(s, "animate=true return visits==1 and not pcall(pen.smooth,pen) and getmetatable(pen)==false and world.entity(7).x==13")=="true", "한 틱은 그대로. world 밖에선 그리지 못함");
    link.tick(), v.sketch(0.25f), v.sketch(0.75f);
    check(ask(s, "return visits")=="3" && marks.size()==4 && marks[0].a[0]==12.5, "w:smooth를 부르면 프레임마다 보간");
    ask(s,R"lua(
        client.on("draw_world",function(w)
          local a = ("x"):rep(1024)
          for i=1,7 do w:text(a,1,2,3) end
          fullText = not pcall(w.text,w,a,1,2,3)
          for i=12,1024 do w:line(0,0,0,1,1,1) end
          fullWorld = not pcall(w.line,w,0,0,0,1,1,1)
        end)
    )lua");
    check(v.sketch(1).size()==1024 && ask(s,"return fullText and fullWorld")=="true", "세계에 그리는 글자 수와 도형 수는 모든 함수가 나눠 쓴다");
    check(ask(s, R"lua(
        p=client.picture(256,256)
        assert(p:get(0,0)==0)
        p:fill(5,7,10,11,0x112233)
        p:set(5,7,0x80402010)
        return p:get(5,7)==0x80402010 and p:get(14,17)==0xff112233 and p:get(14,18)==0
          and not pcall(p.get,{},0,0) and not pcall(p.set,p,-1,0,1) and not pcall(p.get,p,256,0)
          and not pcall(p.fill,p,250,0,7,2,0) and not pcall(p.set,p,0/0,1,0)
          and not pcall(client.picture,0,1) and not pcall(client.picture,513,512) and not pcall(client.picture,1,2^50)
    )lua")=="true" && s.used >= 256*256*4, "picture: 0부터, 투명과 불투명, 범위, 메모리 한도에 포함");
    {
    auto& other=w.view("hello");
    auto& script=*other.on.script;
    check(ask(script, R"lua(
        p=client.picture(4,4)
        client.on("draw_world",function(w)
          if pictured then return end
          pictured = true
          w:through(true) w:image("textures/dot.png",1,2,3,"north",4,2.5)
          w:through(false) w:image(p,5,6,7,nil,1,1,0,0.5,1,0.25) w:image("minecraft:textures/item/apple.png",0,0,0,"up",256,0.01)
          fine = not pcall(w.image,w,"textures/dot.png",1,2,3,"left",1,1) and not pcall(w.image,w,"textures/none.png",1,2,3,"up",1,1)
            and not pcall(w.image,w,"textures/dot.png",1,2,3,"up",0,1) and not pcall(w.image,w,"textures/dot.png",1,2,3,"up",1,257)
            and not pcall(w.image,w,"textures/dot.png",1,2,3,"up",1) and not pcall(w.image,w,"textures/dot.png",0/0,2,3,"up",1,1)
        end)
        return true
    )lua")=="true", "그림을 그릴 world");
    {
        other.on.ticks++;
        const auto& all = other.sketch(1);
        std::vector<const lua::Mark*> shown;
        for (const auto& m : all) if (m.kind == lua::Mark::Image) shown.push_back(&m);
        check(shown.size()==3 && ask(script,"return fine")=="true" && shown[0]->facing==2 && shown[0]->size==4 && shown[0]->height==2.5f && shown[0]->top && shown[0]->a[1]==2 && shown[0]->uv[0]==0 && shown[0]->uv[3]==1 &&
              shown[1]->facing==-1 && !shown[1]->top && shown[1]->uv[1]==0.5f && shown[1]->uv[3]==0.25f && shown[1]->image.find("/picture/")!=std::string::npos &&
              shown[2]->facing==1 && shown[2]->image=="minecraft:textures/item/apple.png", "w:image: 꾸러미, client.picture, 게임의 그림과 방향, 크기, 조각");
    }
    check(ask(script, "local a,b=client.now(),client.now() return math.type(a)=='float' and a>1.7e9 and b>=a and b-a<1 and window.focused()")=="true", "client.now 와 창이 없을 때의 window.focused");
    }
    timing(s, "picture:set 256x256", "for y=0,255 do for x=0,255 do p:set(x,y,0x300000+x+y*256) end end return p:get(255,255)==0xff30ffff", "true");
    check(ask(s, R"lua(
        for i=2,8 do client.picture(512,512) end
        client.on("draw_hud", function(g) g:smooth() g:image(p,0,0,128,128,0,0,0.5,0.5) g:image(p,0,0,16,16) end)
        return not pcall(client.picture,1,1)
    )lua")=="true", "picture: 512 x 512, 여덟 개까지");
    const auto before = w.textures.size();
    v.frame(2,true), v.draw(w.g,w.in);
    ask(s,"p:set(0,0,0x04010203)"), v.draw(w.g,w.in);
    check(w.textures.size()==before+1 && s.pictures.front()->dirty, "한 틱에 두 번 올리지 않는다");
    link.tick(), v.frame(2,true), v.draw(w.g,w.in);
    ask(s,"p:set(0,0,0x04010203)"), link.tick(), v.frame(2,true), v.draw(w.g,w.in);
    check(w.textures.size()==before+2 && !s.pictures.front()->dirty && w.textures.back()==w.textures[before], "바뀐 그림만 같은 이름으로 한 번");
}

static void controls(Bench& w, addons::Link& link) {
    auto& v = w.view("kit");
    auto& s = *v.on.script;
    auto& keys = w.options.keys;
    auto& ui = w.host;
    Screen* now = nullptr;
    ui.now = [&] { return now; };
    PlayerControl control(w.game, "data");
    ui.turn = [&](double dx, double dy) { control.turn(dx, dy); };
    check(ask(s, "local ok=player.look(45,-25) local y,p=player.rotation() return ok and math.abs(y-45)<0.001 and math.abs(p+25)<0.001")=="true", "player.look: 마우스와 같은 회전");
    check(ask(s, R"lua(
        return not pcall(player.look,1e308,0) and not pcall(player.look,0/0,0) and not pcall(player.look,0,91)
          and not pcall(input.hold,"drop",true) and not pcall(input.press,"chat")
          and not pcall(player.select,0) and not pcall(player.select,10)
          and screen.title()==nil and screen.slots()==nil and not screen.click(1)
    )lua")=="true", "잘못된 회전, 동작과 칸, 화면이 없을 때");
    const int forward = keys.find("key.forward");
    keys.set(keys[forward].key,true);
    check(ask(s,"input.hold('forward',true) return input.hold('forward',false)")=="true" && keys.isDown(forward), "애드온이 떼도 손으로 누른 키는 남는다");
    keys.set(keys[forward].key,false);
    ask(s,"input.hold('forward',true)");
    ask(w.script("zipped"),"input.hold('forward',true)");
    ask(s,"input.hold('forward',false)");
    check(keys.isDown(forward), "같은 키를 누른 다른 애드온은 그대로");
    ask(w.script("zipped"),"input.hold('forward',false)");
    check(!keys.isDown(forward), "마지막 애드온도 뗐다");
    link.tick();
    check(ask(s, R"lua(
        for _,k in ipairs{"forward","back","left","right","jump","sneak","sprint","attack","use"} do assert(input.hold(k,true)) end
        return true
    )lua")=="true" && keys.isDown(forward) && keys.isDown(keys.find("key.use")) && keys.consumeClick(keys.find("key.attack")), "hold: 움직임과 공격, 사용");
    for (const char* k : {"forward","back","left","right","jump","sneak","sprint","attack","use"})
        ask(s, std::string("input.hold('")+k+"',false)");
    keys.releaseAll(), link.tick();
    check(ask(s, R"lua(
        for _,k in ipairs{"jump","attack","use","drop","swap","pick","inventory",1,"9"} do assert(input.press(k)) end
        return player.select(4)
    )lua")=="true" && keys.isDown(keys.find("key.jump")), "press, select: 동작을 한 번씩 누름");
    bool once = true;
    for (const auto* key : {"attack","use","drop","swapOffhand","pickItem","inventory","hotbar.1","hotbar.4","hotbar.9"}) {
        const int slot = keys.find(std::string("key.") + key);
        once &= keys.consumeClick(slot) && !keys.consumeClick(slot);
    }
    v.keys(w.options,w.feed.hud);
    check(once && !keys.isDown(keys.find("key.jump")), "클릭과 이동이 한 번씩만 들어갔다");
    link.tick();
    check(ask(s,"local n=0 for i=1,1000 do if input.press('use') then n=n+1 end end return n")=="16", "입력 한도");
    keys.releaseAll(), link.tick();

    std::vector<std::pair<int, Bytes>> sent;
    ui.send = [&](int id, const Writer& b) { sent.emplace_back(id,b.data); };
    ui.millis = [] { return 1234; };
    ChatSession chat(ui);
    chat.timestamp = [] { return 456; }, chat.salt = [] { return 789; };
    ui.say = [&](std::string_view text) { return chat.submitTyped(text); };
    for (const std::string& text : std::vector<std::string>{"  hello    world  ", "/help me", std::string(254,'a') + "한글끝", "test\n§two"}) {
        ChatScreen typed(ui,chat,w.feed.hud);
        typed.layout(640,360), typed.insertText(text,false);
        sent.clear(), typed.key({40,13});
        const auto manual = std::exchange(sent,{});
        const auto history = chat.history;
        const bool queued = s.call([&](lua_State* l) {
            lua_getglobal(l,"chat"), lua_getfield(l,-1,"send"), lua_pushlstring(l,text.data(),text.size()), lua_call(l,1,1);
            if (!lua_toboolean(l,-1)) luaL_error(l,"chat");
        });
        link.tick();
        check(queued && manual.size()==1 && sent==manual && history==chat.history, text.front()=='/' ? "채팅창과 같은 명령 패킷" : "채팅창과 같은 글자 제한, 정리와 패킷");
    }
    sent.clear();
    w.game.chatAllowed=false;
    ask(s,"chat.send('hidden')"), link.tick();
    w.game.chatAllowed=true, w.options.chatVisibility=2;
    ask(s,"chat.send('/hidden')"), link.tick();
    w.options.chatVisibility=0;
    check(sent.empty(), "채팅과 명령의 계정 및 화면 설정");
    std::string signedText;
    chat.sender = [&](std::string_view t, bool command) { signedText += command ? "/" : ""; signedText += t; };
    ask(s,"chat.send('one  two') chat.send('/say hi')"), link.tick();
    check(signedText=="one two/say hi" && sent.empty(), "서명하는 쪽이 있으면 채팅과 명령을 그쪽으로 보냄");
    v.on.saidAt={};
    check(ask(s,"local n=0 for i=1,100 do if chat.send('hi') then n=n+1 end end return n")=="20", "채팅 전송 한도");
    link.tick();

    const int h = KeyBinds::parse("key.keyboard.h");
    ask(s,"events='' client.on('key', function(k,down) events=events..k..tostring(key.down(k)) end) input.hold('forward',true)");
    auto& inv = w.play.inventory;
    Writer open;
    open.varint(1).varint(w.game.registries.id("minecraft:menu","generic_9x3")).u8(Nbt::String).u16(5).raw("Crate",5);
    inv.handle({packets::play_in::OPEN_SCREEN,open.data});
    inv.slot(0)=newItemStack("minecraft:stone",16);
    auto chest = containerScreen(ui);
    chest->layout(400,300);
    now = chest.get();
    link.tick();
    check(!keys.isDown(forward) && v.on.holds.empty() && ask(s,"return screen.is_open() and not input.hold('forward',true) and not player.select(1)")=="true", "화면을 열면 키를 뗀다");
    v.spare(h,true), v.spare(h,false);
    check(ask(s, R"lua(
        local a=screen.slots()
        return events=="hottruehotfalse" and screen.title()=="Crate" and #a==63 and a[1].id=="minecraft:stone" and a[1].count==16 and a[2]==false
    )lua")=="true", "상자 안에서도 key와 key.down. 제목, 칸과 빈칸");
    sent.clear();
    check(ask(s,"return screen.click(1,'right',false)")=="true" && inv.carried().count==8 && inv.slot(0).count==8 &&
          sent.size()==1 && sent[0].first==packets::play_out::CONTAINER_CLICK, "마우스 오른쪽으로 집으면 반과 클릭 패킷");
    check(ask(s,"return screen.click(1,1) and screen.click(1,'left',true) and not screen.click(99) and not pcall(screen.click,0) and not pcall(screen.click,0/0)")=="true" &&
          inv.carried().empty() && inv.slot(0).empty(), "마우스 왼쪽으로 놓기와 Shift 클릭");
    v.spare(0,false);
    ChatScreen privateChat(ui,chat,w.feed.hud,"private");
    privateChat.layout(640,360), now=&privateChat;
    keys.set(h,true), keys.click(h), v.spare(h,true), v.keys(w.options,w.feed.hud), link.tick();
    sent.clear();
    check(ask(s,"return not player.swap(10,1)")=="true" && sent.empty(), "상자가 열려 있으면 채팅창 뒤에서도 가방의 칸을 바꾸지 않는다");
    check(ask(s,"return not key.down('hot') and events=='hottruehotfalse' and screen.title():lower()=='chat screen' and not screen.slots() and not screen.click(1)")=="true", "채팅 입력과 칸은 보이지 않는다");
    now=nullptr, keys.releaseAll(), link.tick();
    ask(s,"events=''");
    keys.set(h,true), keys.click(h), keys.set(h,false), v.keys(w.options,w.feed.hud);  // 한 틱 안에 눌렀다 뗌
    keys.set(h,true), keys.click(h), v.keys(w.options,w.feed.hud), keys.click(h), v.keys(w.options,w.feed.hud), keys.set(h,false), v.keys(w.options,w.feed.hud);
    check(ask(s,"return events")=="hottruehotfalse" "hottrue" "hottruehottrue" "hotfalse", "key 사건 안의 key.down: 톡 누름은 사건과 같고, 누르고 있는 동안의 되풀이에서는 눌린 채다");
    {  // 채팅을 빨리 치고 엔터를 누르면 마지막 글자가 아직 눌려 있다 (이슈 22)
        std::vector<char> board(512);
        const auto opens=[&]{ keys.releaseAll(), v.spare(0,false); };
        const auto closes=[&]{ keys.setAll(reinterpret_cast<const bool*>(board.data()),512), v.keys(w.options,w.feed.hud); };
        ask(s,"events=''");
        opens(), keys.inScreen(h), board[std::size_t(h)]=1, closes();
        check(ask(s,"return events=='' and not key.down('hot')")=="true", "채팅에서 치던 글자는 채팅이 닫혀도 애드온의 키가 아니다");
        keys.set(h,true), keys.click(h), v.keys(w.options,w.feed.hud);
        check(ask(s,"return events=='' and not key.down('hot')")=="true", "누르고 있어 되풀이해서 오는 것도");
        board[std::size_t(h)]=0, keys.set(h,false), v.keys(w.options,w.feed.hud);
        check(ask(s,"return events")=="", "그 글자를 떼는 것도 알리지 않는다");
        board[std::size_t(h)]=1, keys.set(h,true), keys.click(h), v.keys(w.options,w.feed.hud);
        check(ask(s,"return events")=="hottrue" && ask(s,"return key.down('hot')")=="true", "다시 누르면 평소대로");
        opens(), closes();
        check(ask(s,"return key.down('hot')")=="true", "누르고 있는 동안 화면이 떴다 닫히면 이어서 누른 것이다");
        opens(), keys.inScreen(h), keys.inScreen(h), closes();
        check(ask(s,"return key.down('hot')")=="false", "누르던 키를 화면에서 떼었다가 다시 친 것은 아니다");
        board[std::size_t(h)]=0, keys.set(h,false), v.keys(w.options,w.feed.hud), ask(s,"events=''");
        opens(), v.spare(h,true), keys.inScreen(h,true), board[std::size_t(h)]=1, closes();  // 상자에서 누른 것은 애드온이 이미 들었다
        check(ask(s,"return key.down('hot')")=="true", "상자에서 누른 채 닫으면 뗄 때까지 눌린 채다");
        board[std::size_t(h)]=0, keys.set(h,false), v.keys(w.options,w.feed.hud);
    }
    check(ask(s,"return not player.swap(10,1)")=="true", "상자가 열려 있는 동안에도");
    inv.close([](int,const Writer&){});
    const auto kept = inv.item(0), helmet = inv.item(40);
    inv.item(9)=newItemStack("minecraft:stone",16), inv.item(4)={}, inv.item(40)={}, sent.clear();
    {
        auto bag = containerScreen(ui);
        bag->layout(400,300), now=bag.get();
        check(ask(s,"return not player.swap(10,1)")=="true" && sent.empty(), "player.swap: 가방 화면이 떠 있으면 그 화면의 몫이다");
        now=&privateChat;  // 채팅창에 친 명령에서 부른다. 아래도 이 화면에서
    }
    check(ask(s,"return player.swap(10,1) and player.item(1).id=='minecraft:stone' and player.item(10).id=='minecraft:diamond_sword'")=="true" &&
          sent.size()==1 && sent[0].first==packets::play_out::CONTAINER_CLICK, "player.swap: 가방과 단축 칸");
    if (sent.empty()) return;
    Reader click(sent[0].second);
    check(click.varint()==0 && (click.varint(),click.u16())==9 && click.u8()==0 && click.varint()==Inventory::Swap, "player.swap: 가방(0번)의 9번 칸에서 1번 키");
    sent.clear();
    check(ask(s,"return player.swap(1,5) and player.item(5).id=='minecraft:stone' and not player.item(1) and player.swap(5,'offhand') and player.item('offhand').count==16")=="true" && sent.size()==2, "player.swap: 단축 칸끼리와 보조 손");
    check(ask(s,"return not player.swap(3,3) and not player.swap(20,8) and not pcall(player.swap,0,1) and not pcall(player.swap,37,1) and not pcall(player.swap,1,10) and not pcall(player.swap,1) and not pcall(player.swap,1,'head') and not pcall(player.swap,1.5,1)")=="true" && sent.size()==2,
          "player.swap: 옮길 것이 없거나 칸이 틀리면 보내지 않는다");
    w.game.gameMode=3;
    check(ask(s,"return not player.swap(10,1)")=="true", "관전 중에는 바꾸지 못한다");
    w.game.gameMode=1;
    inv.item(0)=kept, inv.item(9)={}, inv.item(4)={}, inv.item(40)=helmet, sent.clear(), now=nullptr;
    ui.now={}, ui.turn={}, ui.say={}, ui.send={};
    const int attack = keys.find("key.attack"), use = keys.find("key.use");
    keys.click(keys[attack].key);
    ask(w.script("zipped"),"input.press('use')");
    check(ask(s,"input.hold('attack',true) input.press('use') return input.hold('forward',true)")=="true" && keys.isDown(forward), "다시 누른다");
    v.on.start();
    check(!keys.isDown(forward) && !keys.isDown(attack) && keys.consumeClick(attack) && !keys.consumeClick(attack) &&
          keys.consumeClick(use) && !keys.consumeClick(use), "다시 읽으면 그 키와 클릭만 뗀다. 손과 다른 애드온의 클릭은 그대로");
    ask(*v.on.script, "input.hold('forward',true)");
    v.on.script->errors = lua::kErrors - 1;
    ask(*v.on.script, "error('last')");
    check(v.on.script->off && !keys.isDown(forward), "오류로 꺼져도 키를 뗀다");
    v.on.start();
}

// 심볼릭 링크 권한이 없는 계정에서도 같은 볼륨 안에 연결점을 만들 수 있다.
static bool junction(const fs::path& link, const fs::path& target) {
    const auto name = fs::absolute(target).wstring(), substitute = L"\\??\\" + name;
    struct Point {
        DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
        WORD length = 0, reserved = 0, offset = 0, size = 0, shown = 0, shownSize = 0;
        wchar_t paths[2048]{};
    } point;
    if (substitute.size()+name.size()+2 > std::size(point.paths) || !fs::create_directory(link)) return false;
    point.size = WORD(substitute.size()*2), point.shown = point.size+2, point.shownSize = WORD(name.size()*2);
    point.length = WORD(8+point.shown+point.shownSize+2);
    std::copy(substitute.begin(),substitute.end(),point.paths);
    std::copy(name.begin(),name.end(),point.paths+point.shown/2);
    HANDLE h = CreateFileW(link.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = DeviceIoControl(h,FSCTL_SET_REPARSE_POINT,&point,point.length+8,nullptr,0,&written,nullptr)!=0;
    return CloseHandle(h), ok;
}

static void storage(Bench& w) {
    auto& v = w.view("kit");
    auto& s = *v.on.script;
    const fs::path data = w.place.home / "addons-data", dir = data / "kit", outside = w.place.home / "other";
    const auto second = [&] { v.on.wroteAt={}; };
    check(ask(s,"return #file.list()==0 and file.read('none')==nil and not file.remove('none')")=="true" && !fs::exists(dir), "읽기만 하면 저장 폴더를 만들지 않는다");
    check(ask(s,R"lua(
        assert(file.write("d/test.txt","한글\0"))
        assert(file.append("d/test.txt","end"))
        assert(file.write("a","one") and file.write("a","x"))
        return file.read("d/test.txt")=="한글\0end" and table.concat(file.list(""),",")=="a,d/"
           and file.list("d/")[1]=="test.txt" and file.read("a")=="x"
    )lua")=="true" && slurp(dir/"a")=="x", "file: 읽기, 쓰기, 덧붙이기, 순서, 바이너리");
    check(ask(s,R"lua(
        for _,p in ipairs{"../a","a/..","./a","//a","/../a","/a/../b","a:stream","a\\b","a//b","c:/x","d/./n","a\0b","d/...","a.","a ","a?","a*","a|b","a\nb","\xff",
            "aux","com1.json","lpt0","prn","nul","CON","Nul.txt","con .txt","CONIN$","com¹","con.foo.bar","d/con","d/lpt9.x","a~1","MYLONG~2.TXT",
            "b.{20D04FE0-3AEA-1069-A2D8-08002B30309D}/a",("a/"):rep(9).."b",("a"):rep(256)} do
          if pcall(file.read,p) or pcall(file.write,p,"x") or pcall(file.append,p,"x") or pcall(file.list,p) or pcall(file.remove,p) then return p end
        end
        return not pcall(file.write,"","x")
    )lua")=="true" && slurp(dir/"a")=="x", "file: 상위, 절대, 장치, 스트림, 빈 이름과 너무 깊은 폴더 거절");
    second();
    put(dir/fs::u8path("My House (2).Litematic"),"house"), put(dir/fs::u8path("성/탑 하나.schem"),"tower");
    check(ask(s,R"lua(
        assert(file.write("Big Name.litematic","n") and file.write("새 폴더/도면.SCHEMATIC","s") and file.remove("새 폴더/도면.SCHEMATIC") and file.remove("새 폴더"))
        return file.read("My House (2).Litematic")=="house" and file.read("my house (2).litematic")=="house" and file.read("성/탑 하나.schem")=="tower"
          and table.concat(file.list(),",")=="Big Name.litematic,My House (2).Litematic,a,d/,성/" and file.list("성")[1]=="탑 하나.schem"
          and file.remove("Big Name.litematic") and file.remove("My House (2).Litematic") and file.remove("성/탑 하나.schem") and file.remove("성")
    )lua")=="true" && !fs::exists(dir/fs::u8path("성")), "file: 플레이어가 붙인 이름 그대로(대문자, 빈칸, 한글)와 도면의 확장자");
    put(dir/"shared.lnk","kept");
    check(ask(s,R"lua(
        for _,p in ipairs{"A.LNK","x.txt.Lnk","a.lnk","b.url","desktop.ini","c.exe","d.txt.bat","e.library-ms","f.html","g.js","shared.lnk"} do
          if pcall(file.write,p,"x") or pcall(file.append,p,"x") then return p end
        end
        return file.read("shared.lnk")=="kept" and file.remove("shared.lnk") and file.write("k.json","{}") and file.remove("k.json")
    )lua")=="true" && !fs::exists(dir/"a.lnk"), "file: 실행되거나 탐색기가 읽기만 해도 밖에 닿는 종류는 쓰지 못한다");
    second();
    put(outside/"hidden","outside");
    fs::create_hard_link(outside/"hidden",dir/"alias");
    check(ask(s,R"lua(
        local ok,why=pcall(file.read,"alias")
        return not ok and not why:find("loader_check") and not pcall(file.write,"alias","bad")
          and not pcall(file.append,"alias","bad") and not pcall(file.remove,"alias")
    )lua")=="true" && slurp(outside/"hidden")=="outside", "file: 하드 링크는 읽거나 쓰거나 지우지 않는다");
    fs::remove(dir/"alias");
    std::error_code error;
    fs::create_directory_symlink(fs::absolute(outside),dir/"linked",error);
    const bool linked = !error || junction(dir/"linked",outside);
    check(linked,"저장소 검사에 쓸 폴더 링크 만들기");
    if (linked) {
        check(ask(s,R"lua(
            return not pcall(file.read,"linked/hidden") and not pcall(file.write,"linked/new","x")
               and not pcall(file.list,"linked") and not pcall(file.remove,"linked/hidden")
        )lua")=="true" && !fs::exists(outside/"new") && slurp(outside/"hidden")=="outside", "file: 중간 폴더의 링크");
        fs::remove(dir/"linked");
    }
    second();
    check(ask(s,"return file.remove('a') and not file.remove('a') and file.remove('d/test.txt') and file.remove('d') and #file.list('')==0")=="true", "file.remove: 자기 파일과 빈 폴더만 지움");
    second();
    check(ask(s,"return not pcall(file.write,'big',('a'):rep(1048577)) and file.write('big',('x'):rep(1048576)) and not pcall(file.append,'big','z')")=="true" &&
          fs::file_size(dir/"big")==lua::kWrite, "file: 1초 동안 쓸 수 있는 양");
    second();
    check(ask(s,"for i=1,16 do assert(file.write('small','')) end return not pcall(file.write,'small','')")=="true", "file: 빈 파일도 횟수 제한");
    second();
    fs::resize_file(dir/"big",lua::kStored);
    check(ask(s,"return not pcall(file.read,'big') and not pcall(file.write,'more','1') and not pcall(file.append,'big','1')")=="true" &&
          fs::file_size(dir/"big")==lua::kStored && !fs::exists(dir/"more"), "file: 이미 있던 64 MB도 센다");
    check(ask(s,"return file.write('big','a') and file.append('small','b') and file.read('big')=='a'")=="true", "덮어쓰기는 옛 크기를 뺀다");
    second();
    const fs::path home = w.place.home;
    for (const char* name : {"command_history.txt","servers.dat","schematics/Old Castle.litematic","logs/latest.log","Launcher Art/a.txt","webcache2/Cookies.dat","profilekeys/a.json"}) if (!fs::exists(home/name)) put(home/name,"mine");
    check(ask(s,R"lua(
        for _,p in ipairs{"/command_history.txt","/COMMAND_HISTORY.TXT","/servers.dat","/options.txt","/profilekeys/a.json","/ProfileKeys/a.json","/webcache2/Cookies.dat","/WebCache2/Cookies.dat"} do
          if pcall(file.read,p) or pcall(file.write,p,"x") or pcall(file.append,p,"x") or pcall(file.remove,p) then return p end
        end
        for _,p in ipairs{"/addons/other/addon.json","/ADDONS/new.txt","/addons-data/other/a.txt","/new.txt","/schematics","/schematics/a.exe","/x.{20D04FE0-3AEA-1069-A2D8-08002B30309D}/a.txt"} do
          if pcall(file.write,p,"x") or pcall(file.append,p,"x") or (p~="/schematics/a.exe" and pcall(file.remove,p)) then return p end
        end
        return not file.remove("/schematics/a.exe") and not pcall(file.list,"/profilekeys") and not pcall(file.list,"/webcache2/")
    )lua")=="true" && slurp(home/"command_history.txt")!="x", "file: 인스턴스 바로 밑의 파일, 계정의 폴더, 다른 애드온의 것은 닫혀 있다");
    check(ask(s,R"lua(
        local top={} for _,n in ipairs(file.list("/")) do top[n]=true end
        assert(top["schematics/"] and top["logs/"] and not top["profilekeys/"] and not top["webcache2/"] and top["Launcher Art/"] and not top["command_history.txt"])
        assert(file.write("/schematics/새 도면/One.litematic","1") and file.append("/schematics/새 도면/One.litematic","2"))
        return file.read("/schematics/새 도면/One.litematic")=="12" and file.read("/Schematics/Old Castle.litematic")=="mine" and file.list("/schematics")[2]=="새 도면/" and file.list("/none")==nil
          and file.write("/schematics/v1.2/a.txt","") and file.remove("/schematics/v1.2/a.txt") and file.remove("/schematics/v1.2") and file.list("/schematics/v1.2")==nil
          and file.read("/none/a")==nil and file.remove("/schematics/새 도면/One.litematic") and file.remove("/schematics/새 도면")
    )lua")=="true" && slurp(home/"schematics/Old Castle.litematic")=="mine", "file: / 는 인스턴스 폴더. 어느 폴더든 훑고 읽고 데이터 파일을 쓴다");
    {
        HANDLE busy = CreateFileW((home/"logs/latest.log").c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        check(busy!=INVALID_HANDLE_VALUE && ask(s,"return #file.read('/logs/latest.log')>0")=="true", "file: 클라이언트가 쓰고 있는 기록도 읽는다");
        CloseHandle(busy);
    }
    second();
    put(home/"schematics/huge.dat","x"), fs::resize_file(home/"schematics/huge.dat",lua::kStored+5);
    check(ask(s,"return not pcall(file.append,'/schematics/huge.dat','x') and not pcall(file.read,'/schematics/huge.dat')")=="true" && fs::file_size(home/"schematics/huge.dat")==lua::kStored+5 &&
          ask(s,"return file.write('/schematics/huge.dat','x') and file.append('/schematics/huge.dat','y') and file.read('/schematics/huge.dat')")=="xy", "file: 이미 64 MB 가 넘는 파일에는 덧붙이지 못하고 새로 쓸 수는 있다");
    {
        const auto to = home/"linked";
        put(home/"schematics/mine.png","kept");
        check(ask(s,"return not pcall(file.remove,'/schematics/mine.png')")=="true" && fs::exists(home/"schematics/mine.png"), "file: 플레이어의 폴더에서는 데이터 파일만 지운다");
        fs::create_directory_symlink(fs::absolute(outside),to,error);
        check((!error || junction(to,outside)) && ask(s,"return not pcall(file.read,'/linked/hidden') and not pcall(file.write,'/linked/new.txt','x') and not pcall(file.list,'/linked')")=="true" && !fs::exists(outside/"new.txt"), "file: 인스턴스 안에서도 링크는 따라가지 않는다");
        fs::remove(to);
    }
    for (const char* name : {"Launcher Art","webcache2","profilekeys","schematics"}) fs::remove_all(home/name);
    second();
    fs::create_hard_link(outside/"hidden",data/"kit.json.new");
    check(ask(s,"return not pcall(save.set,{a=7})")=="true" && !s.kept && slurp(outside/"hidden")=="outside", "save: 연결된 임시 파일은 쓰지 않고 기억도 지운다");
    fs::remove(data/"kit.json.new");
    check(ask(s,"save.set({a=7}) return save.get().a")=="7" && lua::flush(s,true) && slurp(data/"kit.json")=="{\"a\":7}", "save: 실패 뒤 같은 표로 다시 쓴다");
}

static void expanded() {
    Bench w;
    terrain(w);
    Atlas blocks(w.resources,"minecraft:blocks",0), items(w.resources,"minecraft:items",0);
    Models models(w.resources,blocks,items);
    BlockModels blockModels(w.resources,models,"data/block_states.tsv");
    const auto tints = loadBiomeTints(w.game.registries,w.resources);
    w.host.resources=&w.resources, w.host.font=&w.font, w.place.tints=&tints, w.place.models=&blockModels;
    unsigned hooks=0;
    w.place.watch = [&](bool world) { hooks|=world?1:2; };
    Image last;
    w.place.texture = [&](const std::string& id,const Image& image) { w.textures.push_back(id); if (id.find("/kit/")!=std::string::npos) last=image; };
    w.feed.hud.guests=addons::chat(w.place);
    check(hooks==3, "예제의 world와 키에만 필요한 연결을 요청");
    addons::Link link(w.bridge());
    check(ask(w.script("kit"),R"lua(
        return world.entities()==nil and world.block(0,0,0)==nil and world.top(0,0)==nil
          and world.scan(0,0,0,1,1,1,{"minecraft:stone"})==nil and not input.hold("forward",true)
          and not player.look(0,0) and not chat.send("no world") and not screen.title()
    )lua")=="true", "들어오기 전에는 세계와 조작이 닫혀 있다");
    link.event(addons::Join);
    queries(w);
    drawings(w,link);
    check(last.width==256 && last.rgba[0]==1 && last.rgba[1]==2 && last.rgba[2]==3 && last.rgba[3]==4, "그림을 RGBA 순서로 올림");
    auto& mini = w.view("minimap");
    auto& finder = w.view("finder");
    link.tick(), mini.frame(2,true), mini.draw(w.g,w.in);
    const auto& marks = finder.sketch(0.5f);
    check(!w.script("minimap").errors && !w.script("finder").errors && marks.size()==2 && marks[0].top && marks[1].top &&
          !w.textures.empty() && w.textures.back().find("/minimap/picture/")!=std::string::npos, "미니맵 예제와 찾기: 그림과 벽 너머의 상자, 광석 두 곳");
    for (const char* k : {"key.keyboard.m","key.keyboard.o"}) w.options.keys.click(KeyBinds::parse(k));
    mini.keys(w.options,w.feed.hud), finder.keys(w.options,w.feed.hud);
    const auto before = w.g.elements().size();
    link.tick(), mini.frame(2,true), mini.draw(w.g,w.in);
    check(w.g.elements().size()==before && finder.sketch(0.7f).empty(), "둘 다 키로 숨김");
    controls(w,link);
    storage(w);
    const int forward=w.options.keys.find("key.forward");
    ask(w.script("kit"),"input.hold('forward',true)");
    addons::reload();
    check(!w.options.keys.isDown(forward), "F3+T에 눌린 키를 놓음");
    link.event(addons::Leave);
    w.feed.hud.guests.clear();
}

struct Desktop {
    Bench& w;
    std::unique_ptr<Screen> now;
    std::vector<std::unique_ptr<Screen>> leaving;
    std::vector<fs::path> folders;
    int reads = 0;
    std::vector<Bytes> info;
    explicit Desktop(Bench& b) : w(b) {
        w.host.now = [&] { return now.get(); };
        w.host.open = [&](std::unique_ptr<Screen> next) {
            if (now) leaving.push_back(std::move(now)), leaving.back()->closed();
            now = std::move(next);
            if (now) w.options.keys.releaseAll(), now->layout(640,360);
        };
        w.host.clipboard = [&] { ++reads; return "private"; };
        w.place.folder = [&](const fs::path& dir) { folders.push_back(dir); return true; };
        w.host.send = [&](int packet, const Writer& body) {
            if (packet == packets::play_out::CLIENT_INFORMATION) info.push_back(body.data);
        };
        fs::create_directories(w.place.home);
    }
    ~Desktop() { w.host.open(nullptr), w.feed.hud.guests.clear(); }
    void draw() {
        GuiGraphics g(1280,720,2,w.atlas,w.fonts,w.font,w.language);
        g.resolveItem = w.g.resolveItem;
        if (now) now->draw(g,55,86,.5f);
        leaving.clear();
    }
    void click(int x, int y, int button = 1) {
        if (now) now->pressed({double(x),double(y),button});
        if (now) now->released({double(x),double(y),button});
    }
};
static void mount(Bench& w) {
    auto& entities = w.game.entities;
    entities.playerId = 1;
    auto& horse = entities.add(3,w.game.registries.id("minecraft:entity_type","horse"));
    horse.passengers.push_back(1), horse.equipment["saddle"] = newItemStack("minecraft:saddle");
    entities.find(1)->vehicle = 3;
    horse.jumpScale = .5f, horse.attributes["minecraft:max_health"] = 32;
    horse.data[entityField("LivingEntity.DATA_HEALTH_ID")] = 19.f;
    w.feed.input(0, 123456, 0, false), w.feed.tick();
    check(w.feed.seen().millis == 123456, "HUD 의 틱이 시각을 안다 (26.4 부터 다친 뒤의 하트를 틱에서 셈한다)");
}
static void spyglass(Bench& w) {
    w.play.inventory.item(0) = newItemStack("minecraft:spyglass");
    InteractionInput input;
    input.hit = HitResult{}, input.use = 1, input.useHeld = true;
    w.play.tick([](int,const Writer&){},input);
    input.use = 0;
    w.play.tick([](int,const Writer&){},input);
}
static void badArguments(lua::Script& s) {
    for (const std::string call : {
        "screen.open(0)", "screen.open{title=false}", "screen.open{draw=4}", "screen.open{background=1}",
        "hud.move('food',1/0,1)", "hud.move('mount',0,1e30)", "hud.move('chat',0/0,1)", "hud.show('health',0)",
        "hud.scale('attack',0/0)", "hud.scale('jump',17)", "hud.box('other')", "hud.replace('food',{})",
        "player.vehicle(1)", "player.using(1)", "world.entity(0/0)", "key.name('key.nope')", "key.name('key.addon.other.test')",
        "client.translate('',false)", "client.translate('x',{})", "client.translate('x',1/0)", "chat.limit(99)", "chat.limit(16385)",
        "chat.sent_limit(1001)", "chat.sign()", "chat.sign('no')", "chat.sign(0)", "chat.sent_limit(0/0)", "client.on('stop',0)", "client.on('wheel',nil)", "file.show_folder()", "file.show_folder('x')",
        "camera.zoom(0/0)", "camera.zoom(101)", "camera.zoom(2,{ease='no'})", "camera.zoom(2,{time=1e40})",
        "camera.zoom(2,{sensitivity=0/0})", "camera.fov(0)", "camera.fov(2.1)", "camera.fov(1,{sensitivity=true})",
        "server.language('en us')", "server.language('')", "server.language(('a'):rep(17))", "server.brand('')",
        "server.brand(('한'):rep(65))", "server.brand('a'..string.char(0)..'b')", "server.brand(string.char(255))",
        "server.brand('a\\nb')", "server.brand(false)"
    }) check(ask(s,"return pcall(function() "+call+" end)")=="false", "거절 "+call);
}

static void messageHooks(Desktop& d, lua::Script& s, lua::Script& other) {
    auto& w = d.w;
    auto& hud = w.feed.hud;
    ask(s,"chat.limit(125) chat.sent_limit(108)");
    ask(other,"chat.limit(110) chat.sent_limit(120)");
    ChatSession history(w.host);
    history.sender = [](std::string_view,bool){};
    for (int i=0;i<145;i++) hud.addChat(Component::literal(std::to_string(i))), history.submit(std::to_string(i));
    check(hud.chatLimit==125 && w.line(124)==U"20" && w.line(125).empty() && history.history.size()==120 && history.history.front()=="25", "두 애드온의 채팅과 보낸 말 한도");
    addons::enable({"chat-history"});
    ask(s,"chat.limit(nil) chat.sent_limit(nil)");
    check(hud.chatLimit==16384 && addons::Controls::sentLimit==120, "긴 채팅 기록 애드온이 더 크게 정한 한도");
    addons::enable({});
    ask(other,"chat.limit(nil) chat.sent_limit(nil)");
    history.submit("next");
    check(hud.chatLimit==100 && history.history.size()==100, "채팅 한도 해제");
    hud.clearChat();
    ask(s,R"lua(client.on("chat",function(line,m)
        original,meta=line,m
        if line=="skip" then return false end
        return {before="[",after="]"}
    end))lua");
    ask(other,"client.on('chat',function(text) original=text end)");
    auto word = Component::literal("word");
    word.style.clickEvent=std::make_shared<Nbt>(), word.style.hoverEvent=std::make_shared<Nbt>();
    ChatInfo info{"player",nullptr,&w.game.myUuid,"secure"};
    hud.addChat(word,{},0,Hud::ChatSource::Player,&info);
    check(w.line(0)==U"[word]" && ask(s,R"(return original=="word" and meta.kind=="player" and meta.sender=="Tester" and not meta.overlay
        and meta.uuid=="07000000-0000-0000-0000-000000000000" and meta.trust=="secure")")=="true", "발신자와 신뢰도, 앞뒤 글");
    bool linked=false;
    if (auto* line=hud.visibleChatLine(0)) for (auto& run:*line) linked |= run.style.clickEvent==word.style.clickEvent && run.style.hoverEvent==word.style.hoverEvent;
    check(linked, "원문에 붙은 클릭과 가리킬 때의 정보");
    for (const char* trust:{"modified","not_secure"}) {
        info.trust=trust;
        hud.addChat(word,{},0,Hud::ChatSource::Player,&info);
        check(ask(s,"return meta.trust")==trust,"메시지 신뢰도 "+std::string(trust));
    }
    hud.addChat(Component::literal("skip"),{},0,Hud::ChatSource::Server);
    check(w.line(0)==U"[word]" && ask(other,"return original")=="skip" && ask(s,"return meta.kind=='system' and not meta.uuid and not meta.trust")=="true","숨겨도 다른 쪽은 원문을 받음");
    hud.overlayChat(Component::literal("top"));
    check(ask(s,"return meta.overlay and original=='top'")=="true","액션바 채팅");
    ChatInfo disguise{"disguised",&word};
    hud.addChat(Component::literal("guest"),{},0,Hud::ChatSource::Player,&disguise);
    check(ask(s,"return meta.kind=='disguised' and meta.sender=='word' and not meta.uuid")=="true","꾸민 채팅");
    hud.addChat(Component::literal("local"));
    check(ask(s,"return original")=="guest","자체 메시지는 되풀이하지 않음");
    ask(s,"hud.move('chat',21,-6) hud.scale('chat',2)");
    hud.draw(w.g,w.in,Hud::Chat);
    auto box = hud.custom->entries[HudParts::Chat].box;
    float x=float(box.x+14), y=float(box.y+8);
    check(box.w>0 && hud.chatPoint(x,y) && x==float(box.x-21+7) && y==float(box.y+6+4), "채팅을 옮기고 늘린 뒤 클릭 좌표");
    ask(s,"hud.show('chat',false)");
    check(!hud.chatPoint(x,y),"숨긴 채팅은 누를 수 없음");
    ask(s,"hud.show('chat',true)");
}

static void partHooks(Bench& w, lua::Script& s, lua::Script& other) {
    auto& h = w.feed.hud;
    w.in.attack = HudInput::Attack::Off;
    auto draw = [&] {
        GuiGraphics g(1280,720,2,w.atlas,w.fonts,w.font,w.language);
        h.draw(g,w.in,Hud::Crosshair);
        return g.elements();
    };
    check(ask(s,"return hud.box('crosshair')")=="nil", "아직 안 그린 부분");
    auto normal=draw();
    check(normal.size()==1 && ask(s,"return table.concat({hud.box('crosshair')},',')")=="312,172,15,15","원래 조준점");
    ask(s,"hud.move('crosshair',1,2) hud.move('crosshair',5,6) hud.scale('crosshair',2)");
    ask(other,"hud.move('crosshair',-3,2)");
    auto moved=draw();
    check(moved.size()==1 && moved.front().bounds==GuiRect{314,180,30,30} &&
          ask(s,"return table.concat({hud.box('crosshair')},',')")=="314,180,30,30","두 이동과 배율을 실제 명령에 적용");
    ask(other,"hud.show('crosshair',false)");
    ask(s,"hud.show('crosshair',true)");
    check(draw().empty() && ask(s,"return hud.box('crosshair')")=="nil","한 쪽이 숨기면 그리지 않음");
    ask(other,"hud.show('crosshair',true)");

    ask(s,"hits=0 hud.replace('crosshair',function(g,x,y,w,h) hits=hits+1 g:fill(x,y,w,h,0xff00ff) end)");
    ask(other,"hits=0 hud.replace('crosshair',function(g,x,y,w,h) hits=hits+1 g:fill(x,y,3,4,1) end)");
    auto replaced = draw();
    draw();
    check(replaced.size()==1 && replaced.front().bounds==GuiRect{314,180,3,4} && ask(s,"return hits")=="0" && ask(other,"return hits")=="1","마지막 대체 함수만 틱에 한 번");
    ask(other,"hud.replace('crosshair',nil)");
    draw();
    check(ask(s,"return hits")=="1","대체 해제 뒤 앞 함수로");
    ask(s,"hud.replace('crosshair',function(g) g:smooth() hits=hits+1 end)");
    draw(),draw();
    check(ask(s,"return hits")=="3","smooth 대체는 프레임마다");
    ask(other,"hud.move('crosshair',0,0)");
    ask(s,"hud.replace('crosshair',nil) hud.scale('crosshair',1) hud.move('crosshair',0,0)");
    auto reset=draw();
    check(normal.size()==1 && reset.size()==1 && normal.front().bounds==reset.front().bounds && normal.front().kind==reset.front().kind,"원래 그리기로 복귀");
    check(ask(s,R"lua(for id in ("hotbar offhand health armor food air mount experience level jump locator held_item crosshair effects bosses scoreboard chat title actionbar tab_list subtitles vignette scope equipment frozen portal nausea sleep attack spectator spectator_label"):gmatch("%S+") do
        hud.box(id) hud.move(id,0,0) hud.scale(id,1) hud.replace(id,nil)
    end return true)lua")=="true","모든 부분 이름");
}

static void cameraAndPackets(Desktop& d, lua::Script& s, lua::Script& other) {
    using C = addons::Controls;
    auto& w = d.w;
    ask(s,"camera.zoom(9,{time=1,ease='smooth',sensitivity=true})");
    const auto start = s.owner.changes.camera.zoom.start;
    for (int fps : {30,60,144,240}) {
        bool good = C::lens!=nullptr;
        for (int frame=0;good && frame<=fps;++frame) {
            double t=double(frame)/fps, z=1+8*t*t*(3-2*t);
            const auto l=C::lens(start+t);
            good = std::abs(l.magnification-z)<1e-5 && std::abs(l.mouse-1/z)<1e-5;
        }
        check(good,"프레임 속도와 무관한 줌과 감도 "+std::to_string(fps));
    }
    ask(s,"camera.zoom(4,{time=0,sensitivity=.3}) camera.fov(.5)");
    ask(other,"camera.zoom(2,{time=0,sensitivity=false})");
    check(C::lens && C::lens(lua::seconds()).magnification==16 && C::lens(lua::seconds()).mouse==.3 &&
          ask(s,"return camera.zoom()==4 and camera.fov()==.5")=="true","두 줌과 시야각을 곱함, 감도는 따로");
    ask(s,"camera.fov(1.5,{time=2,ease='linear'})");
    check(C::lens && std::abs(C::lens(s.owner.changes.camera.fov.start+.5).magnification-8/.75)<1e-5, "시야각 선형 보간");
    ask(other,"camera.zoom(1,{time=0})");
    ask(s,"camera.zoom(1,{time=0}) camera.fov(1) client.on('wheel',function(n) amount=n return n>0 end)");
    ask(other,"client.on('wheel',function(n) amount=n return false end)");
    check(!C::lens && C::wheel && !C::wheel(-.75) && C::wheel(2) && ask(other,"return amount==2")=="true" &&
          !C::wheel(NAN) && ask(s,"return amount==2")=="true","휠 사용, 통과, 두 곳에 전달");
    d.info.clear();
    const auto old=w.options.lang;
    ask(s,"server.language('ko_kr') server.brand('테스트')");
    const auto snapshot=C::brand ? *C::brand : Session::brand;
    ask(other,"server.language('de_de') server.brand('temporary')");
    check(d.info.size()==2 && Reader(d.info[0]).utf()=="ko_kr" && Reader(d.info[1]).utf()=="de_de" && w.options.lang==old &&
          Reader(optionClientInformation(w.options,false).data).utf()=="de_de","설정과 무관한 서버 언어 패킷과 즉시 변경");
    const auto packet=Session::brandPayload(snapshot);
    Reader input(packet.data);
    check(input.utf()=="minecraft:brand" && input.utf()=="테스트" && C::brand && *C::brand=="temporary","접속 때 고정되는 브랜드 패킷");
    ask(other,"server.language(nil) server.brand(nil)");
    check(d.info.size()==3 && Reader(d.info.back()).utf()=="ko_kr" && C::brand && *C::brand=="테스트","앞의 언어와 브랜드로 복귀");
    ask(s,"server.language(nil) server.brand(('a'):rep(64)) server.brand(nil)");
    check(d.info.size()==4 && Reader(d.info.back()).utf()==old && !C::brand && !C::language,"본체 언어와 브랜드로 복귀");
    ask(s,"chat.sign(false)"), ask(other,"chat.sign(true)");
    check(C::unsignedChat,"하나라도 바라면 다음 접속부터 서명하지 않는다");
    ask(s,"chat.sign(nil)");
    check(!C::unsignedChat,"서명을 돌려준다");
}

static void more(Bench& w, lua::Script& s) {
    const auto& keys=w.options.keys;
    check(ask(s,"return key.name('key.jump')")==lua::plain(keys.display(keys.find("key.jump"),w.language),&w.language) &&
          ask(s,"return #key.name('hot')>0")=="true", "게임 키와 애드온 키의 표시 이름");
    check(ask(s,"return client.translate('chat.type.text','Steve',42)")=="<Steve> 42","번역의 자리 채우기");
    check(ask(s,"return player.vehicle()==nil and player.using()==nil")=="true","걷고 있고 손이 비었음");
    mount(w);
    check(ask(s,R"(local a=player.vehicle() return a.number==3 and a.id=="minecraft:horse" and a.name=="Horse" and a.health==19 and a.max_health==32
        and a.can_jump and a.jump==.5 and world.entity(3).max_health==32)")=="true", "타고 있는 말, 체력과 점프");
    w.game.entities.find(1)->vehicle=Entity::kNobody;
    spyglass(w);
    check(ask(s,"local a,n=player.using() return a and a.id=='minecraft:spyglass' and n>=1")=="true", "쓰는 망원경과 시간");
    w.play.tick([](int,const Writer&){},InteractionInput{});
    check(ask(s,"return player.using()")== "nil","사용 종료");
}

static void screens(Desktop& d, lua::Script& s, lua::Script& other) {
    auto& w=d.w;
    int faces=0;
    w.feed.head=[&](GuiGraphics&, const HudInput::Player& p,int,int,int size,std::uint32_t) {
        if (p.uuid==w.game.myUuid && p.hat && size==16) ++faces;
    };
    ask(s,"client.on('key',function(id,down) if id=='hot' and down then opened=file.show_folder() and not file.show_folder() end end)");
    w.options.keys.click(KeyBinds::parse("key.keyboard.h"));
    w.view("kit").keys(w.options,w.feed.hud);
    check(ask(s,"return opened")=="true" && d.folders==std::vector<fs::path>{fs::absolute(w.place.home/"addons-data/kit")},"키에서만 자기 폴더, 1초에 한 번");
    s.owner.opened={};
    const int forward=w.options.keys.find("key.forward");
    const auto opened=ask(s,R"lua(
        rows,layouts,last,draws,closes=0,0,0,0,0
        input.hold("forward",true)
        page=screen.open{
          title="Test",
          layout=function(p,w,h)
            layouts=layouts+1 width=w
            b=p:button{x=5,y=5,text="Go",tooltip="ok",on=function() clicked=file.show_folder() end}
            f=p:field{x=110,y=5,max=8,hint="Search",on=function(t) typed=t end}
            t=p:toggle{x=215,y=5,on=function(value) toggle=value end}
            c=p:choice{x=320,y=5,options={"A","B"},on=function(i) choice=i end}
            z=p:slider{x=425,y=5,min=0,max=10,step=2,unit="px",on=function(v) slider=v end}
            list=p:list{x=0,y=70,w=w,h=240,row=24,count=100000,draw=function(g,i,x,y,w,h,hot)
              rows,last=rows+1,i
              g:fill(x,y,w,h,hot and 0x808080 or 0x202020)
              g:text(tostring(i),x+2,y+4,0xffffff)
            end,on=function(i,n) selected,button=i,n end}
          end,
          draw=function(g,x,y)
            draws=draws+1
            g:face("Tester",0,0,16) g:face("07000000-0000-0000-0000-000000000000",2,2,16)
            g:face("Unknown",20,0,16)
            invalid=not pcall(g.face,g,"Test",0,0,0/0) and not pcall(g.face,g,"",0,0,1) and not pcall(g.face,g,"a",1e40,0,1)
            pen=g
          end,
          over=function(g,x,y) over=draws end,
          click=function(x,y,n) free=n end, release=function(x,y,n) released=n end,
          drag=function(x,y,n,a,b) drag=a+b end, scroll=function(x,y,n) scrolled=n end,
          key=function(k,down) if down then pressed=k else up=k end end,
          close=function() closes=closes+1 refused=screen.open{}==nil end
        }
        return page~=nil
    )lua");
    check(opened=="true" && d.now && !w.options.keys.isDown(forward) && ask(s,"return layouts==1 and width==640")=="true","화면을 열어 이동을 멈추고 배치");
    if (!d.now) return;
    check(ask(other,"return screen.open{}")== "nil" && !addons::Controls::wheel(1),"다른 화면을 빼앗지 않음, 게임 휠 중지");
    d.draw();
    check(faces==2 && ask(s,"return invalid and over==1 and rows>=10 and rows<=12 and not pcall(pen.face,pen,'a',0,0,1)")=="true","얼굴, 그리기 순서, 보이는 줄만");
    if (!d.now) return;
    d.now->key({4,'a'}), d.now->keyUp({4,'a'});
    d.now->pressed({600,45,3}), d.now->dragged({600,45,3},2,3), d.now->released({600,45,3}), d.now->scrolled(600,45,0,-2);
    check(ask(s,"return pressed=='a' and up=='a' and free==3 and drag==5 and released==3 and scrolled==-2")=="true","위젯 밖의 키와 마우스");
    d.click(15,12);
    check(d.folders.size()==2 && ask(s,"return clicked")=="true","누른 버튼에서도 폴더 열기");
    if (!d.now) return;
    d.now->key({43,9});
    check(d.now->inputCaptured() && d.now->textArea().has_value(),"Tab 으로 글자 칸에 초점");
    d.now->typed(U'한'), d.now->key({25,'v',{64}}), d.now->keyUp({25,'v',{64}});
    check(d.reads==1 && ask(s,"return typed=='한private' and pressed=='a' and up=='a'")=="true","한글 입력, 사람이 한 붙여넣기, 쓴 키는 알리지 않음");
    d.click(230,12),d.click(330,12),d.click(520,12),d.click(55,86,3);
    check(ask(s,"return toggle and choice==2 and slider==10 and selected==1 and button==3")=="true","토글, 선택, 슬라이더, 목록 오른쪽 단추");
    check(ask(s,R"lua(
        b:set{text="Updated",visible=false,active=false} f:set{text="set"} t:set{value=false}
        c:set{value=1} z:set{value=4} list:set{count=100000,scroll=2400000,selected=99999}
        return typed=="한private" and not pcall(page.button,page,{}) and not pcall(c.set,c,{value=3})
          and not pcall(t.set,t,{value=1}) and not pcall(z.set,z,{value=0/0})
          and not pcall(list.set,list,{count=1e30}) and not pcall(list.set,list,{scroll=0/0})
          and not pcall(list.set,list,{selected=-1}) and not pcall(f.set,f,{text=true})
    )lua")=="true","위젯 값 변경과 잘못된 값");
    ask(s,"rows=0");
    const auto start=lua::Clock::now();
    constexpr int frames=240;
    for (int i=0;i<frames;++i) d.draw();
    const auto ms=std::chrono::duration<double,std::milli>(lua::Clock::now()-start).count();
    std::printf("100000 rows, %d frames, %s row callbacks, %.4f ms/frame\n", frames,ask(s,"return rows").c_str(),ms/frames);
    check(ask(s,"return last==100000 and rows>=2400 and rows<=2880 and over==241")=="true","10만 줄의 끝까지 그리기");
    ask(s,"old=b page:layout()");
    if (d.now) d.now->layout(600,340);
    check(ask(s,"return layouts==3 and width==600 and not pcall(old.set,old,{})")=="true","다시 배치와 크기 변경, 예전 위젯 무효");
    if (d.now) d.now->key({41,27});
    check(!d.now && ask(s,"return refused and closes==1 and not pcall(page.close,page)")=="true","Esc, 닫는 도중 다시 못 엶");
    ask(s,"p=screen.open{background=false,click=function() next=screen.open{} end,close=function() closes=closes+1 end}");
    d.click(20,20);
    check(d.now && ask(s,"return closes==2 and not pcall(p.layout,p)")=="true","자기 화면 교체");
    ask(s,"next:close()");
    check(!d.now,"직접 닫기");
    ask(s,R"lua(p=screen.open{layout=function(p)
        invalid=not pcall(p.button,p,{x=0/0}) and not pcall(p.field,p,{max=1e30}) and not pcall(p.list,p,{row=0})
          and not pcall(p.choice,p,{options={}}) and not pcall(p.slider,p,{min=5,max=1}) and not pcall(p.toggle,p,{value=3})
          and not pcall(p.layout,p)
        total=0
        for i=1,3000 do if not pcall(p.button,p,{x=1,y=1,w=50,h=12}) then break end total=i end
    end})lua");
    check(d.now && ask(s,"return invalid and total==2048")=="true","위젯 3000개 시도와 한도");
    d.draw();
    check(d.now && !s.off,"한도 안의 위젯을 한 프레임에 그리기");
    ChatSession chat(w.host);
    w.host.open(std::make_unique<ChatScreen>(w.host,chat,w.feed.hud));
    check(!s.page && ask(s,"return screen.open{}")== "nil","게임 화면으로 넘어가면 닫힘");
    w.host.open(nullptr);
    ask(s,"p=screen.open{}");
    w.game.health=0;
    if (d.now) d.now->tick();
    check(!d.now && ask(s,"return screen.open{}")== "nil","죽으면 닫힘");
    w.game.health=20;
    w.feed.head={};
}

static void failures(Desktop& d) {
    auto& w=d.w;
    auto& r=w.view("kit").on;
    const auto fresh=[&]() -> lua::Script& { r.start(); return *r.script; };
    auto* s=&fresh();
    for (const std::string name:{"layout","draw","over","click","release","drag","scroll","key","close",
                                "button","field","toggle","choice","slider","list","row"}) {
        if (s->errors>=6) s=&fresh();
        const auto errors=s->errors;
        const bool child=name=="button" || name=="field" || name=="choice" || name=="toggle" || name=="slider" || name=="list" || name=="row";
        const auto body=child ? "layout=function(p) p:"+(name=="row"?"list":name)+"{w=150,h=40,count=10,"+(name=="slider"?"":"options={'a','b'},")+(name=="row"?"draw":"on")+"=fail} end" : name+"=fail";
        ask(*s,"function fail() error('"+name+"') end page=screen.open{"+body+"}");
        if (d.now) {
            if (name=="draw" || name=="over" || name=="row") d.draw();
            else if (name=="key") d.now->key({5,'b'});
            else if (name=="drag") d.now->dragged({20,15,1},5,4);
            else if (name=="release") d.now->released({20,15,1});
            else if (name=="scroll") d.now->scrolled(2,2,0,1);
            else if (name=="close") w.host.open(nullptr);
            else d.click(35,12);
            if (d.now && name=="field") d.now->typed('a');
        }
        check(!d.now && !s->page && s->errors==errors+1 && !s->off, name+" 안에서 오류가 나면 닫힘");
        w.host.open(nullptr), d.leaving.clear();
    }
    s=&fresh();
    w.frame();
    ask(*s,R"lua(
        local function fail() error("hook") end
        client.on("wheel",fail) client.on("chat",fail) client.on("stop",fail)
        hud.replace("crosshair",fail)
    )lua");
    addons::Controls::wheel(-1);
    w.feed.hud.addChat(Component::literal("ok"),{},0,Hud::ChatSource::Server);
    w.feed.hud.draw(w.g,w.in,Hud::Crosshair);
    s->stop(true);
    check(s->errors==4 && !s->off && !r.changes.hud,"휠, 채팅, 대체, 종료 오류 격리");
    s=&fresh();
    ask(*s,"client.on('chat',function() return {before={},after='x'} end)");
    w.feed.hud.addChat(Component::literal("intact"),{},0,Hud::ChatSource::Server);
    check(s->errors==1 && w.line(0)==U"intact","잘못된 채팅 반환값은 원문을 손대지 않음");
    s=&fresh();
    ask(*s,R"lua(
        plan=client.blocks() plan:set(0,0,0,"stone")
        client.on("stop",function() plan:clear() client.blocks():set(1,1,1,"stone") file.write("stopped","ok") end)
        server.brand("Kit") camera.zoom(5) chat.limit(200) hud.scale("chat",2)
        p=screen.open{close=function() error("close") end}
    )lua");
    s->errors=lua::kErrors-1;
    w.host.open(nullptr);
    check(s->off && !s->page && slurp(w.place.home/"addons-data/kit/stopped")=="ok" && !addons::Controls::brand &&
          !addons::Controls::lens && w.feed.hud.chatLimit==100 && s->groups.empty(), "닫는 중 오류로 꺼져도 stop과 설정 정리. 블록 묶음은 stop 다음에 놓는다");
    s=&fresh();
    ask(*s,R"lua(
        client.on("stop",function() file.write("disabled","ok") end)
        camera.zoom(8) server.language("ko_kr") hud.move("crosshair",16,1)
        p=screen.open{click=function() error("last") end}
    )lua");
    s->errors=lua::kErrors-1;
    d.click(2,2);
    check(s->off && !d.now && !addons::Controls::language && !addons::Controls::lens &&
          slurp(w.place.home/"addons-data/kit/disabled")=="ok","위젯 처리 중 꺼질 때도 화면과 설정, 종료 저장");
}
static void lifecycle(Desktop& d, addons::Link& link) {
    auto& w=d.w;
    auto& r=w.view("kit").on;
    r.start();
    ask(*r.script,R"lua(
        stops=0
        client.on("stop",function() stops=stops+1 file.write("leave",tostring(stops)) end)
        camera.zoom(4) p=screen.open{}
    )lua");
    link.event(addons::Leave);
    check(!d.now && !addons::Controls::lens && ask(*r.script,"return stops==1 and camera.zoom()==1")=="true","월드를 나갈 때 종료하고 줌을 놓음");
    link.event(addons::Join);
    ask(*r.script,R"lua(
        server.brand("Mod") chat.limit(16000) server.language("fr_fr") hud.move("chat",2,3)
        client.on("wheel",function() return true end)
        p=screen.open{close=function() assert(screen.open{}==nil) end}
    )lua");
    addons::reload();
    check(!d.now && slurp(w.place.home/"addons-data/kit/leave")=="2" && !addons::Controls::wheel &&
          !addons::Controls::language && !addons::Controls::brand && !w.feed.hud.custom && w.feed.hud.chatLimit==100,
          "다시 들어온 뒤 다시 읽을 때 종료와 원상 복구");
    w.feed.hud.guests=addons::chat(w.place);
    check(ask(w.script("kit"),"return stops==nil and screen.open{}~=nil")=="true" && d.now,"다시 읽은 뒤 새 상태");
    link.event(addons::Leave);
    addons::reload();
}

static void roundTwo() {
    Bench w;
    terrain(w);
    w.place.home=kRoot/"second";
    Desktop d(w);
    w.feed.hud.guests=addons::chat(w.place);
    addons::Link link(w.bridge());
    auto& s=w.script("kit");
    auto& other=w.script("zipped");
    check(ask(s,"return screen.open{}==nil and not player.using() and not player.vehicle()")=="true" && !d.now,"월드 밖 화면과 플레이어 정보");
    link.event(addons::Join);
    badArguments(s);
    more(w,s);
    partHooks(w,s,other);
    messageHooks(d,s,other);
    cameraAndPackets(d,s,other);
    screens(d,s,other);
    failures(d);
    lifecycle(d,link);
}

static SoundBank samples() {
    const auto at = kRoot / "audio";
    put(at/"assets/minecraft/sounds.json", R"({"tone":{"subtitle":"caption","sounds":["a"]},"chime":{"subtitle":"new","sounds":["b"]},"block.note_block.pling":{"sounds":["a"]},"block.beacon.ambient":{"sounds":["b"]}})");
    for (auto* name : {"a.ogg","b.ogg"}) put(at/"assets/minecraft/sounds"/name, "fixture");
    return SoundBank(Resources({Pack::open(at)}));
}

// 같은 검사를 before의 본체와 이은 결과와 비교한다.
static void original() {
    Bench w(true);
    Writer packets, sounds, drawing;
    w.host.send = [&](int id, const Writer& b) { packets.varint(id).varint(int(b.data.size())).raw(b.data.data(), b.data.size()); };
    w.host.millis = [] { return 1234; };
    ChatSession chat(w.host);
    chat.timestamp = [] { return 456; }, chat.salt = [] { return 789; };
    chat.submit(" hello   world "), chat.submit("/help me");
    auto& inv = w.play.inventory;
    inv.open(4, "generic_9x3");
    inv.slot(0) = newItemStack("minecraft:stone", 5);
    auto chest = containerScreen(w.host);
    chest->layout(640,360);
    chest->slot(0,3,false), chest->slot(1,1,false);
    chest->draw(w.g,1,2,.5f);
    chest->key({41,27});
    ChatScreen editor(w.host,chat,w.feed.hud,"/help");
    editor.layout(640,360), editor.draw(w.g,0,0,0.f);
    for (const auto& e : w.g.elements()) {
        drawing.i32(e.stratum).i32(e.layer).utf(e.kind);
        drawing.i32(e.bounds.x).i32(e.bounds.y).i32(e.bounds.w).i32(e.bounds.h);
    }
    SoundEngine engine(samples());
    engine.onSubtitle = [&](const SoundPlayback& p, const SoundPosition&) { sounds.utf(*p.sound.subtitle); };
    for (int i=0; i<4; ++i) {
        SoundRequest r;
        r.id = i%2 ? "chime" : "tone", r.position = {1,2,3};
        r.volume = float(i+1)/4, r.pitch = .75f, r.relative = i==1, r.looping = i==2;
        engine.play(r, i==3 ? 1 : 0);
    }
    engine.tick();
    for (const auto& p : engine.takeStarts()) {
        sounds.utf(p.id).utf(p.sound.file).u8(int(p.source)).f32(p.gain).f32(p.pitch).f32(p.maxDistance).f32(p.subtitleRange);
        for (const auto x : p.position) sounds.f32(x);
        sounds.boolean(p.relative).boolean(p.loop).boolean(p.paused);
    }
    const auto sum = [](const Writer& data) {
        std::uint64_t n = 14695981039346656037ull;
        for (auto byte : data.data) n = (n ^ byte) * 1099511628211ull;
        return n;
    };
    std::printf("baseline %d %llu %llu %llu (%zu %zu %zu bytes)\n", MC, sum(packets), sum(sounds), sum(drawing),
        packets.data.size(), sounds.data.size(), drawing.data.size());
    check(sum(packets)==16441832672504255241ull, "before와 같은 패킷");
    check(sum(sounds)==1899202090112080266ull, "before와 같은 소리");
    check(sum(drawing)==11324976158974002120ull, "before와 같은 그리기 명령");
}

static void dependencies() {
    const auto dir = kRoot/"dependencies";
    const auto add = [&](const char* id, const std::string& list, const std::string& code = "return") {
        put(dir/id/"addon.json", "{\"api\":1,\"name\":\"" + std::string(id) + "\",\"id\":\"" + id + "\",\"needs\":" + list + "}");
        put(dir/id/"main.lua", code);
    };
    add("aaa", R"(["zzz"])", "loaded=share.call('zzz','ready') lib=require('zzz:sub.file')");
    add("zzz", "[]", "share.offer('ready',function() return true end)");
    put(dir/"zzz/sub/file.lua", "runs=(runs or 0)+1 return function() return require('inside') end");
    put(dir/"zzz/inside.lua", "return 23");
    put(dir/"aaa/inside.lua", "return 41");
    put(dir/"aaa/cycle.lua", "return require('cycle')");
    add("disabled","[]");
    add("circle1",R"(["circle2"])");
    add("circle2",R"(["circle1"])");
    add("child",R"(["circle1"])");
    add("missing",R"(["nothing"])");
    add("invalid",R"(["../bad"])");
    add("many",R"(["a","b","c","d","e","f","g","h","i","j","k","l","m","n","o","p","q"])");
    add("bad","false");
    add("refused",R"(["bad"])");
    auto problems = [&](const std::set<std::string>& off) {
        std::map<std::string,std::string> out;
        for (const auto& p : addons::packages(dir, MC_NAME, off)) out[p->addon.id] = p->problem;
        return out;
    };
    const auto ok = problems({});
    check(ok.at("aaa").empty() && ok.at("zzz").empty() && problems({"zzz"})["aaa"].find("zzz") != std::string::npos &&
          problems({})["aaa"].empty(), "needs 끄고 다시 켜기");
    for (const char* id : {"circle1","circle2","child","missing","invalid","many","bad","refused"})
        check(!ok.at(id).empty(), std::string("needs 거절: ") + id);
    addons::load(dir, {"disabled"});
    std::string order;
    for (auto* a : addons::active()) if (ok.count(a->id)) order += a->id;
    check(order == "zzzaaa", "needs 먼저 시작, 거절된 것은 실행하지 않음");
}

static void sharing(lua::Script& a, lua::Script& z) {
    check(ask(a,R"lua(
      return loaded and lib()==23 and lib==require("zzz:sub.file") and runs==1 and require("inside")==41
        and not pcall(require, "disabled:inside") and not pcall(require, "zzz:../inside")
        and not pcall(require, "cycle") and not pcall(require, "bad:x:y") and not pcall(require, 1)
    )lua")=="true" && ask(z,"return runs==nil")=="true", "다른 꾸러미의 require, 같은 이름과 캐시, 호출자의 상태");
    ask(z,R"lua(
      share.offer("copy",function(data,flag,n,empty)
        assert(flag and n==math.maxinteger and empty==nil)
        data[1].x=99 kept=data
        return data,nil,false,1.25,"x\0y",n
      end)
      share.offer("bad",function() error("problem") end)
      share.offer("table",function() return {bad=function() end} end)
      share.offer("again",function() return share.call("aaa","back") end)
    )lua");
    check(ask(a,R"lua(
      local t={{x=1}}
      local v,empty,flag,x,y,n=share.call("zzz","copy",t,true,math.maxinteger,nil)
      assert(v[1].x==99 and t[1].x==1 and empty==nil and flag==false)
      v[1].x=0
      return x==1.25 and y=="x\0y" and n==math.maxinteger
    )lua")=="true" && ask(z,"return kept[1].x")=="99", "share.call 표 복사와 여러 반환값, 정수, 이진 문자열");
    check(ask(a,R"lua(
      share.offer("back",function() end)
      local circle={} circle.x=circle
      return not pcall(share.offer,"",function() end) and not pcall(share.offer,"offer",3)
        and not pcall(share.call,3,"x") and not pcall(share.call,"zzz",nil)
        and not pcall(share.call,"zzz","copy",0/0) and not pcall(share.call,"zzz","copy",math.huge)
        and not pcall(share.call,"zzz","copy",circle) and not pcall(share.call,"zzz","copy",{[2]="bad"})
        and not pcall(share.call,"zzz","copy",string.rep("x",4194305))
        and not pcall(share.call,"zzz","table") and not pcall(share.call,"zzz","again")
        and share.call("missing","x")==nil and share.call("zzz","x")==nil
    )lua")=="true", "share 잘못된 값, 순환, 크기 한도와 없는 함수");
    ask(a,"share.call('zzz','bad')");
    check(a.errors==1 && z.errors==0,"공유 함수의 오류는 호출한 쪽에만");
    ask(z,"share.offer('copy',nil)");
    check(ask(a,"return share.call('zzz','copy')==nil")=="true","공유 철회");
    ask(z,"share.offer('bounce',function() return share.call('aaa','back') end)");
    ask(a,"client.on('stop',function() local ok,e=pcall(share.call,'zzz','bounce') stopped=not ok and e:find('stopping')~=nil end)");
    a.stop(false);
    check(ask(a,"return stopped")=="true","멈추는 상태로 들어오는 호출 거절");
    a.stopped=false;
}

static void commandHooks(Desktop& d, lua::Script& a, lua::Script& z, addons::Link& link) {
    auto& w = d.w;
    ChatSession session(w.host);
    w.host.say = [&](std::string_view text) { return session.submitTyped(text); };
    std::vector<std::string> sent;
    session.sender = [&](std::string_view text, bool command) { sent.emplace_back((command?"/":"")+std::string(text)); };
    bool built = false;
    w.host.clientCommands["builtin"] = [&] { built=true; };
    ask(z,R"lua(
      client.command("arrange",{run=function() ran=true end})
      client.on("chat_send",function(t,cmd) last=t if t=="changed" then return "finished" end end)
    )lua");
    check(ask(a,R"lua(
      local run=function(words,text) ran=text first=words[1] end
      client.command("builtin",{run=run})
      client.command("arrange",{run=run})
      client.command("tools",{help="some tools",usage="<item>",run=run,complete=function(words,i)
        calls=(calls or 0)+1 at=i
        return {"name","count","type"}
      end})
      client.on("chat_send",function(t,cmd)
        sends=(sends or 0)+1 command=cmd
        if t=="replace" then return "changed" end
        if t=="cancel" then return false end
        if t=="new" then return string.rep("a",300) end
        if t=="oops" then error("sender") end
      end)
      return not pcall(client.command,"a:b",{}) and not pcall(client.command,123,nil)
        and not pcall(client.command,"A",{}) and not pcall(client.command,"",nil)
        and not pcall(client.command,("x"):rep(33),nil) and not pcall(client.command,"oops",{})
        and not pcall(client.command,"oops",{run=run,help=4}) and not pcall(client.command,"oops",{run=run,complete=false})
        and not pcall(client.command,"login",{run=run})
    )lua")=="true","명령 이름과 인자");
    check(session.submit("/arrange") && ask(z,"return ran")=="true" && session.submit("/aaa:arrange first second") &&
          ask(a,"return first..':'..ran")=="first:first second" && session.submit("/builtin") && built && session.submit("/aaa:builtin long") &&
          ask(a,"return ran")=="long" && sent.empty() && session.history.size()==4, "먼저 등록한 이름, 본체 우선, 긴 이름, 보낸 기록");
    auto& cmd=session.commands;
    cmd.update(w.host,"/too");
    check(cmd.result.suggestions.size()==1 && cmd.result.suggestions.front().text=="tools" &&
          cmd.result.suggestions.front().tooltip && cmd.result.suggestions.front().tooltip->text=="some tools", "명령 제안과 설명");
    cmd.update(w.host,"/tools");
    check(cmd.result.parsed==6 && !cmd.result.usage.empty() && cmd.result.usage.front().text=="<item>", "명령 색과 사용법");
    cmd.update(w.host,"/tools n"), cmd.update(w.host,"/tools n");
    check(cmd.result.suggestions.size()==1 && cmd.result.suggestions.front().text=="name" && cmd.result.start==7 &&
          ask(a,"return calls==1 and at==1")=="true", "글이나 커서가 바뀔 때만 완성");
    cmd.update(w.host,"/tools n",7);
    check(ask(a,"return calls")=="2" && cmd.result.suggestions.size()==3,"커서 이동");
    ChatScreen chat(w.host,session,w.feed.hud);
    chat.layout(640,360), chat.insertText("/too",true), chat.key({43,9});
    check(chat.editor().value()=="/tools" && chat.editor().suggestion==" <item>", "Tab으로 이름을 채운 뒤 사용법");
    chat.insertText("/tools c",true), chat.key({43,9});
    check(chat.editor().value()=="/tools count","채팅창 Tab으로 완성");
    ask(a,"calls=0");
    chat.key({80,1073741904}), chat.tick(), chat.tick();
    check(ask(a,"return calls")=="1" && chat.editor().cursor()==11, "채팅창에서 커서만 움직였을 때 완성");
    // "suggest": 게임의 제안 뒤에 붙이고, 바꾸는 자리가 다르면 넓혀 맞춘다
    ask(a,R"lua(
      heard={}
      client.on("suggest",function(t)
        heard[#heard+1]=t
        local from=t:match("%[()[%w_]*$")
        if from then return {from=from,items={{text="damage=",tooltip="Wear"},"damage_resistant=","other=",("d"):rep(65)}} end
        if t=="/tools n" then return {from=2,items={"tools now","tools name"}} end
        if t=="/bad" then return {from=9,items={}} end
        if t=="/part" then return {from=2,items={"part1",{}}} end
      end)
    )lua");
    const auto tabs=[&](const char* text) {
        chat.insertText(text,true);
        std::string all;
        for (int i=0;i<3;++i) chat.key({43,9}), all+=chat.editor().value()+"|";
        return all;
    };
    check(tabs("/give @s 검[dam")=="/give @s 검[damage=|/give @s 검[damage_resistant=|/give @s 검[damage=|","모르는 명령의 인자에 더하기: "+tabs("/give @s 검[dam"));
    check(ask(a,"return heard[1]=='/give @s 검[dam' and #heard==2")=="true","같은 글에는 한 번");
    check(tabs("/tools n")=="/tools name|/tools now|/tools name|","게임의 제안 뒤에, 겹치면 하나로: "+tabs("/tools n"));
    ask(a,"client.on('suggest',function(t) if t=='/tools n' then return {from=8,first=true,items={'nz','name','ny'}} end end)");
    {
        chat.insertText("/tools n",true);
        std::string all;
        for (int i=0;i<4;++i) chat.key({43,9}), all+=chat.editor().value()+"|";
        check(all=="/tools nz|/tools name|/tools ny|/tools now|","first: 적은 차례로 맨 앞에, 이미 있던 것은 옮긴다: "+all);
    }
    ask(a,"heard={}");
    const int before34=a.errors;
    for (const char* text : {"hello [d","/login [secret","/x:L [s","//register [s"}) chat.insertText(text,true);
    check(ask(a,"return #heard")=="0" && a.errors==before34,"평소의 말과 로그인 명령은 넘기지 않는다");
    chat.insertText("/bad",true);
    check(a.errors==before34+1,"from 이 글 밖이면 오류");
    chat.insertText("/part",true);
    check(!chat.suggestionsVisible() && a.errors==before34+2,"도중에 틀리면 하나도 넣지 않는다");
    a.errors=before34;  // 열 번이면 꺼진다. 뒤의 시험이 셀 몫을 남긴다
    chat.insertText("",true);
    session.runCommand("/tools server");
    check(ask(a,"return ran")=="long","서버가 보낸 클릭은 애드온 명령을 실행하지 않음");
    const auto n=session.history.size();
    ask(a,"sends=0 assert(chat.send('/tools local'))");
    link.tick();
    check(ask(a,"return ran=='local' and sends==0")=="true" && session.history.size()==n && sent.empty(), "client.chat으로 명령, 기록과 send는 건드리지 않음");
    check(session.submit("replace") && sent.back()=="finished" && !session.submit("cancel") &&
          sent.size()==1 && ask(z,"return last")=="cancel", "id 순서대로 바꾸고 거절 후에도 모두 부름");
    check(session.submit("/new") && sent.back().size()==256 && ask(a,"return command")=="true","명령 교체 후 글자 제한");
    check(session.submit("oops") && sent.back()=="oops", "send 오류는 원문 전송");
    ask(a,"client.command('once',{run=function() end}) client.on('chat_send',function(t) if t=='once' then client.command('once',nil) end end)");
    const auto before=sent.size();
    check(!session.submit("/once") && sent.size()==before,"보내는 도중 없앤 로컬 명령도 서버에 보내지 않음");
    ask(a,"sends=0");
    bool secret=true;
    for (std::string id : {"login","l","log","register","reg","changepassword","changepass","cp","unregister","unreg",
                           "auth","authme","2fa","totp","email","recovery","captcha","pin","premium","password"}) {
        for (int casing=0;casing<3;++casing) {
            for (std::size_t i=0;i<id.size();++i) if (id[i]>='a' && id[i]<='z' && (casing==2 || (casing==1 && i%2==0))) id[i]-=32;
            for (const auto* prefix : {"/","/abc:","/X:Y:","//"}) {
                const auto text=prefix+id+" private";
                secret &= session.submit(text) && sent.back()==text;
                cmd.update(w.host,text);
            }
        }
    }
    check(secret && ask(a,"return sends")=="0" && ask(z,"return last")=="once", "모든 로그인 명령, 대소문자와 이름공간은 들리지 않음");
    ask(a,R"lua(
      client.command("broken",{run=function() error("broken run") end,complete=function() error("broken completion") end})
      client.command("long",{run=function() end,complete=function()
        local a={} for i=1,150 do a[i]=tostring(i) end a[1]=string.rep("a",65) return a
      end})
    )lua");
    const auto errors=a.errors;
    cmd.update(w.host,"/broken ");
    const auto lines=a.owner.shows.size();
    session.submit("/broken");
    check(a.errors==errors+2 && a.owner.shows.size()==lines+1, "완성 및 실행 오류와 한 줄 알림");
    cmd.update(w.host,"/long ");
    check(cmd.result.suggestions.size()==99, "완성 100개와 64자 제한");
    ask(z,"client.command('arrange',nil)");
    check(session.submit("/arrange fallback") && ask(a,"return ran")=="fallback","명령을 거두면 짧은 이름 복구");
    check(ask(z,R"lua(
      for i=1,64 do client.command("c"..i,{run=function() end}) end
      local ok=pcall(client.command,"last",{run=function() end})
      for i=1,64 do client.command("c"..i,nil) end
      return not ok
    )lua")=="true","애드온마다 명령 64개");
    built=false;
    w.host.open(menus::pause(w.host));
    check(!session.submitTyped("/builtin") && !built && d.now->pauseMenu(),"자동 명령으로 일시정지를 덮지 못함");
    w.host.open(nullptr);
    w.host.escaped=true;
    check(!session.submitTyped("/builtin") && !built,"Escape 직후 자동으로 설정을 열지 못함");
    w.host.escaped=false;
    w.host.clientCommands.erase("builtin"), w.host.say={};
}

static void inputHooks(Desktop& d, lua::Script& a, lua::Script& z) {
    auto& w=d.w;
    auto& keys=w.options.keys;
    check(ask(a,R"lua(
      local p=particles
      return not pcall(p.show,"",true) and not pcall(p.show,"*",0) and not pcall(p.show,"x:..",true)
        and not pcall(p.scale,"*",0/0) and not pcall(p.scale,"*",1e300) and not pcall(p.scale,"*",0.09)
        and not pcall(p.scale,1,1) and not pcall(p.scale,"*",4.1) and not pcall(p.scale,"*")
        and not pcall(screen.hovered,1) and not pcall(screen.position,0/0) and not pcall(screen.position,1e100)
        and not pcall(screen.cursor,1) and not screen.cursor() and not screen.position(1) and not screen.hovered()
    )lua")=="true","입자 규칙과 화면 조회의 잘못된 인자");
    ask(a,R"lua(
      pressed=0
      client.on("control",function(id,down)
        pressed=pressed+1
        if id=="key.drop" then return false end
        if id=="key.attack" and down then error("press") end
      end)
      particles.scale("*",1.5)
      particles.show("minecraft:smoke",false)
    )lua");
    ask(z,R"lua(
      presses=0
      client.on("control",function() presses=presses+1 end)
      particles.scale("flame",2)
      particles.show("smoke",true)
    )lua");
    using C=addons::Controls;
    const int drop=keys[keys.find("key.drop")].key;
    check(keys.intercept(drop,true,false,true) && keys.intercept(drop,true,true,true) && keys.intercept(drop,false,false,true) &&
          !keys.intercept(41,true,false,true) && !keys.intercept(5000,true,false,true) && !keys.intercept(drop,true,false,false) &&
          ask(a,"return pressed")=="1" && ask(z,"return presses")=="1", "거절한 키의 반복과 해제, 미지정 키, 화면과 Escape");
    {
        int own=-1;
        for (int i=0; i<keys.size() && own<0; ++i) if (!keys[i].name.compare(0,10,"key.addon.")) own=i;
        check(own>=0, "애드온의 키가 있다");
        if (own<0) return;
        const int before=keys[own].key, dropKey=keys.find("key.drop");
        keys.bind(own,drop);
        const bool first=keys.intercept(drop,true,false,true), heard=keys.isDown(own) && !keys.isDown(dropKey);
        std::vector<char> board(512);
        board[std::size_t(drop)]=1, keys.setAll(reinterpret_cast<const bool*>(board.data()),512);  // 화면이 닫힐 때
        check(keys.isDown(own) && !keys.isDown(dropKey), "막은 키를 누른 채 화면이 닫혀도 애드온의 키는 눌린 채다");
        const bool second=keys.intercept(drop,false,false,true);
        check(first && heard && second && !keys.isDown(own) && keys.consumeClick(own) && !keys.consumeClick(own) && !keys.consumeClick(dropKey), "게임의 조작을 막아도 같은 단추에 묶인 애드온의 키는 듣는다");
        keys.bind(own,before);
        ask(a,"pressed=1"), ask(z,"presses=1");
    }
    check(!keys.intercept(-1,true,false,true) && !keys.intercept(-1,false,false,true) && ask(z,"return presses")=="3",
          "공격키 오류 뒤에도 전파 및 해제");
    ask(z,"input.press('drop')");
    check(keys.consumeClick(keys.find("key.drop")) && ask(a,"return pressed")=="3", "직접 누른 동작은 보고하지 않음");
    check(C::particle && C::particle("flame")==3 && !C::particle("smoke"), "입자 전체 및 이름 규칙 합성");
    ParticleEngine normal(7), changed(7);
    Particle p;
    p.type="minecraft:flame";
    { C::Action own; normal.create(p,{}); }
    changed.create(p,{});
    p.type="minecraft:smoke";
    check(!changed.create(p,{}), "숨긴 입자는 만들어지지 않음");
    ask(a,"particles.scale('*',nil) particles.show('smoke',nil)");
    ask(z,"particles.scale('flame',nil)");
    normal.tick(), changed.tick();
    float small=0,big=0;
    normal.visit([&](const auto& one){small=one.size;});
    changed.visit([&](const auto& one){big=one.size;});
    check(!C::particle && small>0 && big==small*3,"규칙을 돌려줘도 이미 만든 입자 크기 유지");

    ask(a,R"lua(
      sounds=0
      client.on("sound",function(info)
        sounds=sounds+1
        if info.id=="minecraft:stop" then return false end
        if info.id=="minecraft:bad" then return {volume=0/0} end
        if info.id=="minecraft:err" then error("sound") end
        return {id="minecraft:chime",volume=.3,pitch=.8}
      end)
      client.on("sound",function(info) seen=info.volume end)
    )lua");
    ask(z,R"lua(
      sounds=0
      client.on("sound",function(info)
        sounds=sounds+1
        lastSound=info
        if info.id=="minecraft:chime" then return {pitch=1.5} end
      end)
    )lua");
    SoundEngine engine(samples());
    int captions=0;
    engine.onSubtitle=[&](const SoundPlayback&,const auto&){ ++captions; };
    SoundRequest r;
    r.source=SoundSource::PLAYERS, r.position={2,3,4}, r.id="tone", r.looping=true, r.loopDelay=1;
    const auto handle=engine.play(r);
    const auto played=engine.playing(handle);
    check(played && played->id=="minecraft:chime" && played->gain==.3f && played->pitch==1.5f &&
          ask(z,"return lastSound.category=='players' and lastSound.z==4 and not lastSound.relative")=="true" &&
          ask(a,"return math.abs(seen-.3)<.0001")=="true","소리와 순서대로 바뀐 크기, 높이, 위치");
    engine.finish(handle);
    for (int i=0;i<24;i++) engine.tick();
    check(ask(z,"return sounds")=="1","반복 소리는 시작에 한 번만");
    r.id="stop";
    const auto old=captions;
    check(!engine.play(r) && old==captions && ask(z,"return sounds")=="2","막은 소리는 자막도 없이");
    const auto errors=a.errors;
    for (const char* id : {"minecraft:err","minecraft:bad"}) {
        r.id=id;
        check(C::sound(r) && r.id==id && r.volume==1,"소리 처리기 오류는 원래 소리");
    }
    check(a.errors==errors+2,"소리 오류 두 번");
    w.heard=&engine;
    ask(a,"mine=sound.play('minecraft:tone')");
    w.heard=&w.audio;
    check(ask(a,"return mine~=nil")=="true" && ask(z,"return sounds")=="4","직접 낸 소리는 들려주지 않음");
    const auto start=lua::Clock::now();
    r.id="minecraft:tone";
    for (int i=0;i<10000;i++) C::sound(r);
    std::printf("timing sound x 10000 %.3f ms\n",std::chrono::duration<double,std::milli>(lua::Clock::now()-start).count());
    check(ask(z,"return sounds")=="10004","소리 만 번");
}

static void overlayHooks(Desktop& d, lua::Script& a, lua::Script& z) {
    auto& w=d.w;
    auto& inv=w.play.inventory;
    using C=addons::Controls;
    std::vector<int> sent;
    w.host.send=[&](int id,const Writer&){sent.push_back(id);};
    w.host.millis=[] { return 1234; };
    ask(a,R"lua(
      opened,closed,drawn,clicked,slots=0,0,0,0,0
      for _,e in ipairs{"screen","closed","press","slot","sound","send"} do assert(not pcall(client.on,e,false)) end
      client.on("screen",function(info,s)
        opened=opened+1
        old,button=button,s:button{x=2,y=2,w=70,text="Button",on=function() clicked=clicked+1 if pausing then sub=screen.open{title="Sub"} end end}
        assert(not pcall(s.draw,s,1) and not pcall(s.close,s) and not pcall(s.layout,s))
        s:field{x=2,y=30,on=function(text) edit=text end}
        s:toggle{x=2,y=54}
        s:choice{x=2,y=78,options={"a","b"}}
        s:slider{x=2,y=102}
        s:list{x=2,y=126,w=80,h=32,count=1,draw=function(g) rows=true end}
        s:draw(function(g,x,y) g:fill(1,1,2,2,0xff0000) drawn=drawn+1 end)
        meta=info
        return not refuse
      end)
      client.on("screen_closed",function(info) closed=closed+1 lastClosed=info.name end)
      client.on("slot",function(i,b,k)
        slots=slots+1 lastSlot={i,b,k}
        if fail then error("slot") end
        if not i or i==1 or k=="drag" then return false end
      end)
    )lua");
    ask(z,R"lua(
      other=0
      client.on("screen",function(info,s)
        other=other+1
        if fault then s:button{x=110,y=2} error("layout") end
        s:draw(function() if drawFault then error("draw") end end)
      end)
      client.on("slot",function(i,b,k) action=k end)
      client.on("screen_closed",function() if fault then error("closed") end end)
    )lua");
    std::shared_ptr<Screen> layer;
    auto show=[&] { return C::screen(w.host,*d.now,d.now->panel(),layer); };
    auto close=[&] { if (layer) layer->closed(),layer->closed(),layer.reset(); w.host.open(nullptr); };
    inv.open(3,"generic_9x3");
    inv.slot(0)=newItemStack("minecraft:stone",6);
    w.host.open(containerScreen(w.host));
    check(show() && ask(a,"return meta.name=='container' and meta.type=='minecraft:generic_9x3' and meta.w>0 and meta.x>0")=="true",
          "상자 제목과 자리");
    if (!layer) return;
    layer->draw(w.g,4,4,0);
    check(layer->pressed({4,4,1}) && layer->released({4,4,1}) && !layer->pressed({130,20,1}) &&
          ask(a,"return rows and clicked==1 and drawn==1")=="true","모든 위젯, 그리기와 클릭 범위");
    layer->pressed({10,35,1}), layer->released({10,35,1});
    layer->key({8,'e'}), layer->typed('e'), layer->key({25,'v',{64}});
    check(layer->inputCaptured() && !layer->key({41,27}) && ask(a,"return edit")=="e" && !d.reads, "필드의 입력과 Escape");
    d.now->layout(610,350);
    check(show() && !layer->inputCaptured() && ask(a,"return opened==2 and closed==0 and not pcall(old.set,old,{})")=="true", "크기를 바꾸면 이전 위젯은 무효");
    sent.clear();
    check(d.now->slot(0,1,false) && inv.slot(0).count==6 && inv.carried().empty() && sent.empty() &&
          ask(z,"return action")=="click", "칸 거절은 예측과 전송 전에");
    d.now->slot(0,1,true);
    check(ask(z,"return action")=="shift" && sent.empty(),"Shift 거절");
    for (const auto& [kind,action] : std::vector<std::pair<std::string,int>>{{"drop",Inventory::Throw},{"swap",Inventory::Swap},{"clone",Inventory::Clone},{"collect",Inventory::PickupAll},{"drag",Inventory::QuickCraft}})
        check(!C::slot(0,0,action) && ask(z,"return action")==kind,"칸 동작 "+kind);
    check(!C::slot(0,40,Inventory::Swap) && ask(a,"return lastSlot[2]")=="0" &&
          !C::slot(0,8,Inventory::Swap) && ask(a,"return lastSlot[2]")=="9" &&
          !C::slot(-999,0,Inventory::Pickup) && ask(a,"return lastSlot[1]==nil")=="true","왼손, 단축칸, 바깥");
    check(ask(a,"local n=slots return screen.click(1) and screen.cursor().count==6 and screen.click(1) and slots==n")=="true" &&
          sent.size()==2 && inv.carried().empty(), "직접 누른 칸은 다시 보고하지 않음");
    sent.clear();
    auto mouse = [&](int i) {
        const auto b=d.now->slotBox(i).value();
        return MousePress{double(b.x+5),double(b.y+5),1};
    };
    inv.carried()=newItemStack("minecraft:stone",8);
    ask(a,"slots=0");
    d.now->pressed(mouse(1)), d.now->dragged(mouse(1),1,0), d.now->dragged(mouse(2),18,0), d.now->released(mouse(2));
    check(sent.empty() && inv.carried().count==8 && inv.slot(1).empty() && inv.slot(2).empty() &&
          ask(a,"return slots==2 and lastSlot[1]==3 and lastSlot[3]=='drag'")=="true","여러 칸에 나누기 거절은 묶음의 첫 패킷 전");
    inv.carried()={};
    ask(a,"fail=true");
    check(C::slot(0,0,Inventory::Pickup),"칸 오류 뒤에는 원래 동작");
    ask(a,"fail=false");
    ask(z,"fault=true");
    d.now->layout(640,360), show();
    check(z.errors==1 && !layer->pressed({112,4,1}), "틀린 배치의 위젯은 치움");
    close();
    check(z.errors==2 && ask(a,"return closed==1 and lastClosed=='container' and not pcall(button.set,button,{})")=="true","여러 번 닫아도 한 번, 닫기 오류 격리");
    ask(z,"fault=false drawFault=true");
    ask(a,"refuse=true");
    w.host.open(containerScreen(w.host));
    check(!show(),"서버 상자 거절");
    layer.reset();
    d.now->refused();
    check(!d.now && !inv.containerId() && sent.back()==packets::play_out::CONTAINER_CLOSE && ask(a,"return closed")=="1","거절한 상자는 닫기 패킷만");
    w.host.open(menus::pause(w.host));
    check(show() && d.now->pauseMenu() && !layer->pressed({320,130,1}), "일시정지와 나가는 길은 막을 수 없음");
    layer->draw(w.g,0,0,0);
    check(z.errors==3,"그리기 오류 격리");
    ask(a,"pausing=true");
    layer->pressed({10,10,1}), layer->released({10,10,1});
    check(ask(a,"pausing=nil return sub~=nil")=="true" && d.now && !d.now->pauseMenu(),"일시정지에 붙인 단추로 제 화면 열기");
    w.host.open(nullptr);
    w.host.open(menus::pause(w.host)), show();
    close();
    w.host.open(menus::death(w.host,{},0));
    check(show() && ask(a,"return meta.name")=="death","죽음 화면은 막을 수 없음");
    close();
    ask(z,"drawFault=false");
    ask(a,"refuse=false");
    w.host.open(containerScreen(w.host));
    sent.clear();
    check(show() && ask(a,"return meta.name=='creative'")=="true" && d.now->slot(0,1,false) &&
          inv.carried().empty() && sent.empty(), "크리에이티브 칸을 누르기 전에 거절");
    close();
    w.game.gameMode=0;
    w.host.open(containerScreen(w.host));
    check(show() && ask(a,"local _,_,bag=screen.position(10) local _,_,bar=screen.position(37) return meta.name=='inventory' and bag==10 and bar==1")=="true",
          "인벤토리와 단축칸 번호");
    close();
    w.host.send={};
}

static void extraWidgets(Desktop& d, lua::Script& a, lua::Script& b) {
    auto& w=d.w;
    auto& keys=w.options.keys;
    const int forward=keys.find("key.forward"), hot=keys.find("key.addon.kit.hot"), other=keys.find("key.addon.hello.toggle");
    check(forward>=0 && hot>=0 && other>=0, "게임과 두 애드온의 조작");
    if (forward<0 || hot<0 || other<0) return;
    const int code=keys[forward].key, original=keys[hot].defaultKey;
    check(ask(a,R"lua(
        return not pcall(key.down,"key.fake") and not pcall(key.down,"key.addon.hello.toggle")
            and not pcall(key.down,false) and not pcall(key.down,"key.jump",nil) and not pcall(key.reset,"key.forward")
            and not pcall(key.reset,"key.addon.hello.toggle") and not pcall(key.reset,"hot",0)
            and not pcall(key.reset,0/0) and not pcall(player.attack_charge,1) and not pcall(screen.close,{})
            and not pcall(client.copy,"script") and not screen.close()
    )lua")=="true","남의 키와 잘못된 인수, 화면과 입력이 없을 때");
    ask(b,"input.hold('forward',true)");
    check(keys.isDown(forward) && ask(a,"return key.down('key.forward')")=="false" &&
        ask(b,"return key.down('key.forward')")=="false","다른 애드온과 자신이 누른 키는 제외");
    keys.set(code,true);
    check(ask(a,"return key.down('key.forward')")=="true","애드온과 사람이 함께 누른 키");
    keys.set(code,false);
    check(keys.isDown(forward) && ask(a,"return key.down('key.forward')")=="false","사람이 먼저 뗌");
    ask(b,"input.hold('forward',false)");
    const int sprint=keys.find("key.sprint");
    if (sprint>=0) {
        bool pressed=true;
        w.host.playerDown=[&](int k) { return k==keys[sprint].key && pressed; };
        keys.setToggle(sprint,true);
        keys.set(keys[sprint].key,true);
        bool down=ask(a,"return key.down('key.sprint')")=="true";
        keys.set(keys[sprint].key,false);
        pressed=false;
        check(down && keys.isDown(sprint) && ask(a,"return key.down('key.sprint')")=="false","달리기 전환과 누르고 있는 키 구분");
        keys.resetToggleKeys(),keys.setToggle(sprint,false);
        w.host.playerDown={};
    }
    int polls=0;
    w.host.playerDown=[&](int k) { ++polls; return k==-1; };
    check(ask(b,"return key.down('key.attack') and not key.down('key.forward')")=="true" && polls==2,"실제 마우스와 키보드 조회");
    auto& me=*w.game.entities.find(1);
    me.attributes["minecraft:attack_speed"]=2.5;
    check(ask(a,"local f,t=player.attack_charge() return t==8 and f==math.min(1,"+std::to_string(w.play.attackTicks())+"/8)")=="true",
        "공격 속성에 따른 조준점 게이지");
    w.game.gameMode=3;
    check(ask(a,"return player.attack_charge()==nil")=="true","관전자의 공격");
    w.game.gameMode=1;
    me.attributes["minecraft:attack_speed"]=0;
    check(ask(a,"return player.attack_charge()==nil")=="true","공격 속도가 0");
    me.attributes.erase("minecraft:attack_speed");
    int saves=0;
    const auto path=(w.place.home/"options.txt").u8string();
    w.host.saveControls=[&] { if (w.options.save(path)) ++saves; };
    check(ask(a,R"lua(
        page=screen.open{
            layout=function(s)
                bad=not pcall(s.key,s,{key="key.forward"}) and not pcall(s.key,s,{key="toggle"})
                    and not pcall(s.key,s,{key="key.addon.hello.toggle"}) and not pcall(s.key,s,{})
                    and not pcall(s.text,s,{max=0/0}) and not pcall(s.text,s,{lines=0})
                    and not pcall(s.text,s,{w=1e100}) and not pcall(s.text,s,{text=false})
                field=s:textarea{x=10,y=10,w=180,h=40,max=64,lines=6,hint="Words",on=function(t) value=t end}
                small=s:textarea{x=240,y=10,w=120,h=40,max=3,lines=1,on=function(t) short=t end}
                pick=s:keybind{x=10,y=60,w=100,key="hot",on=function(k) picked=k client.copy(k) end}
                s:button{x=120,y=60,on=function()
                    assert(not pcall(client.copy,{}) and not pcall(client.copy,0/0))
                    client.copy("button")
                end}
                s:list{x=10,y=90,h=32,count=1,draw=function() end,on=function(i) client.copy("row"..i) end}
            end,
            draw=function() safe=not pcall(client.copy,"draw") end,
            click=function() client.copy("click") end,
            key=function(name,down) if down then client.copy(name) end end,
            release=function() released=not pcall(client.copy,"release") end
        }
        return page~=nil
    )lua")=="true" && d.now && ask(a,"return bad and not screen.close()")=="true","여러 줄과 키 선택 위젯, 자기 화면 닫기 구분");
    if (!d.now) { w.host.saveControls={}, w.host.playerDown={}; return; }
    keys.set(code,true);
    check(ask(a,"return not key.down('key.attack')")=="true" && ask(b,"return not key.down('key.forward')")=="true" && polls==2,"화면에서 조작을 읽지 않음");
    w.host.playerDown={};
    keys.set(code,false);
    d.draw();
    d.now->key({4,'a'}),d.now->keyUp({4,'a'});
    d.click(460,225),d.click(160,68),d.click(20,98);
    check(w.copied==std::vector<std::string>{"a","click","button","row1"} &&
        ask(a,"return safe and released and not pcall(client.copy,'later')")=="true","키, 빈 곳, 버튼, 줄에서만 복사");
    d.click(20,20);
    d.now->preedit(Preedit{"ㅎ",1,0}),d.draw(),d.now->preedit({});
    d.now->typed(U'한'),d.now->key({40,13}),d.now->typed(U'글');
    check(d.now->textArea() && ask(a,R"(return value=="한\n글")")=="true","한글 조합, 줄 바꿈과 입력 영역");
    d.now->key({4,'a',{64}}),d.now->key({6,'c',{64}}),d.now->key({27,'x',{64}}),d.now->key({25,'v',{64}});
    check(d.reads==1 && !w.copied.empty() && w.copied.back()=="한\n글" && ask(a,"return value=='private'")=="true","여러 줄의 선택, 복사, 자르기, 붙이기");
    check(ask(a,R"lua(
        field:set{text="1\n2\n3\n4\n5\n6",tooltip="Many",active=false,visible=false}
        field:set{visible=true,active=true}
        pick:set{tooltip="Choose"}
        return value=="private" and not pcall(pick.set,pick,{text="fake"})
    )lua")=="true","위젯 고치기는 콜백을 부르지 않음");
    d.now->scrolled(45,30,0,-3),d.draw();
    d.click(255,25);
    d.now->typed('a'),d.now->typed('b'),d.now->typed('c'),d.now->typed('d');
    check(ask(a,"return short")=="abc","여러 줄의 글자 수 상한");
    ask(a,"small:set{text=''}");
    d.now->typed('a'),d.now->key({40,13}),d.now->typed('b');
    check(ask(a,"return short")=="ab","여러 줄의 줄 수 상한");
    d.click(24,68);
    check(d.now->choosingKey() && d.now->key({14,'k'}) && keys[hot].key==14 && ask(a,"return picked")=="k" &&
        w.copied.back()=="k" && saves==1,"키보드 선택과 저장");
    Options saved;
    check(saved.load(path) && saved.keys[hot].key==14 && saved.keys[other].key==original,"다시 읽은 조작에도 고른 키가 남음");
    d.click(24,68),d.click(400,200);
    check(keys[hot].key==-1 && ask(a,"return picked")=="mouse.left" && saves==2,"마우스 단추 선택");
    Button display(w.host,{0,0,90,20},{});
    display.showKey(hot,false);
    check(display.tooltip && display.tooltip->text=="controls.keybinds.duplicateKeybinds" && display.message.text=="[ ","조작과 같은 중복 표시");
    d.click(24,68),d.now->key({41,27});
    check(d.now && !keys[hot].key && ask(a,"return picked")=="unknown" && saves==3,"Escape 로 지정 해제");
    ask(a,"key.reset('hot') key.reset('hot')");
    d.draw();
    display.showKey(hot,false);
    check(!display.tooltip,"두 기본 키가 같으면 조작에서 중복으로 보지 않음");
    Options restored;
    check(saves==4 && restored.load(path) && restored.keys[hot].key==original &&
        keys[hot].key==original && keys[other].key==original && keys[forward].key==code,"겹치는 기본 키 복구와 다른 키 보존");
    w.host.open(nullptr);
    w.host.saveControls={};
    check(ask(a,"return not pcall(field.set,field,{text='x'}) and not pcall(pick.set,pick,{active=true})")=="true","끝난 화면의 두 위젯");
}

static void escapeMenu(Desktop& d, lua::Script& a) {
    auto& w=d.w;
    auto& inv=w.play.inventory;
    std::vector<std::pair<int,Bytes>> sent;
    auto send=w.host.send;
    w.host.send=[&](int id,const Writer& bytes) { sent.emplace_back(id,bytes.data); };
    auto openChest=[&] { inv.open(8,"generic_9x3"); w.host.open(containerScreen(w.host)); };
    openChest();
    d.now->key({41,27});
    const auto manual=std::exchange(sent,{});
    openChest();
    check(ask(a,"return screen.close() and not screen.close()")=="true" && !d.now && !inv.containerId() &&
        sent==manual && sent.size()==1 && sent.front().first==packets::play_out::CONTAINER_CLOSE && sent.front().second==Bytes{8},
        "상자 닫기 패킷 번호와 본문은 Escape 와 같음");
    w.host.open(menus::pause(w.host));
    check(ask(a,"return screen.close()")=="false" && d.now,"일시정지 보호");
    w.host.open(menus::death(w.host,{},0));
    check(ask(a,"return screen.close()")=="false" && d.now,"죽음 화면 보호");
    w.host.open(menus::disconnected(w.host,{},{}));
    check(ask(a,"return screen.close()")=="false" && d.now,"연결 끊김 보호");
    Nbt data, type, title, escape;
    type.type=title.type=Nbt::String;
    type.text="minecraft:notice", title.text="Notice";
    data.type=Nbt::Compound, escape.type=Nbt::Byte, escape.integer=0;
    data.fields={{"type",type},{"title",title},{"can_close_with_escape",escape}};
    w.host.open(dialogScreen(w.host,data));
    check(ask(a,"return screen.close()")=="false" && d.now,"필수 대화 상자 보호");
    data.fields.back().second.integer=1;
    w.host.open(dialogScreen(w.host,data));
    check(ask(a,"return screen.close()")=="true" && !d.now,"Escape 로 닫을 수 있는 대화 상자");
    w.host.open(nullptr);
    ask(a,R"lua(
        closed=0
        client.on("screen",function(info,s)
            protected=not screen.close()
            s:textarea{x=2,y=2,w=100,h=35,on=function(t)
                if broken then error("text") end
                written=t
            end}
            s:keybind{x=2,y=42,key="hot",on=function(k)
                if broken then error("binding") end
                client.copy(k)
            end}
            s:button{x=2,y=70,on=function() client.copy("close") done=screen.close() end}
        end)
        client.on("screen_closed",function(info)
            closed=closed+1
            closedSafe=not pcall(client.copy,"closed") and not screen.close()
        end)
    )lua");
    auto open=w.host.open;
    std::shared_ptr<Screen> extra;
    w.host.open=[&](std::unique_ptr<Screen> next) {
        if (auto old=std::exchange(extra,{})) old->closed();
        open(std::move(next));
    };
    openChest();
    check(addons::Controls::screen && addons::Controls::screen(w.host,*d.now,d.now->panel(),extra) && extra &&
        ask(a,"return protected")=="true","배치 중에는 닫지 않음");
    if (auto layer=extra) {
        layer->pressed({6,6,1}),layer->released({6,6,1}),layer->typed(U'집');
        check(layer->inputCaptured() && ask(a,"return written")=="집" && !layer->key({41,27}),"붙인 여러 줄 칸의 입력과 Escape");
        layer->pressed({6,48,1}),layer->released({6,48,1});
        check(layer->choosingKey() && layer->key({41,27}) && d.now && !w.copied.empty() && w.copied.back()=="unknown",
            "붙인 조작 버튼의 Escape 는 키만 지움");
        int errors=a.errors;
        ask(a,"broken=true");
        layer->pressed({6,6,1}),layer->released({6,6,1}),layer->typed('a');
        layer->pressed({6,48,1}),layer->released({6,48,1}),layer->key({14,'k'});
        check(a.errors==errors+2 && d.now && !a.off && ask(a,"return not pcall(client.copy,'later')")=="true","입력과 키 선택 오류 뒤에도 복사 권한 회수");
        ask(a,"broken=false key.reset('hot')");
        sent.clear();
        layer->pressed({6,76,1});
        check(sent==manual && !d.now && !extra && w.copied.back()=="close" &&
            ask(a,"return done and closed==1 and closedSafe")=="true","붙인 버튼에서 복사하고 닫기, closed 한 번");
    }
    w.host.open(nullptr);
    w.host.open=open,w.host.send=send;
}

static void arrival(Bench& w, lua::Script& a, addons::Link& link) {  // 로그인 패킷 때에는 화면과 월드가 아직 로비의 것이다
    link.event(addons::Leave);
    ask(a, "arrivals='' client.on('join',function() arrivals=arrivals..'join '..tostring(player.name()) end) client.on('tick',function() arrivals=arrivals..' tick' end)");
    const int me = std::exchange(w.game.playerId, 999);
    link.event(addons::Join);
    check(ask(a, "return arrivals") == "", "제 월드가 서기 전에는 join 을 알리지 않는다");
    w.game.playerId = me;
    link.tick();
    check(ask(a, "return arrivals") == "join Tester tick", "첫 틱에 앞서 알린다: " + ask(a, "return arrivals"));
    link.event(addons::Leave), link.event(addons::Join);
    check(ask(a, "return arrivals") == "join Tester tickjoin Tester", "제 월드가 서 있으면 바로: " + ask(a, "return arrivals"));
}

static void sights(Desktop& d, lua::Script& a, lua::Script& b) {  // 월드의 모습: 보이는 시각과 날씨, 손, 블록의 색, 세계에 놓는 블록과 아이템
    using C = addons::Controls;
    auto& w = d.w;
    auto& game = w.game;
    const auto view = [] { return C::lens ? C::lens(lua::seconds()).view : ViewTweaks{}; };
    const auto refuses = [&](const std::string& call, const std::string& why = "") {
        const auto said = ask(a, "local ok, err = pcall(function() " + call + " end) return ok and 'taken' or tostring(err)");
        check(said != "taken" && said != "!" && said.find(why) != said.npos, "거절: " + call + " -> " + said);
    };
    auto link = std::make_unique<addons::Link>(w.bridge());
    link->event(addons::Join);
    check(!C::lens, "쓰는 애드온이 없으면 고리도 없다");

    // 시각과 날씨
    for (const char* call : {"camera.time(-1)", "camera.time('noon')", "camera.time(0/0)", "camera.time(1e10)", "camera.weather('snow')", "camera.weather(1)"}) refuses(call);
    game.weather = {1, 0};
    ask(a, "camera.time(18000) camera.weather('clear')");
    check(view().time == std::int64_t(18000) && view().weather == 0 && ask(a, "return camera.time()..camera.weather()..world.weather()") == "18000clearrain" && ask(b, "return tostring(camera.time())..tostring(camera.weather())") == "nilnil", "보이는 것만 바뀌고 world.weather 는 진짜를 준다");
    ask(b, "camera.time(30000) camera.weather('thunder')");
    check(view().time == std::int64_t(30000) && view().weather == 2, "나중에 부른 것을 쓴다");
    ask(b, "camera.time(nil) camera.weather(nil)");
    check(view().time == std::int64_t(18000) && view().weather == 0, "물리면 앞의 것");
    {
        const auto text = [](Writer& to, const char* key, const char* value) { to.u8(Nbt::String).u16(int(std::strlen(key))).raw(key, std::strlen(key)).u16(int(std::strlen(value))).raw(value, std::strlen(value)); };
        const auto name = [](Writer& to, int type, const char* key) -> Writer& { return to.u8(type).u16(int(std::strlen(key))).raw(key, std::strlen(key)); };
        Registries reg("data/registries.tsv", nullptr);
        Writer clock, line, dim, biome;
        clock.utf("world_clock").varint(1).utf("overworld").boolean(true).u8(Nbt::Compound).u8(0);
        line.utf("timeline").varint(1).utf("day").boolean(true).u8(Nbt::Compound);
        text(line, "clock", "minecraft:overworld"), name(line, Nbt::Int, "period_ticks").i32(24000);
        name(line, Nbt::Compound, "tracks"), name(line, Nbt::Compound, "minecraft:visual/sun_angle"), name(line, Nbt::List, "keyframes").u8(Nbt::Compound).i32(2);
        for (const float at : {0.f, 1.f}) name(line, Nbt::Int, "ticks").i32(at ? 23999 : 0), name(line, Nbt::Float, "value").f32(at * 360).u8(0);
        line.u8(0).u8(0).u8(0);
        dim.utf("dimension_type").varint(1).utf("overworld").boolean(true).u8(Nbt::Compound), text(dim, "timelines", "minecraft:day"), dim.u8(0);
        biome.utf("worldgen/biome").varint(1).utf("plains").boolean(true).u8(Nbt::Compound).u8(0);
        for (const Writer* one : {&clock, &line, &dim, &biome}) reg.readRegistryData(Reader(one->data));
        Clocks clocks;
        Weather weather{1, 0};
        ViewTweaks tweaks;
        Environment env(reg, 0, true, clocks, weather, tweaks);
        const auto now = [&](const char* what) { env.tick(0, 64, 0, [](int, int, int) { return 0; }); return env.number(what, 1); };
        clocks.setTime(Reader(Writer().i64(5).varint(1).varint(reg.id("minecraft:world_clock", "overworld")).u8(0xf0).u8(0x2e).f32(0).f32(1).data));  // 6000
        const float real = now("visual/sun_angle"), wet = now("visual/sky_light_factor");
        tweaks.time = 18000, tweaks.weather = 0;
        const float shown = now("visual/sun_angle"), clear = now("visual/sky_light_factor");
        tweaks.weather = 2;
        const float dark = now("visual/sky_light_factor");
        check(std::abs(real - 90) < .1f && std::abs(shown - 270) < .1f && clear == 1 && wet < clear && dark < wet && clocks.total(reg.id("minecraft:world_clock", "overworld")) == 6000, "해와 빛은 보이는 시각과 날씨를, 시계는 진짜를");
    }
    ask(a, "camera.time(nil) camera.weather(nil) camera.show('fire',false)");
    check(view().hidden[ViewTweaks::Fire] && !view().hidden[ViewTweaks::Sky], "눈앞의 불꽃만 감춘다");
    ask(a, "camera.show('fire',true)"), view();
    check(!C::lens, "모두 물리면 고리가 없다");

    // 손
    refuses("camera.hand()"), refuses("camera.hand(1)"), refuses("camera.hand{scale=0}", "scale: "), refuses("camera.hand{x='a'}", "x: "), refuses("camera.hand{main=1}", "main: "), refuses("camera.hand{off={dip=2}}", "dip: ");
    ask(a, "camera.hand{x=.1, scale=.5, off={y=-.3, scale=2}}"), ask(b, "camera.hand{x=.2, yaw=10, main={swing=0}}");
    check(bool(view().hands), "손을 옮기면 있고");
    const auto hands = view().hands.value_or(std::array<ViewTweaks::Grip, 2>{});
    check(std::abs(hands[0].move[0] - .3f) < 1e-6f && hands[0].scale == .5f && hands[0].swing == 0 && hands[1].move == Float3{hands[0].move[0], -.3f, 0} && hands[1].scale == 2 && hands[1].turn[1] == 10 && hands[1].swing == 1, "바깥의 것은 두 손 모두, 안의 것은 그 손만. 애드온끼리는 더하고 곱한다");
    {
        FirstPersonHands held;
        held.slots[0].visible = newItemStack("minecraft:diamond_sword"), held.slots[0].height = held.slots[0].previous = 1;
        held.slots[1].visible = newItemStack("minecraft:shield"), held.slots[1].height = held.slots[1].previous = .5f;
        FirstPersonHands::Frame frame;
        std::map<int, EntityPose> poses;
        FirstPersonHands::Callbacks cb;
        cb.item = [&](const ItemStack&, ItemDisplayContext where, const EntityPose& p, int, int) { poses[int(where)] = p; };
        const EntityModels models = EntityModels::load("data/entity_models.bin");
        const auto submit = [&](const std::array<ViewTweaks::Grip, 2>* grips) { return poses.clear(), frame.grips = grips ? grips->data() : nullptr, held.submit(frame, models, nullptr, cb), poses; };
        const int right = int(ItemDisplayContext::FirstPersonRightHand), left = int(ItemDisplayContext::FirstPersonLeftHand);
        auto plain = submit(nullptr);
        const std::array<ViewTweaks::Grip, 2> still{};
        auto same = submit(&still);
        check(plain.size() == 2 && !std::memcmp(&plain[right].pose, &same[right].pose, sizeof(Mat4)) && !std::memcmp(&plain[left].pose, &same[left].pose, sizeof(Mat4)), "손대지 않으면 비트까지 그대로");
        std::array<ViewTweaks::Grip, 2> moved{};
        for (auto& g : moved) g.move = {.1f, .2f, .3f}, g.scale = 2, g.dip = 0;
        auto now = submit(&moved);
        const auto at = [&](std::map<int, EntityPose>& from, int hand) { return from[hand].pose.point({0, 0, 0}); };
        const Float3 r0 = at(plain, right), r1 = at(now, right), l0 = at(plain, left), l1 = at(now, left);
        check(std::abs(r1[0] - r0[0] - .1f) < 1e-5f && std::abs(l1[0] - l0[0] + .1f) < 1e-5f && std::abs(r1[1] - r0[1] - .2f) < 1e-5f && std::abs(l1[1] - l0[1] - .5f) < 1e-5f && std::abs(r1[2] - r0[2] - .3f) < 1e-5f && std::abs(now[right].pose.m[0] - 2) < 1e-5f, "바깥, 위, 나에게로 옮기고 키우고, 내려간 손을 올린다");
        auto& bow = held.slots[0].visible;
        bow = newItemStack("minecraft:crossbow"), bow.components["minecraft:charged_projectiles"].list.emplace_back();
        std::array<ViewTweaks::Grip, 2> calm{};
        for (auto& g : calm) g.swing = 0;
        auto rest = submit(&calm), usual = submit(nullptr);
        held.attack = {FirstPersonHands::Main, FirstPersonHands::Swing::Whack, 3, 6, .5f, .5f};
        auto struck = submit(&calm), swung = submit(nullptr);
        const auto alike = [&](auto& x, auto& y) { return std::equal(std::begin(x[right].pose.m), std::end(x[right].pose.m), std::begin(y[right].pose.m), [](float i, float j) { return std::abs(i - j) < 1e-5f; }); };
        check(alike(rest, usual) && alike(rest, struck) && !alike(usual, swung), "휘두르지 않게 하면 장전한 쇠뇌도 때리는 동안 든 자세 그대로다");
    }
    ask(a, "camera.hand(nil)"), ask(b, "camera.hand(nil)"), view();
    check(!C::lens, "손도 물린다");

    // 블록의 색
    refuses("world.tint('stone')"), refuses("world.tint('nope',0)", "there is no block 'minecraft:nope'"), refuses("world.tint('stone[a=b]',0)", "no such state"), refuses("world.tint('oak_log[axis=y',0)", "] is missing"), refuses("world.tint('stone','red')"), refuses("world.tint(1,0)");
    const auto id = [&](const char* block) { return game.blocks.defaultState(std::string("minecraft:") + block); };
    ask(a, "world.tint('grass_block',0x102030) world.tint('minecraft:oak_log[ axis = y ]',0xff0000) world.tint('water',0x00ff00) world.tint('stone',0x808080)"), ask(b, "world.tint('stone',0x404040)");
    const auto first = view().dyes;
    const auto dyeOf = [&](const std::shared_ptr<const Dyes>& all, int state) { return (*all)[std::size_t(state)]; };
    int logs = 0;
    for (const BlockType& type : game.blocks.types) if (type.name == "minecraft:oak_log") for (int i = 0; i < type.states; i++) logs += dyeOf(first, type.firstState + i).color != 0;
    check(first && first == view().dyes && dyeOf(first, id("grass_block")).color == 0xff102030 && !dyeOf(first, id("grass_block")).whole && logs == 1 && dyeOf(first, id("oak_log")).whole && dyeOf(first, id("stone")).color == 0xff404040 && !dyeOf(first, id("dirt")).color,
          "상태마다의 색. 그대로면 같은 표를 주고, 나중에 부른 것을 쓴다");
    const auto repaint = [&](lua::Script& who, const char* color) { return ask(who, std::string("world.tint('stone',") + color + ")"), dyeOf(view().dyes, id("stone")).color; };
    check(repaint(a, "0x808080") == 0xff808080 && repaint(b, "0x404040") == 0xff404040, "같은 색을 다시 불러도 나중에 부른 애드온이 이긴다");
    const auto kept = view().dyes;
    ask(a, "world.tint('stone',0x808080)"), ask(b, "world.tint('stone',0x404040)");
    check(kept == view().dyes && *kept == *first, "번갈아 불러도 결과가 같으면 같은 표다");
    game.world.takeDirty();
    game.world.dye(first);
    std::set<std::int64_t> dirty;
    for (const SectionPos s : game.world.takeDirty()) dirty.insert(s.node());
    check(dirty.count(SectionPos{0, 4, 0}.node()) && dirty.count(SectionPos{2, 1, 2}.node()) && !dirty.count(SectionPos{0, 5, 0}.node()), "그 블록이 든 구역만 다시 만든다");
    const auto seen = ask(a, "return ('%06x %06x'):format(world.color(1,64,0),world.color(0,64,0))");
    check(seen == "102030 00ff00", "world.color 도 칠한 색을 준다: " + seen);
    {
        ModelPart part;  // 윗면은 물들고 옆면은 물들지 않는 네모
        for (int side = 0; side < 6; side++) {
            Quad q;
            q.direction = Direction(side), q.tintIndex = side == 1 ? 0 : -1;
            const int axis = side < 2 ? 1 : side < 4 ? 2 : 0;
            for (int i = 0; i < 4; i++) q.pos[i][axis] = float(side & 1), q.pos[i][(axis + 1) % 3] = float(i == 1 || i == 2), q.pos[i][(axis + 2) % 3] = float(i > 1);
            part.faces[side].push_back(q);
        }
        const Mesher mesher(game.blocks, {{0x45ca68, 0, 0, 0x2579ab}}, [&](int, std::int64_t, std::vector<const ModelPart*>& out) { out.push_back(&part); }, FluidModel{Layer::Translucent, {}, {}, {}, false, true}, {}, {false, true, 0, {}});
        const auto colors = [&](Layer layer) {  // 그 층의 면들이 띠는 색
            const SectionMesh mesh = mesher.build(*game.world.snapshot({0, 4, 0}));
            std::set<std::uint32_t> out;
#if MC >= 260400
            for (std::uint32_t i = 0; i < mesh.faces[std::size_t(layer)]; i++) out.insert(mesh.layers[std::size_t(layer)][i].color >> 8);
#else
            for (const BlockVertex& p : mesh.layers[std::size_t(layer)]) out.insert(p.color & 0xffffff);  // 밝기가 1 인 윗면이 섞여 있다
#endif
            return out;
        };
        const auto solid = colors(Layer::Solid), water = colors(Layer::Translucent);
        check(solid.count(0x302010) && !solid.count(0x68ca45) && water.count(0x00ff00) && !water.count(0xab7925), "메시에도 그 색이 든다 (빨강이 앞인 메모리 순서)");
        game.world.dye(nullptr);
        const auto plain = colors(Layer::Solid), pool = colors(Layer::Translucent);
        check(plain.count(0x68ca45) && !plain.count(0x302010) && pool.count(0xab7925) && !game.world.takeDirty().empty(), "물리면 바이옴의 색으로 돌아오고 구역을 다시 만든다");
        // 유체의 색은 그 상태의 것이다. 계단에 든 물은 water[level=0]
        int thin = 0, wet = 0;
        for (const BlockType& type : game.blocks.types) for (int s = type.firstState; s < type.firstState + type.states; s++) {
            if (type.name == "minecraft:water" && w.play.blockProperties(s) == "level=1") thin = s;
            if (type.name == "minecraft:oak_stairs" && game.blocks[s].fluid == Fluid::Water) wet = s;
        }
        const int old = game.world.block(4, 64, 0);
        game.world.setBlock({4, 64, 0}, thin);
        Dyes blue(std::size_t(game.blocks.size()));
        blue[std::size_t(thin)] = {0xff0000ff, true};
        game.world.dye(std::make_shared<Dyes>(blue));
        const auto mixed = colors(Layer::Translucent);
        check(thin && wet && game.blocks.fluidBlock(thin) == thin && game.blocks.fluidBlock(wet) == id("water") && mixed.count(0xff0000) && mixed.count(0xab7925) && !game.world.takeDirty().empty(), "흐르는 물만 칠하면 고인 물은 그대로다");
        game.world.dye(nullptr), game.world.setBlock({4, 64, 0}, old), game.world.takeDirty();
    }
    ask(a, "world.tint('water',nil) world.tint('grass_block',nil)");
    check(view().dyes && view().dyes != first && !dyeOf(view().dyes, id("water")).color && dyeOf(view().dyes, id("oak_log")).color, "하나만 물린다");
    ask(a, "world.tint('oak_log',nil) world.tint('stone',nil)"), ask(b, "world.tint('stone',nil)"), view();
    check(!C::lens, "모두 물리면 색도 고리도 없다");

    // 세계에 놓는 블록과 아이템
    auto& v = w.view(a.owner.package.addon.id);
    a.owner.ticks++;
    const std::size_t before = v.sketch(1).size(), none = v.ghosts().size();
    ask(a, R"lua(
        plan=0.5
        client.on("draw_world",function(w)
          if not plan then return end
          pen=w
          w:block("oak_stairs[facing=east,half=top]",1,70,2,{alpha=plan,color=0xff8040})
          w:through(true) w:block("minecraft:stone",-3,70,2.5) w:block("air",0,70,0) w:block("stone",0,70,0,{alpha=0})
          w:item("apple",1,71,2) w:item({id="minecraft:diamond_sword",count=1},1,72,2,{yaw=90,scale=2,light=15})
          w:through(false)
          why={}
          for _,f in ipairs{function() w:block("nope",1,1,1) end, function() w:block("stone",1,1) end, function() w:block("stone",1,1,1,{alpha=2}) end, function() w:block("stone",1,1,1,{light=16}) end,
            function() w:block("stone",1,1,1,{color="red"}) end, function() w:block("stone",1/0,1,1) end, function() w:block("stone",1,1,1,5) end, function() w:item("nope",1,1,1) end, function() w:item("apple",1,1,1,{scale=0}) end} do
            why[#why+1]=select(2,pcall(f))
          end
        end)
    )lua");
    a.owner.ticks++, v.sketch(1);
    const auto placed = v.ghosts();
    const unsigned version = v.ghostVersion();
    check(placed.size() == none + 2 && w.play.blockProperties(placed[none].state).find("facing=east,half=top") != std::string_view::npos && game.blocks.type(placed[none].state).name == "minecraft:oak_stairs" && placed[none].color == 0x80ff8040 && !placed[none].top &&
          placed[none + 1].top && placed[none + 1].state == id("stone") && placed[none + 1].at == Double3{-3, 70, 2.5} && placed[none + 1].light >> 20 == game.world.skyLight(-3, 70, 3), "w:block: 상태, 색과 비침, 벽 너머, 그 자리의 빛. 공기와 보이지 않는 것은 빼고");
    check(v.sketch(1).size() == before + 2 && ask(a, "return #why") == "9" && ask(a, "return why[3]..why[4]..why[5]").find("alpha: ") != std::string::npos && ask(a, "return why[4]").find("light: ") != std::string::npos, "w:item, 틀린 인자는 어느 것인지 말한다: " + ask(a, "return table.concat(why,' | ')"));
    a.owner.ticks++, v.sketch(1);
    check(v.ghostVersion() == version, "같은 것을 다시 놓으면 새로 올리지 않는다");
    ask(a, "plan=.25"), a.owner.ticks++, v.sketch(1);
    check(v.ghostVersion() == version + 1 && v.ghosts()[none].color >> 24 == 64, "달라지면 새로 올린다");
    ask(a, R"lua(
        plan=nil crowd=true
        client.on("draw_world",function(w)
          if not crowd then return end
          local ghost={alpha=.5}
          for i=0,8191 do w:block("minecraft:oak_stairs[facing=west]",i%16,70+i//256,i//16%16,ghost) end
          full=not pcall(w.block,w,"stone",1,1,1)
        end)
    )lua");
    a.owner.ticks++;
    const auto start = lua::Clock::now();
    v.sketch(1);
    const auto ms = std::chrono::duration<double, std::milli>(lua::Clock::now() - start).count();
    std::printf("timing w:block x 8192 %.3f ms\n", ms);
    check(v.ghosts().size() == 8192 && ask(a, "return full") == "true" && !a.off && ms < lua::kCallMs, "블록 8192개까지");
    ask(a, "crowd=nil"), a.owner.ticks++, v.sketch(1);
    check(v.ghosts().empty() && ask(a, "return pcall(pen.block,pen,'stone',1,1,1)") == "false", "놓지 않으면 사라지고, 사건 밖에서는 놓지 못한다");

    // 한 번 만들어 두는 블록 묶음
    {
        BlockGroup g;
        for (const BlockPos p : {BlockPos{0, 0, 0}, BlockPos{15, 5, 5}, BlockPos{16, 5, 5}, BlockPos{-1, -1, -1}, BlockPos{40, 0, 0}}) g.set(p, 1);
        const auto when = [&](int x, int y, int z) { const auto* s = g.find({x, y, z}); return s ? s->changed : 0; };
        const auto touching = when(0, 0, 0), away = when(2, 0, 0), below = when(-1, -1, -1);
        g.set({16, 5, 5}, 0), g.set({16, 5, 5}, 0);
        check(g.count() == 4 && g.sectionCount() == 3 && !g.find({1, 0, 0}) && when(0, 0, 0) > touching && when(2, 0, 0) == away && when(-1, -1, -1) == below && g.get({15, 5, 5}) == 1 && !g.get({16, 5, 5}) && g.get({-1, -1, -1}) == 1,
              "블록 묶음: 바뀐 구역과 맞닿은 구역만 다시 펴고, 빈 구역은 없앤다");
        g.set({0, 0, 1}, 1);
        const auto here = when(0, 0, 0);
        g.set({0, 0, 1}, 1);
        check(when(0, 0, 0) == here, "같은 블록을 다시 놓으면 할 일이 없다");
        g.clear();
        check(!g.count() && !g.sectionCount() && !g.get({0, 0, 0}), "묶음을 비운다");
    }
    ask(a, "house=client.blocks() other=client.blocks()");
    refuses("house:set(0,0,0)"), refuses("house:set(0,0,0,'nope')", "there is no block 'minecraft:nope'"), refuses("house:set(4096,0,0,'stone')"), refuses("house:set(0,0.5,0,'stone')"), refuses("house:set(0,0,0,1)"), refuses("house.set({},0,0,0,'stone')", "equilient.blocks expected");
    ask(a, R"lua(
        house:set(0,0,0,"stone") house:set(-4096,4095,17,"oak_stairs[facing=east]") house:set(1,0,0,"stone") house:set(1,0,0,nil) house:set(2,0,0,"stone") house:set(2,0,0,"air")
        client.on("draw_world",function(w)
          if stop then return end
          pen=w
          w:blocks(house,10,64.5,-3) w:through(true) w:blocks(house,1,2,3,{alpha=.5,color=0xff8040,bottom=-2,top=4}) w:blocks(house,1,2,3,{alpha=0})
          why={}
          for _,f in ipairs{function() w:blocks("stone",1,1,1) end, function() w:blocks(house,1,1) end, function() w:blocks(house,1,1,1,{alpha=2}) end, function() w:blocks(house,1,1,1,{top="a"}) end, function() w:blocks(house,1,1,1,1) end} do why[#why+1]=select(2,pcall(f)) end
        end)
    )lua");
    a.owner.ticks++;
    {
        const auto& marks = v.sketch(1);
        const bool drawn = marks.size() == before + 2;
        check(drawn, "w:blocks 두 번, 보이지 않는 것은 빼고");
        if (drawn) {
            const lua::Mark &one = marks[before], &two = marks[before + 1];
            check(one.kind == lua::Mark::Group && one.group->count() == 2 && one.group->get({0, 0, 0}) == id("stone") && w.play.blockProperties(one.group->get({-4096, 4095, 17})).find("facing=east") != std::string_view::npos && one.a[1] == 64.5 && one.color == 0xffffffff && !one.top &&
                  one.bottom == -BlockGroup::kReach && one.high == BlockGroup::kReach - 1 && two.group == one.group && two.top && two.color == 0x80ff8040 && two.bottom == -2 && two.high == 4, "w:blocks: 자리, 색과 비침, 보일 층, 벽 너머");
        }
    }
    check(ask(a, "return #why..why[3]..why[4]").find("alpha: ") != std::string::npos && ask(a, "return why[4]").find("top: ") != std::string::npos && ask(a, "return #why") == "5", "w:blocks 의 틀린 인자");
    timing(a, "b:set x 100000", "for i=0,99999 do other:set(i%64,i//4096,i//64%64,i%3==0 and 'stone' or 'oak_stairs[facing=east]') end return 1", "1");
    {
        BlockGroup& full = *a.groups.rbegin()->second;
        full.clear();
        for (int i = 0; i < int(lua::kGrouped) - 2; i++) full.set({i & 127, i >> 14, i >> 7 & 127}, 1);
        refuses("other:set(0,-1,0,'stone')", "1048576 at most");
        const auto said = ask(a, "return select(2,pcall(function() other:set(0,0,0,'dirt') other:set(0,0,0,nil) other:set(0,-1,0,'stone') return 'fine' end))");
        check(said == "fine", "바꾸고 빼는 것은 가득 차도 된다: " + said);
        full.clear();
        for (int i = 0; i < int(lua::kGroupSections) - 2; i++) full.set({(i & 63) * 16, 0, (i >> 6) * 16}, 1);
        refuses("other:set(0,-1,0,'stone')", "4096 sections");
        full.clear();
    }
    std::weak_ptr<BlockGroup> dropped = a.groups.rbegin()->second;
    ask(a, "many={} for i=1,62 do many[i]=client.blocks() end");
    refuses("client.blocks()", "64 at most");
    check(ask(a, "other=nil many=nil return client.blocks()~=nil") == "true" && dropped.expired() && a.groups.size() <= 2, "Lua 가 버린 묶음은 치운다");
    const auto collect = [&] { return a.call([](lua_State* l) { lua_gc(l, LUA_GCCOLLECT); }); };
    ask(a, "stop=true house=nil"), a.owner.ticks++, v.sketch(1);
    int rounds = 0;
    while (!a.groups.empty() && rounds < 2000) lua::tidy(a), rounds++;
    check(a.groups.empty() && ask(a, "return pcall(pen.blocks,pen,client.blocks(),1,1,1)") == "false", "아무것도 쥐고 있지 않다");

    // 도면 파일: 이름이 붙은 뿌리 안에 long 15만 개, 또는 블록마다 자리를 적은 것 2만 개
    for (const bool longs : {true, false}) {
        const auto name = [](Writer& to, int type, const char* key) -> Writer& { return to.u8(type).u16(int(std::strlen(key))).raw(key, std::strlen(key)); };
        Writer file;
        name(file, Nbt::Compound, "house");
        if (longs) {
            name(file, Nbt::LongArray, "all").i32(150000);
            for (std::uint64_t i = 0; i < 150000; i++) file.i64(std::int64_t((i / 7 * 0x9E3779B97F4A7C15ull) & 0x0FFF0FFF0FFF0FFFull));
        } else {
            name(file, Nbt::List, "all").u8(Nbt::Compound).i32(20000);
            for (int i = 0; i < 20000; i++) name(file, Nbt::Int, "state").i32(i % 40), name(file, Nbt::List, "pos").u8(Nbt::Int).i32(3).i32(i % 48).i32(i / 2304).i32(i / 48 % 48).u8(0);
        }
        file.u8(0);
        const Bytes packed = compress(Packing::Gzip, file.data.data(), file.data.size());
        a.call([&](lua_State* l) { lua_pushlstring(l, reinterpret_cast<const char*>(packed.data()), packed.size()), lua_setglobal(l, "packed"); });
        double took[2];
        std::string said[2];
        for (int i = 0; i < 2; i++) {
            const auto from = lua::Clock::now();
            said[i] = ask(a, i ? "local n=bytes.unpack('ushort',data,2) read=bytes.unpack('nbt','\\10'..data:sub(4+n)) return #read.all..type(read.all[50])" : "data=bytes.decompress(packed,'gzip',16*1024*1024) return #data", 2000);
            took[i] = std::chrono::duration<double, std::milli>(lua::Clock::now() - from).count();
        }
        int kb = 0;
        a.call([&](lua_State* l) { kb = lua_gc(l, LUA_GCCOUNT); });
        std::printf("timing plan of %s: %zu -> %zu KB, decompress %.1f ms, unpack %.1f ms, Lua %d MB\n", longs ? "150000 longs" : "20000 compounds", packed.size() >> 10, file.data.size() >> 10, took[0], took[1], kb >> 10);
        check(said[0] == std::to_string(file.data.size()) && said[1] == (longs ? "150000number" : "20000table"), "설계도만 한 파일을 푼다: " + said[1]);
        if (longs) check(took[0] + took[1] < lua::kCallMs, "long 15만 개짜리는 한 번의 부름 안에 읽힌다");
        ask(a, "packed=nil data=nil read=nil"), collect();
    }
    game.weather = {};

    ask(a, "camera.time(1) camera.weather('rain') camera.hand{scale=2} world.tint('stone',0xff0000)");
    check(view().dyes && view().time, "떠나기 앞에는 걸려 있다");
    link.reset(), view();
    check(!C::lens && ask(a, "camera.time(1) camera.weather('rain') camera.hand{scale=2} world.tint('stone',0xff0000) return tostring(camera.time())") == "nil" && !view().dyes && !C::lens, "월드를 떠나면 모두 되돌아가고, 밖에서는 걸리지 않는다");
}

static void disk(lua::Script& a) {  // 디스크를 기다린 시간은 애드온의 100 ms 에서 뺀다. 1초까지
    using lua::Script;
    using namespace std::chrono;
    const auto slow=[&](int wait,int work) {
        bool late=false;
        a.call([&](lua_State* l) {
            { const Script::Waiting one(lua::script(l)); { const Script::Waiting inner(lua::script(l)); std::this_thread::sleep_for(milliseconds(wait)); } late=lua::script(l).late(); }
            std::this_thread::sleep_for(milliseconds(work)), late=late || lua::script(l).late();
        });
        const bool off=std::exchange(a.off,false);
        return std::pair{late,off};
    };
    check(slow(250,0)==std::pair{false,false},"디스크가 늦은 것은 애드온의 잘못이 아니다");
    check(slow(0,150)==std::pair{true,true},"스크립트가 쓴 시간은 그대로 센다");
    check(slow(150,150)==std::pair{true,true},"기다린 다음에 쓴 시간도 센다");
    check(slow(1250,0)==std::pair{true,true},"끝없이 봐주지는 않는다");
    const lua_CFunction wait=[](lua_State* s) -> int { const Script::Waiting one(lua::script(s)); return std::this_thread::sleep_for(milliseconds(150)),0; };
    a.call([wait](lua_State* l) { lua_pushcfunction(l,wait),lua_setglobal(l,"slowly"); });
    ask(a,"heard=0 client.on('transfer',function() if slowly then slowly() end end) client.on('transfer',function() heard=heard+1 end)");
    addons::Controls::transfer("here:1","there");
    check(!a.off && ask(a,"return heard")=="1","앞의 함수가 기다린 시간은 같은 사건을 듣는 다음 함수의 몫에서도 뺀다"),a.off=false;
    ask(a,"slowly=nil");
}

static void transfers(Desktop& d, lua::Script& a, lua::Script& b) {  // 서버가 다른 서버로 보내려 할 때
    using C=addons::Controls;
    auto& w=d.w;
    std::int64_t now=5000;
    const auto clock=std::exchange(w.host.millis,[&] { return now; });
    check(!C::transfer,"아무도 듣지 않으면 묻지 않고 바로 옮긴다");
    ask(a,"client.on('transfer',function(i) asked=i.address..'>'..i.target end)");
    check(C::transfer && !C::transfer("here:1","there") && ask(a,"return asked")=="here:1>there","듣기만 하면 그대로 옮긴다");
    ask(b,"client.on('transfer',function(i) return {ask=wanted} end) wanted=true");
    if (!C::transfer) return;
    check(C::transfer("here:1","there"),"하나라도 바라면 묻는다");
    ask(b,"wanted=false");
    check(!C::transfer("here:1","there"),"바라지 않으면 그대로");
    ask(b,"client.on('transfer',function() return odd end) odd={ask=true,escape=false}");
    check(C::transfer("here:1","there")==C::AskFirst,"escape=false 는 적지 않은 것과 같다");
    ask(b,"odd={ask=true,escape='leave'}");
    check(C::transfer("here:1","there")==C::AskFirst,"escape 를 잘못 적어도 묻기는 한다");
    ask(b,"odd=nil");
    ask(a,"client.on('transfer',function() return {escape='stay'} end)");
    check(C::transfer("here:1","there")==C::Follow,"묻자는 애드온이 없으면 Esc 를 부탁해도 바로 옮긴다");
    ask(b,"wanted=true");
    check(C::transfer("here:1","there")==C::AskOrStay,"하나라도 남기를 바라면 Esc 는 남는 것이다");
    ask(b,"wanted=false client.on('transfer',function() return {back=home} end) home=true");
    check(C::transfer("here:1","there")==C::Back,"묻지 않고 넘어가다 취소하면 돌아온다");
    ask(b,"wanted=true");
    check(C::transfer("here:1","there")==(C::AskOrStay|C::Back),"물음과 함께 쓴다");
    ask(b,"home=nil");
    std::vector<int> chosen;
    const auto question=[&] { chosen.clear(), w.host.open(menus::transfer(w.host,"127.0.0.1:1",[&](int what) { chosen.push_back(what); })), d.now->tick(), d.draw(); };
    check(ask(a,"return transfer.target()==nil and not transfer.go() and not transfer.cancel() and not transfer.stay() and transfer.status()==nil")=="true","화면이 없으면 아무 일도 없다");
    ask(a,"client.on('screen',function(i,s) if i.name=='transfer' then shown=(shown or 0)+1 extra=s:button{x=4,y=4,w=60,h=20,text='Wait',on=function() end} end end)");
    question();
    {
        std::shared_ptr<Screen> layer;  // 화면을 띄우는 ScreenStack 이 하는 일
        if (addons::Controls::screen) addons::Controls::screen(w.host,*d.now,d.now->panel(),layer);
        check(ask(a,"return tostring(shown)..transfer.target()")=="1127.0.0.1:1" && layer && chosen.empty(),"화면을 애드온에 알리고 칸을 붙인다: "+ask(a,"return tostring(shown)"));
        if (layer) layer->closed();
    }
    check(ask(a,"return tostring(transfer.go())..tostring(transfer.go())..tostring(transfer.cancel())")=="truefalsefalse" && chosen==std::vector<int>{0},"그 자리에서 전한다. 처음 고른 것만 듣는다");
    question(),ask(a,"transfer.go{quiet=true} transfer.cancel()"),d.now->tick();
    check(chosen==std::vector<int>{1},"먼저 고른 것");
    question(),d.now->key({41,27}),d.now->tick();
    check(chosen==std::vector<int>{2},"Escape 는 그만두기");
    chosen.clear(),w.host.open(menus::transfer(w.host,"127.0.0.1:1",[&](int what) { chosen.push_back(what); },true)),d.now->tick(),d.draw(),d.now->key({41,27}),d.now->tick();
    check(chosen==std::vector<int>{3} && !d.now,"부탁받았으면 Escape 는 여기 남기. 화면도 닫힌다");
    question(),check(ask(a,"return tostring(transfer.stay())..tostring(transfer.stay())..tostring(transfer.go())")=="truefalsefalse" && chosen==std::vector<int>{3},"여기 남기");
    check(d.now!=nullptr,"고른 자리에서는 닫지 않는다");
    if (d.now) d.now->tick(), check(!d.now,"다음 틱에 닫는다");
    question(),d.click(320,175),d.now->tick();
    check(chosen==std::vector<int>{0},"이동 단추");
    question(),d.click(320,199),d.now->tick();
    check(chosen==std::vector<int>{1},"알리지 않고 이동 단추");
    question();
    for (int i=0;i<140 && ask(a,"local s=transfer.status() return s and s.online==false and s.players==nil")!="true";i++) now+=1001,Sleep(50),d.now->tick();
    check(ask(a,"return transfer.status().online==false")=="true","닫힌 서버의 상태");
    w.host.open(menus::pause(w.host));
    check(ask(a,"return transfer.target()==nil and transfer.status()==nil")=="true","화면이 닫히면 끝난다");
    w.host.millis=clock;
}

static void departures(Desktop& d, lua::Script& a, lua::Script& b, std::unique_ptr<addons::Link>& link) {
    using D=addons::Departure;
    auto& w=d.w;
    ask(a,R"lua(
        order="" wait=5
        client.on("leave",function(i)
            seen=i order=order.."L"
            if broken then error("leave") end
            if wait then return {reconnect=wait,address="other"} end
        end)
        client.on("stop",function() order=order.."S" end)
    )lua");
    ask(b,R"lua(
        client.on("leave",function(i)
            i.kind="changed"
            return {reconnect=wait}
        end)
    )lua");
    auto depart=[&](D::Kind kind,const Component& reason,int n=0,bool refused=false) {
        return addons::depart({kind,"here:123",kind==D::Transfer?"there:321":"","",n},reason,w.host.language,refused);
    };
    const auto lost=Component::literal("§cConnection lost");
    check(!depart(D::Left,{}).delay() && ask(a,"return seen.kind=='left' and seen.reason=='' and seen.target==''")=="true","직접 나감은 다시 연결하지 않음");
    check(!depart(D::Transfer,lost).delay() && ask(a,"return seen.kind=='transfer' and seen.address=='here:123' and seen.target=='there:321'")=="true","옮긴 주소와 자동 접속 금지");
    check(depart(D::Kicked,lost).delay()==5 && ask(a,"return seen.kind=='kicked' and seen.attempt==0 and seen.reason=='Connection lost'")=="true","서버 추방과 꾸밈을 뺀 사유");
    for (const char* id:{"multiplayer.disconnect.duplicate_login","multiplayer.disconnect.banned","multiplayer.disconnect.banned_ip.reason","multiplayer.disconnect.ip_banned",
            "multiplayer.disconnect.not_whitelisted","multiplayer.disconnect.unverified_username","multiplayer.disconnect.name_taken","disconnect.loginFailedInfo"}) {
        auto wrapped=Component::literal("Kicked from lobby: ");
        wrapped.extra.push_back(Component::translatable(id));
        check(!depart(D::Kicked,Component::translatable(id)).delay() && !depart(D::Failed,wrapped,1).delay() &&
              !depart(D::Kicked,Component::translatable("chat.square_brackets",{wrapped})).delay(),std::string("다시 잇지 않는 까닭 ")+id);
    }
    Nbt nbt, key;
    nbt.type=Nbt::Compound, key.type=Nbt::String, key.text="multiplayer.disconnect.duplicate_login";
    nbt.fields.emplace_back("translate",key);
    check(!depart(D::Kicked,Component::fromNbt(nbt)).delay() && !depart(D::Lost,lost,0,true).delay(),"서버가 보낸 모양과, 본체가 이미 아는 거절");
    for (const auto& reason:{Component::literal("You are banned"),Component::literal("서버가 정지되었습니다"),Component::literal("Insufficient bandwidth"),
            Component::literal("multiplayer.disconnect.banned"),Component::translatable("multiplayer.disconnect.server_shutdown"),Component::translatable("multiplayer.disconnect.kicked")})
        check(depart(D::Kicked,reason).delay()==5,"서버가 제 말로 적은 까닭은 애드온이 가린다");
    for (const char* value:{"2.999","601","0/0","1e100","'4'","{}"}) {
        ask(a,"wait="+std::string(value));
        check(!depart(D::Lost,lost).delay(),std::string("잘못된 시간 ")+value);
    }
    ask(a,"broken=true"),ask(b,"wait=3");
    check(depart(D::Lost,lost).delay()==3,"한쪽의 오류가 다른 쪽을 막지 않음");
    ask(a,"broken=false wait=600"),ask(b,"wait=4");
    check(depart(D::Lost,lost).delay()==600,"더 긴 쪽이 먼저");
    {
        ask(b,"client.on('leave',function() return origin and {reconnect=3,origin=true} or nil end)");
        check(!depart(D::Lost,lost).home(),"달라고 하지 않으면 끊긴 서버로");
        ask(b,"origin=true");
        auto back=depart(D::Lost,lost);
        check(back.delay()==600 && !back.home(),"넘겨지지 않았으면 그대로");
        back.moved=true;
        check(back.home() && !depart(D::Transfer,lost).delay(),"하나라도 바라면 처음 서버로. 적을 이름이 없어도");
        ask(b,"origin=nil");
    }
    {  // 기다리지 않기와 바로 전 서버 (이슈 70)
        ask(a,"wait=0"),ask(b,"wait=nil client.on('leave',function() return previous and {reconnect=0,previous=true,origin=both} or nil end)");
        check(depart(D::Lost,lost).delay()==0. && !depart(D::Transfer,lost).delay() && !depart(D::Lost,lost,0,true).delay(),"0 은 부탁하지 않은 것과 다르다");
        ask(a,"wait=nil");
        check(!depart(D::Lost,lost).delay(),"아무도 부탁하지 않았다");
        ask(b,"wait=4 previous=true");
        auto last=depart(D::Lost,lost);
        check(last.delay()==4. && !last.back() && !last.home(),"기다리려는 쪽이 있으면 기다린다. 넘겨지지 않았으면 그대로");
        last.passed=true;
        check(last.back() && !last.home(),"바로 전 서버로");
        ask(b,"both=true");
        last=depart(D::Lost,lost),last.passed=true;
        check(!last.back() && !last.home(),"둘 다 바라면 처음 서버로. 그것이 끊긴 곳이면 거기로");
        last.moved=true;
        check(last.home() && !last.back(),"처음 서버가 다른 곳이면 그리로");
        ask(b,"both=nil");
        for (const char* id:{"multiplayer.disconnect.not_whitelisted","multiplayer.disconnect.banned","disconnect.loginFailedInfo.invalidSession","multiplayer.disconnect.duplicate_login"}) {
            auto barred=depart(D::Failed,Component::translatable(id));
            const bool same=barred.delay().has_value();
            barred.passed=true;
            check(!same && barred.delay().has_value()==(std::string_view(id).find("not_whitelisted")!=std::string_view::npos || std::string_view(id).find("banned")!=std::string_view::npos),std::string("나를 받지 않는 서버에서 다른 서버로 ")+id);
        }
        ask(b,"previous=nil both=nil");
    }
    ask(a,"order='' wait=3.5"),ask(b,"wait=5");
    auto plan=depart(D::Lost,lost);
    link.reset();
    w.feed.hud.guests.clear();
    w.feed.hud.guests=addons::chat(w.place);
    check(plan.delay()==5 && ask(a,"return order=='LS' and seen.kind=='lost' and not key.down('key.forward') and player.attack_charge()==nil")=="true",
        "더 긴 쪽이 나중, 나간 뒤 중지");
    int tries=0,back=0;
    std::int64_t now=1000;
    w.host.millis=[&] { return now; };
    auto show=[&](addons::Reconnect vote) {
        vote.connect=[&] { ++tries; };
        w.host.open(menus::disconnected(w.host,{},lost,[&] { ++back; },{},{},Component::literal("Back"),std::move(vote)));
        d.now->tick(),d.draw();
    };
    show(std::move(plan));
    now+=4999;
    d.now->layout(640,360),d.now->tick();
    check(!tries,"크기 변경에도 남은 시간을 지킴");
    ++now;
    d.now->tick(),d.now->tick();
    check(tries==1,"시간이 되면 한 번만 연결");
    auto fail=[&](int n) { return depart(D::Failed,lost,n); };
    show(fail(1));
    check(ask(a,"return seen.kind=='failed' and seen.attempt==1 and order=='LSLS' and seen.address=='here:123'")=="true",
        "세계 없이 실패와 중지, 변수 보존");
    d.click(250,201);
    now+=6000,d.now->tick();
    check(tries==2,"바로 연결한 뒤 시간 만료로 중복되지 않음");
    const bool language=korean.exchange(true);
    show(fail(2));
    korean=language;
    check(ask(a,"return seen.attempt==2 and order=='LSLSLS'")=="true","연달아 실패한 횟수");
    d.click(380,201);
    now+=6000,d.now->tick();
    check(tries==2,"취소 단추");
    show(fail(3));
    d.now->key({41,27});
    now+=6000,d.now->tick();
    check(back==1 && tries==2,"Escape 로 취소");
    ask(a,"wait=0"),ask(b,"wait=nil");
    show(fail(3)),now+=2999,d.now->tick();
    const int early=tries;
    now+=1,d.now->tick();
    check(early==2 && std::exchange(tries,2)==3,"바로 이을 수 없는 0 은 3초다");
    ask(a,"wait=3.5"),ask(b,"wait=5");
    show(fail(4));
    auto* old=d.now.get();
    w.host.open(menus::pause(w.host));
    now+=6000,old->tick();
    check(tries==2,"다른 메뉴에 가면 취소");
    check(!depart(D::Failed,Component::translatable("multiplayer.disconnect.banned"),5).delay() && !depart(D::Failed,lost,5,true).delay(),"연결 실패 때도 거절은 다시 시도하지 않음");
    show(fail(6));
    for (int i=b.errors;i<lua::kErrors;i++) ask(b,"error('off')");
    now+=3500,d.now->tick();
    check(b.off && tries==3,"끄면 남은 애드온의 시간만 적용");
    show(fail(7));
    for (int i=a.errors;i<lua::kErrors;i++) ask(a,"error('off')");
    now+=9000,d.now->tick();
    check(a.off && tries==3,"마지막 요청을 끄면 다시 연결하지 않음");
    auto& fresh=w.script("zipped");
    ask(fresh,"client.on('leave',function() return {reconnect=4} end)");
    auto reload=fail(8);
    check(reload.delay()==4,"세계 밖에서 새 요청");
    show(std::move(reload));
    addons::reload();
    now+=9000,d.now->tick();
    check(tries==3 && !addons::Controls::leaving,"기다리는 중에 다시 읽으면 취소");
    w.host.open(nullptr);
    w.host.millis={};
}

// 한 창에서 서버 여럿: 본체(src/tabs.cpp) 대신 가짜를 두고, 애드온이 시키는 것과 듣는 것을 본다. 진짜 접속은 dev/tools/live/sessions_live.py
static void sessionHost(Desktop& d, lua::Script& a, lua::Script& b) {
    struct Fake final : addons::TabHost {
        std::vector<addons::Tab> all{{1,0,true,"playing","one","one:1",{}},{2,3,false,"lost","two","two:2","Kicked"}};
        bool drawn = false;
        std::string told;
        bool line = true;
        bool tell(const std::string& what, int id, bool ok) { return told += what + " " + std::to_string(id) + ";", ok; }
        std::vector<addons::Tab> list() override { return all; }
        Own own;
        int open(const std::string& to, Own o) override { return own = std::move(o), told += "open " + to + ";", to == "full" ? 0 : 3; }
        bool show(int id) override { return tell("show", id, id == 1 || id == 2); }
        bool close(int id) override { return tell("close", id, id == 1); }
        bool say(int id, const std::string& text) override { return tell("say " + text, id, id == 2 && all[1].state == std::string_view("playing")); }
        bool volume(int id, double v) override { return all.at(std::size_t(id - 1)).volume = v, true; }
        bool rename(int id, const std::string& name) override { return tell("name " + name, id, true); }
        bool move(int id, int place) override { return tell("move " + std::to_string(place), id, true); }
        bool reconnect(int id, bool origin, bool previous) override { return tell(origin ? "first" : previous ? "last" : "again", id, id == 2); }
        std::string picture(int id, const addons::TabPicture& how) override {
            if (id != 2 || !drawn) return {};
            return "equilient:session/2" + (how.live ? "/live " + std::to_string(how.width) + " " + std::to_string(how.height) + " " + std::to_string(how.distance) + " " + std::to_string(how.fps) : std::string());
        }
        std::string detach(int id, const addons::TabWindow& w) override {
            tell("window " + (w.at ? std::to_string(w.at->first) + "," + std::to_string(w.at->second) : std::string("-")) + " " + std::to_string(w.width) + " " + std::to_string(w.height) + " " + std::to_string(w.distance) + " " + std::to_string(w.fps) + (w.hud ? " hud" : ""), id, true);
            return id == 2 ? "" : "in front";
        }
        bool attach(int id) override { return tell("attach", id, id == 2); }
        void bar(bool on) override { line = on; }
    } fake;
    auto* before=std::exchange(addons::TabHost::now,nullptr);
    a.inKey=true;
    check(ask(a,"return #sessions.list()==0 and sessions.open('x')==nil and not sessions.show(1) and not sessions.close(1) and sessions.current()==nil and sessions.get(1)==nil and not sessions.chat(1,'x')")=="true","세션을 열 수 없는 곳에서는 빈 목록과 거절");
    addons::TabHost::now=&fake;
    check(ask(a,"local s=sessions.open('three:3') return s.id==3 and s.state=='connecting' and s.address=='three:3' and sessions.open().id==3 and sessions.open('full')==nil")=="true" && fake.told=="open three:3;open ;open full;","키를 누른 동안에는 연다: "+fake.told);
    check(ask(a,"return pcall(sessions.open,'  ')")=="false" && ask(a,"return pcall(sessions.open,('x'):rep(300))")=="false","빈 주소와 너무 긴 주소");
    {  // 그 세션만의 설정과 팩
        const auto packs = a.owner.view()->at.home / "resourcepacks";
        std::filesystem::create_directories(packs / "Folder"), std::ofstream(packs / "Own One.zip") << "x";
        check(ask(a,"return sessions.open('o',{options={renderDistance=4,bobView=false,renderClouds='fast'},packs={'Own One.zip','file/Folder','Folder/','programmer_art'}}).id")=="3","그 세션만의 설정으로 연다");
        std::map<std::string,std::string> own(fake.own.begin(),fake.own.end());
        check(own.size()==5 && own["renderDistance"]=="4" && own["bobView"]=="false" && own["renderClouds"]=="\"fast\"" && own["resourcePacks"]=="[\"file/Own One.zip\",\"file/Folder\",\"file/Folder\",\"programmer_art\"]" && own["incompatibleResourcePacks"]==own["resourcePacks"],"넘기는 모양: "+own["resourcePacks"]);
        check(ask(a,"return sessions.open('o',{packs={}}).id")=="3" && fake.own==addons::TabHost::Own{{"resourcePacks","[]"},{"incompatibleResourcePacks","[]"}},"팩을 모두 빼기");
        check(ask(a,"return sessions.open('o',{}).id==3 and sessions.open('o',{shaders=false}).id")=="3" && fake.own.empty(),"빈 것. 쉐이더 애드온이 꺼져 있으면 끌 것도 없다");
        check(ask(a,"return sessions.open(('a b'):gsub(' ','')).id")=="3","바꾼 수까지 넘기는 옛 버릇");
        for (const char* wrong : {"{options={nothing=1}}","{options={renderDistance=9999}}","{options={lang='ko_kr'}}","{options={graphicsPreset='fast'}}","{options={4}}","{options=1}","{packs='a'}","{packs={'../a'}}","{packs={'none.zip'}}","{packs={4}}","{packs={''}}","{packs={'..'}}","{packs={name='Folder'}}","{shaders=true}","{shaders=1}","'5'"})
            check(ask(a,"return pcall(sessions.open,'o',"+std::string(wrong)+")")=="false","틀린 것: "+std::string(wrong));
        std::filesystem::remove(packs / "Own One.zip"), std::filesystem::remove(packs / "Folder");
    }
    a.inKey=false;
    check(ask(a,"local ok,why=pcall(sessions.open,'x') return not ok and why:find('key or click')~=nil")=="true","키나 클릭 없이는 열 수 없다");
    check(ask(a,"local t=sessions.list() return #t==2 and t[1].id==1 and t[1].front and t[1].state=='playing' and t[1].name=='one' and t[1].address=='one:1' and t[1].reason==nil and "
        "not t[2].front and t[2].unread==3 and t[2].state=='lost' and t[2].reason=='Kicked' and sessions.current().id==1 and sessions.get(2).name=='two' and sessions.get(9)==nil")=="true","목록의 칸");
    fake.told.clear();
    check(ask(a,"two=sessions.get(2) return two:show() and sessions.show(2) and sessions.show(1) and sessions.close(1) and not sessions.close(9)")=="true" && fake.told=="show 2;show 2;show 1;close 1;close 9;","번호로도 세션으로도 부른다: "+fake.told);
    check(ask(a,"return pcall(sessions.show,'a')")=="false" && ask(a,"return pcall(sessions.close)")=="false" && ask(a,"return pcall(sessions.show,{})")=="false","세션이 아닌 것");
    fake.told.clear(), a.owner.said=0;  // 앞의 시험이 1초의 몫을 다 써 두었다
    check(ask(a,"return not two:chat('hi') and two:reconnect() and not sessions.reconnect(1,{previous=true}) and two:rename('Mine') and two:rename() and two:move(1)")=="true" &&
          fake.told=="say hi 2;again 2;name Mine 2;name  2;move 0 2;","뒤 세션에 시키는 일: "+fake.told);
    fake.told.clear(), fake.all[1].state="playing";
    check(ask(a,"return two:chat('hi') and not two:chat('') and not sessions.chat(0,'x') and not sessions.chat(-1,'x') and sessions.get(0)==nil and not pcall(sessions.chat,1.5,'x')")=="true" && fake.told=="say hi 2;","없는 번호는 다른 세션이 되지 않는다: "+fake.told);
    a.owner.says.clear();
    check(ask(a,"return sessions.current():chat('here')")=="true" && a.owner.says==std::vector<std::string>{"here"},"앞의 세션에는 chat.send 처럼");
    a.owner.said=0;
    check(ask(a,"local n=0 for i=1,30 do if two:chat('x') then n=n+1 end end return n")=="20","1초에 스무 번까지");
    a.owner.says.clear(), a.owner.said=0;
    check(ask(a,"return two:volume()==0 and two:volume(.25) and two:volume()==.25 and not pcall(two.volume,two,2)")=="true","뒤에 있을 때의 소리");
    ask(a,"sessions.bar(false)");
    check(!fake.line,"세션 줄 감추기");
    ask(b,"sessions.bar(true)");
    check(!fake.line,"하나라도 감추면 감춘다");
    ask(a,"sessions.bar(true)");
    check(fake.line,"다시 보인다");
    ask(a,"screen.server_columns(3)"), ask(b,"screen.server_columns(2)");
    check(ask(a,"return not pcall(screen.server_columns,0) and not pcall(screen.server_columns,9) and not pcall(screen.server_columns)")=="true" && addons::Controls::serverColumns==3,"서버 목록의 칸: 큰 것이 이긴다");
    ask(a,"screen.server_columns(1)");
    check(addons::Controls::serverColumns==2,"거두면 다른 애드온의 것");
    ask(b,"screen.server_columns(1)");
    check(addons::Controls::serverColumns==1,"처음으로");
    // 뒤에 있는 세션의 그림
    {
        check(!addons::TabHost::menu,"묻는 애드온이 없으면 메뉴를 묻지 않는다");
        ask(a,R"lua(
          picked=""
          client.on("session_menu",function(s)
            asked=s.id..s.name
            if s.id==1 then return end
            if broken then return broken end
            return {{text="Small",checked=picked=="",on=function() picked=picked.."small"..s.id again=sessions.open("three:3") end},{text={{text="Mute",color=0xff5555}},on=function() picked=picked.."mute" end}}
          end)
        )lua");
        ask(b,"client.on('session_menu',function(s) return {{text='Other',checked=false,on=function() other=(other or 0)+1 end}} end)");
        const auto ask2 = [&] { return addons::TabHost::menu(fake.all[1]); };
        a.inKey=a.inClick=a.gesture=false;
        auto items=ask2();
        check(addons::TabHost::menu && items.size()==3 && addons::plain(items[0].text,nullptr)=="Small" && items[0].checked==true && addons::plain(items[1].text,nullptr)=="Mute" && !items[1].checked && addons::plain(items[2].text,nullptr)=="Other" && items[2].checked==false && ask(a,"return asked")=="2two",
              "세션 메뉴: 애드온들의 줄이 차례로 이어진다");
        fake.told.clear(), items[0].run(), items[2].run();
        check(ask(a,"return picked..tostring(again and again.id)")=="small23" && ask(b,"return other")=="1" && fake.told=="open three:3;" && !a.gesture, "누른 줄만 돌고, 그 안에서 새 세션을 열 수 있다");
        const auto next=ask2();
        items[1].run(), items[2].run();
        check(next.size()==3 && next[0].checked==false && ask(a,"return picked")=="small2" && ask(b,"return other")=="1","메뉴가 바뀌면 옛 줄은 아무 일도 하지 않는다");
        check(addons::TabHost::menu(fake.all[0]).size()==1,"아무것도 돌려주지 않으면 그 애드온의 줄은 없다");
        for (const char* menu : {"5","{5}","{{on=print}}","{{text='x'}}","{{text='x',on=3}}","{{text='ok',on=print},{text='x'}}"}) {
            ask(a,std::string("broken=")+menu);
            check(ask2().size()==1,std::string("틀린 메뉴는 넣지 않고 남의 줄은 그대로: ")+menu);
        }
        ask(a,"broken={} for i=1,17 do broken[i]={text='x',on=print} end");
        check(ask2().size()==1,"한 애드온은 16줄까지");
        a.errors=0;
        ask(a,"broken=nil");
    }
    check(ask(a,"return two:picture()==nil and sessions.current():picture()==nil and sessions.get(2):picture{live=true}==nil")=="true","아직 그릴 것이 없다");
    fake.drawn=true;
    check(ask(a,"return two:picture()..two:picture{live=true}..tostring(sessions.current():picture{live=true})")=="equilient:session/2equilient:session/2/live 480 270 6 30nil","그림의 이름과 정하지 않은 값");
    check(ask(a,"return two:picture{live=true,width=64,height=36,distance=2,fps=5}")=="equilient:session/2/live 64 36 2 5","크기와 시야와 빠르기");
    fake.told.clear();
    check(ask(a,"local ok,why=two:detach{view=true} local no,reason=sessions.detach(1,{view=true,x=-1920,y=40,width=640,height=360,distance=4,fps=10,hud=false}) return tostring(ok)..tostring(why)..tostring(no)..reason..tostring(two:attach())..tostring(sessions.attach(1))")=="truenilfalsein fronttruefalse" &&
          fake.told=="window - 854 480 10 30 hud 2;window -1920,40 640 360 4 10 1;attach 2;attach 1;","보기만 하는 창: 정하지 않은 값, 정한 값, 안 되는 까닭");
    check(ask(a,"local function bad(o) return not pcall(two.detach,two,o) end return bad() and bad{} and bad{view=false} and bad{view=0} and bad{view='true'} and bad{view=true,x=1} and bad{view=true,width=159} and bad{view=true,height=89} and bad{view=true,distance=33} and bad{view=true,fps=0}")=="true","창의 한도");
    fake.all[1].window=true, check(ask(a,"return sessions.get(2).window==true and sessions.get(1).window==nil")=="true","창이 있는 세션"), fake.all[1].window=false;
    check(ask(a,"local function bad(o) return not pcall(two.picture,two,o) end return bad{width=15} and bad{height=721} and bad{distance=17} and bad{fps=0} and bad(1)")=="true","한도");
    ask(a,"heard={} client.on('session',function(s) heard[#heard+1]=s.kind..s.id..s.state end) client.on('session_chat',function(s,text,info) heard[#heard+1]=s.id..text..type(info.line) s:chat('back') end) client.on('session_title',function(s,kind,text) heard[#heard+1]=s.name..kind..text end)");
    check(addons::TabHost::event && addons::TabHost::chat && addons::TabHost::title,"듣는 자리가 이어져 있다");
    fake.told.clear();
    check(ask(a,"return sessions.reconnect(2,{origin=true}) and two:reconnect{previous=true} and two:reconnect() and not pcall(sessions.reconnect,2,1)")=="true" && fake.told=="first 2;last 2;again 2;","처음 서버나 바로 전 서버로 다시 잇기: "+fake.told);
    fake.told.clear(), fake.all[0].previous="zero:0", fake.all[0].origin="Start", a.inKey=true;
    check(ask(a,"local s=sessions.current() s:reconnect{previous=true} s:reconnect{origin=true} return s.previous..s.origin..tostring(sessions.get(2).previous)")=="zero:0Startnil" && fake.told=="last 1;first 1;","앞의 세션은 누른 때에만 다른 서버로 간다: "+fake.told);
    a.inKey=false;
    fake.told.clear();
    fake.all[1].state="lost";
    if (addons::TabHost::event) addons::TabHost::event("lost",fake.all[1]);
    fake.all[1].state="playing";
    if (addons::TabHost::chat) addons::TabHost::chat(fake.all[1],Component::literal("hello"),ChatInfo{"system",nullptr,nullptr,nullptr,false,77},"",d.w.host.language);
    if (addons::TabHost::title) addons::TabHost::title(fake.all[1],"actionbar",Component::literal("Queue 7"),d.w.host.language);
    check(ask(a,"return table.concat(heard,' ')")=="lost2lost 2hellouserdata twoactionbarQueue 7" && fake.told=="say back 2;","사건, 뒤 세션의 채팅과 제목: "+ask(a,"return table.concat(heard,' ')")+fake.told);
    a.owner.said=0;
    addons::TabHost::now=before;
}

// ---- 암호와 바이트, 창, 설정, 카메라 ----
static void hudAdditions(Desktop& d, lua::Script& a, lua::Script& b) {  // hud.before, after, bar, opacity, debug, toast
    using C = addons::Controls;
    using P = HudParts;
    auto& w = d.w;
    auto& hud = w.feed.hud;
    const HudInput before = w.in;
    w.in = {};
    w.in.attack = HudInput::Attack::Off, w.in.vignette = false;
    const auto canvas = [&] {
        auto g = std::make_unique<GuiGraphics>(1280, 720, 2, w.atlas, w.fonts, w.font, w.language);
        g->resolveItem = w.g.resolveItem;
        return g;
    };
    const auto draw = [&](unsigned parts) { w.frame(); auto g = canvas(); hud.draw(*g, w.in, parts); return g->elements(); };
    const auto listed = [](const std::vector<GuiGraphics::Element>& all) {  // 겹쳐 그려서 층의 차례가 그린 차례다
        std::string out;
        for (const auto& e : all) out += e.kind + std::to_string(e.stratum) + std::to_string(e.layer) + "/" + std::to_string(e.bounds.w) + " ";
        return out;
    };
    const auto shade = [&](unsigned parts, const std::string& pipeline) {  // 그 파이프라인으로 그린 첫 꼭짓점의 색 (AARRGGBB)
        w.frame();
        auto g = canvas();
        hud.draw(*g, w.in, parts);
        for (const auto& one : GuiRenderer().prepare(*g).draws) if (one.pipeline == pipeline) {
            const std::uint8_t* c = &one.vertices[one.texture.empty() ? 12 : 20];
            return std::uint32_t(c[3]) << 24 | std::uint32_t(c[0]) << 16 | std::uint32_t(c[1]) << 8 | c[2];
        }
        return 0u;
    };
    const auto tick = [&] { for (auto* s : {&a, &b}) s->owner.ticks++; };
    const auto spot = [&](int id) { const auto& at = hud.custom->entries[std::size_t(id)].box; return std::to_string(at.x) + "," + std::to_string(at.y); };
    const int errors = a.errors;

    for (const std::string call : {"hud.before('hotbar')", "hud.before('nope',function() end)", "hud.after('hotbar',1)", "hud.opacity('hotbar')", "hud.opacity('hotbar',1.1)", "hud.opacity('hotbar',0/0)", "hud.move('hud',1,1)", "hud.scale('hud',2)", "hud.bar('top',9,function() end)",
                                   "hud.bar('left',0,function() end)", "hud.bar('left',65,function() end)", "hud.bar('left',9)", "hud.debug()", "hud.debug({})", "hud.toast()", "hud.toast{}", "hud.toast{title=1}", "hud.toast{title='x',time=0}",
                                   "hud.toast{title='x',time='5'}", "hud.toast{title='x',icon=1}", "hud.toast{title='x',icon='no_such_item'}", "hud.toast{text=('x'):rep(1025)}"})
        check(ask(a, "return pcall(function() " + call + " end)") == "false", "거절: " + call);

    // 바로 앞과 바로 뒤
    const auto plain = listed(draw(Hud::All));
    ask(a, "hits=0 hud.before('crosshair',function(g,x,y,w,h) hits=hits+1 at=table.concat({x,y,w,h},' ') g:fill(x,y,w+1,h,1) end) hud.after('crosshair',function(g,x,y,w,h) g:fill(x,y,w+3,h,1) end)");
    ask(b, "hud.after('crosshair',function(g,x,y,w,h) g:fill(x,y,w+4,h,1) end)");
    const auto framed = listed(draw(Hud::Crosshair));
    draw(Hud::Crosshair);
    check(framed == "fill10/16 blit11/15 fill12/18 fill13/19 " && ask(a, "return at..' '..hits") == "312 172 15 15 1", "같은 층에서 앞, 조준점, 뒤의 차례이고 뒤는 id 순. 틱에 한 번: " + framed);
    tick(), draw(Hud::Crosshair);
    check(ask(a, "return hits") == "2", "다음 틱에 다시 부른다");
    ask(b, "hud.replace('crosshair',function(g,x,y,w,h) g:fill(x,y,w+2,h,1) end) hud.move('crosshair',10,0) hud.scale('crosshair',2)");
    tick();
    const auto replaced = listed(draw(Hud::Crosshair));
    check(replaced == "fill10/31 fill11/32 fill12/33 fill13/34 " && ask(a, "return at") == "322 172 30 30", "대신 그려도 앞뒤는 그대로 붙고 옮긴 자리를 받는다: " + replaced);
    ask(b, "hud.show('crosshair',false)");
    check(draw(Hud::Crosshair).empty(), "감추면 붙은 것도 함께 사라진다");
    ask(b, "hud.show('crosshair',true) hud.replace('crosshair',nil) hud.move('crosshair',0,0) hud.scale('crosshair',1) hud.after('crosshair',nil)");
    ask(a, "hits=0 hud.before('crosshair',nil) hud.after('crosshair',function(g) g:smooth() hits=hits+1 end)");
    draw(Hud::Crosshair), draw(Hud::Crosshair);
    check(ask(a, "return hits") == "2", "g:smooth 면 그릴 때마다");
    ask(a, "hud.after('crosshair',nil) hits=0 hud.replace('crosshair',function(g,x,y,w,h) hits=hits+1 g:fill(x,y,w+2,h,1) end)");
    draw(Hud::Crosshair), ask(b, "hud.move('crosshair',3,0)");
    const auto shifted = draw(Hud::Crosshair);
    check(shifted.size() == 1 && shifted[0].bounds.x == 315 && ask(a, "return hits") == "2", "자리가 바뀌면 틱이 지나지 않아도 다시 부른다");
    ask(b, "hud.move('crosshair',0,0) hud.before('crosshair',function() hud.show('crosshair',false) end)"), ask(a, "hud.before('crosshair',function() hud.replace('crosshair',nil) end)");
    const auto last = listed(draw(Hud::Crosshair));
    check(last == "fill10/17 " && draw(Hud::Crosshair).empty(), "그리는 동안 물리거나 감춘 것은 다음 프레임부터: " + last);
    ask(b, "hud.before('crosshair',nil) hud.show('crosshair',true)"), ask(a, "hud.before('crosshair',nil)");
    check(listed(draw(Hud::All)) == plain, "물리고 나면 원래 조준점");
    ask(a, "hits=0 for _,f in ipairs{hud.before,hud.after} do f('crosshair',function() hits=hits+1 end) end"), tick(), w.frame();
    for (int id : {P::Before, P::After}) w.view("kit").part(P::Crosshair + id, *canvas(), w.in, {}), std::this_thread::sleep_for(std::chrono::milliseconds(110));
    draw(Hud::Crosshair);
    check(ask(a, "return hits") == "4" && !a.off, "남이 쓴 시간은 내 한도에서 빠지지 않는다: " + ask(a, "return hits"));
    ask(a, "hud.before('crosshair',nil) hud.after('crosshair',nil) hits=0 hud.replace('equipment',function(g) hits=hits+1 g:fill(0,0,9,9,1) if hits==2 then hud.replace('equipment',nil) end end)");
    Nbt mask;
    mask.type = Nbt::Compound;
    for (const char* key : {"slot", "camera_overlay"}) mask.fields.emplace_back(key, Nbt()), mask.fields.back().second.type = Nbt::String;
    for (const char* slot : {"head", "chest"}) {
        w.in.equipment.emplace_back(slot, newItemStack("minecraft:carved_pumpkin"));
        mask.fields[0].second.text = slot, mask.fields[1].second.text = "minecraft:misc/pumpkinblur", w.in.equipment.back().second.components["minecraft:equippable"] = mask;
    }
    const auto once = draw(Hud::Camera).size();
    tick();
    check(once == 1 && draw(Hud::Camera).size() == 1 && draw(Hud::Camera).size() == 2 && ask(a, "return hits") == "2", "얼굴을 덮는 것이 여럿이어도 한 번만 대신하고, 스스로 물리면 다음 프레임에 원래 것이 모두 돌아온다");
    w.in.equipment.clear();
    w.in.hotbar[0].stack = newItemStack("minecraft:diamond_sword");
    const auto bar = draw(Hud::Hotbar);
    ask(a, "hud.before('hotbar',function(g,x,y,w,h) g:fill(x,y,w,h,1) end) hud.after('hotbar',function(g,x,y,w,h) g:fill(x,y,w,h,1) end)");
    const auto around = draw(Hud::Hotbar);
    check(around.size() == bar.size() + 2 && around.front().kind == "fill" && around.back().kind == "fill" && around.back().layer > around[around.size() - 2].layer, "단축 바의 뒤는 아이템까지 그린 다음이다: " + listed(around));
    ask(a, "hud.before('hotbar',nil) hud.after('hotbar',nil)");
    w.in.hotbar[0] = {};
    check(listed(draw(Hud::All)) == plain, "모두 물리면 처음 그림");

    // 투명도
    ask(a, "hud.opacity('crosshair',.5) hud.opacity('hotbar',.5)"), ask(b, "hud.opacity('hotbar',.5)");
    const auto faint = shade(Hud::Hotbar, "gui_textured");
    check(shade(Hud::Crosshair, "crosshair") == 0xff808080 && faint == 0x40ffffff, "조준점은 색을, 나머지는 투명도를 줄이고 애드온끼리 곱한다");
    w.in.hotbar[0].stack = newItemStack("minecraft:diamond_sword");
    check(shade(Hud::Hotbar, "gui_textured_premultiplied_alpha") == 0x40404040, "아이템도 비친다");
    w.in.hotbar[0] = {};
    ask(b, "hud.opacity('hotbar',1)"), ask(a, "hud.opacity('hotbar',1) hud.opacity('crosshair',1) hud.replace('crosshair',function(g,x,y) g:push() g:opacity(.5) g:opacity(.5) g:pop() g:fill(x,y,5,5,0xffffff) g:opacity(.25) end)");
    check(shade(Hud::Crosshair, "gui") == 0xffffffff && shade(Hud::Crosshair | Hud::Hotbar, "gui_textured") == 0xffffffff, "g:opacity 는 g:pop 과 그리기의 끝에서 되돌아간다");
    ask(a, "hud.replace('crosshair',function(g,x,y) g:opacity(.5) g:fill(x,y,5,5,0x80ffffff) end)");
    check(shade(Hud::Crosshair, "gui") == 0x40ffffff, "g:opacity 는 색의 투명도에 곱한다");
    // 뒤집기
    ask(a, "function pen(code) hud.replace('crosshair',load('local g=... g:smooth() '..code)) end pen[[g:push() g:invert(true) g:push() g:fill(0,0,9,9) g:gradient(10,0,9,9,1,2) g:outline(20,0,9,9) g:sprite('hud/crosshair',40,0,9,9) g:text('x',60,0) g:pop() g:sprite('hud/crosshair',50,0,9,9) g:invert(false) g:fill(70,0,9,9) g:invert(true) g:pop() g:sprite('hud/crosshair',80,0,9,9)]]");
    w.frame();
    auto turned = canvas();
    hud.draw(*turned, w.in, Hud::Crosshair);
    std::map<std::string, int> quads;
    for (const auto& one : GuiRenderer().prepare(*turned).draws) quads[one.pipeline] += one.quads;
    check(quads["gui_invert"] == 6 && quads["crosshair"] == 2 && quads["gui"] == 1 && quads["gui_textured"] == 1 && quads["gui_text"] + quads["gui_text_grayscale"] > 0, "g:invert 는 색칠과 그림만 뒤집고, g:push 와 g:pop 이 되돌린다");
    ask(a, "pen[[g:invert(true) g:fill(0,0,9,9,0x80ff40ff)]]");
    const auto half = shade(Hud::Crosshair, "gui_invert");
    ask(a, "pen[[g:invert(true) g:opacity(.5) g:fill(0,0,9,9,0x80ff40ff)]]");
    check(half == 0xff802080 && shade(Hud::Crosshair, "gui_invert") == 0xff401040, "비치는 만큼 덜 뒤집는다");
    ask(a, "hud.replace('crosshair',function(g) ok=pcall(g.invert,g,1) end)"), draw(Hud::Crosshair);
    check(ask(a, "return ok") == "false" && hud.custom->taken(P::Crosshair), "g:invert 는 참과 거짓만 받는다. 대신 그리면 F3 의 축도 맡는다");
    ask(a, "hud.replace('crosshair',nil)");
    const bool free = !hud.custom->taken(P::Crosshair);
    ask(a, "hud.show('hud',false)");
    check(free && hud.custom->taken(P::Crosshair), "통째로 감춰도 그렇다");
    ask(a, "hud.show('hud',true)");

    // 통째로
    ask(a, "hud.before('hud',function(g,x,y,w,h) g:fill(x,y,w,h,1) end) hud.after('hud',function(g,x,y,w,h) g:fill(x,y,w,h,1) end)");
    const auto wrapped = draw(Hud::All);
    ask(a, "hud.before('hud',nil) hud.after('hud',nil)");
    check(wrapped.size() == draw(Hud::All).size() + 2 && wrapped.front().bounds == GuiRect{0, 0, 640, 360} && wrapped.front().stratum == 0 && wrapped.back().bounds == GuiRect{0, 0, 640, 360}, "HUD 의 맨 밑과 맨 위: " + listed(wrapped));
    ask(a, "hud.show('hud',false)"), w.in.sleepTimer = 50, w.in.showSubtitles = true;
    hud.onSound(Component::literal("Boom"), {0, 0, 1}, 16, true, w.in.millis);
    check(draw(Hud::All & ~Hud::Subtitles).empty() && draw(Hud::Subtitles).empty() && draw(Hud::Chat).empty() && ask(a, "return hud.box('hud')") == "nil", "통째로 감추면 잠든 화면과 따로 그리는 자막과 채팅창의 채팅까지 사라진다");
    ask(a, "hud.show('hud',true) hud.replace('hud',function(g) g:fill(0,0,9,9,1) end)");
    check(draw(Hud::All & ~Hud::Subtitles).size() == 1 && draw(Hud::Subtitles).empty(), "통째로 대신한다");
    ask(a, "hud.replace('hud',nil)"), w.in.hidden = true;
    check(draw(Hud::All).size() == 1 && ask(a, "return hud.box('hud')") == "nil", "F1 은 바닐라처럼 잠든 화면을 남긴다");
    w.in.hidden = false, w.in.sleepTimer = 0, ask(a, "hud.opacity('hud',.5)");
    const auto dim = shade(Hud::Subtitles, "gui");
    ask(a, "hud.opacity('hud',1)");
    const auto bright = shade(Hud::Subtitles, "gui");
    ask(a, "hud.opacity('hud',.5)");
    check(shade(Hud::All, "gui_textured") == 0x80ffffff && bright >> 24 > 1 && std::abs(int(dim >> 24) * 2 - int(bright >> 24)) <= 1, "통째로 비친다. 자막도");
    ask(a, "hud.opacity('hud',1)"), w.in.showSubtitles = false;
    ask(a, "hud.scale('crosshair',4)"), ask(b, "hud.scale('crosshair',8)");
    check(hud.custom->entries[P::Crosshair].scale == 16, "배율은 모두 곱한 다음에 16 까지로 자른다");
    ask(a, "hud.scale('crosshair',1)"), ask(b, "hud.scale('crosshair',1)");

    // 하트와 허기 위의 줄. 하트의 맨 아랫줄은 y 321 이다
    ask(a, "spots={} function row(name) return function(g,x,y,w,h) spots[name]=table.concat({x,y,w,h},' ') g:fill(x,y,w,h,1) end end left=hud.bar('left',9,row('left')) right=hud.bar('right',9,row('right'))");
    const auto spots = [&] { tick(), draw(Hud::Health); return ask(a, "return (spots.left or '')..' | '..(spots.right or '')"); };
    std::string got = spots();
    check(got == "229 311 81 9 | 330 311 81 9", "하트와 허기 바로 위에 게임의 줄과 같은 간격으로: " + got);
    w.in.armor = 5, w.in.underwater = true, w.in.air = 100;
    check((got = spots()) == "229 301 81 9 | 330 301 81 9", "갑옷과 공기가 나타나면 밀려 올라간다: " + got);
    w.in.maxHealth = 60, w.in.mountMaxHealth = 40, w.in.mountHealth = 40;
    check((got = spots()) == "229 283 81 9 | 330 291 81 9", "하트 세 줄과 탈것의 하트 두 줄 위로: " + got);
    w.in.maxHealth = 20, w.in.mountMaxHealth = 0, w.in.underwater = false, w.in.air = 300;
    ask(b, "hud.move('armor',0,-30)");
    check((got = spots()) == "229 311 81 9 | 330 311 81 9", "게임의 줄을 옮겨 빈 자리가 나면 거기에 놓인다: " + got);
    ask(b, "hud.move('armor',0,0) hud.show('health',false) hud.show('armor',false)");
    check((got = spots()) == "229 321 81 9 | 330 311 81 9", "감춘 줄의 자리로 내려온다: " + got);
    ask(b, "hud.show('health',true) hud.show('armor',true) mine=hud.bar('left',5,function(g,x,y,w,h) spot=y..' '..h end)");
    spots();
    check(ask(b, "return spot") == "295 5", "다른 애드온의 줄은 그 위에, 먼저 만든 것이 아래에");
    hud.tick(w.in), w.in.hotbar[0].stack = newItemStack("minecraft:diamond_sword"), hud.tick(w.in), hud.setOverlayMessage(Component::literal("hi"));
    draw(Hud::All);
    check(hud.custom->lift == 16 && spot(P::HeldItem).substr(spot(P::HeldItem).find(',')) == ",285" && spot(P::Actionbar).substr(spot(P::Actionbar).find(',')) == ",272", "든 아이템의 이름과 액션바도 비켜선다: " + spot(P::HeldItem) + " " + spot(P::Actionbar));
    ask(a, "left:show(false)"), spots();
    check(ask(b, "return spot") == "305 5" && hud.custom->lift == 6, "감추면 위의 줄이 내려온다");
    ask(a, "left:show(true) left:height(19)"), spots();
    check(ask(a, "return spots.left") == "229 291 81 19" && ask(b, "return spot") == "285 5", "높이를 바꾸면 위의 줄이 비켜난다");
    ask(a, "left:height(12)"), ask(b, "hud.move('armor',0,-10)"), draw(Hud::Health);
    check(ask(a, "return spots.left") == "229 288 81 12" && ask(b, "return spot") == "282 5", "틱이 지나지 않아도 새 높이로 그리고, 아래에 빈틈이 있어도 줄의 차례는 그대로다: " + ask(a, "return spots.left") + " | " + ask(b, "return spot"));
    ask(b, "hud.move('armor',0,0)");
    w.in.survival = false, tick(), ask(b, "spot=nil"), draw(Hud::All);
    check(ask(b, "return spot") == "nil" && hud.custom->lift == 0, "하트가 없는 크리에이티브에서는 줄도 없다");
    w.in.survival = true;
    check(ask(a, "left:remove() local ok,why=pcall(left.show,left,true) return not ok and why:find('removed')~=nil") == "true" && ask(a, "for i=2,16 do hud.bar('left',1,function() end) end return pcall(hud.bar,'left',1,function() end)") == "false", "치운 줄은 쓸 수 없고 열여섯 줄까지다");
    ask(b, "mine:remove()"), w.in = {}, w.in.attack = HudInput::Attack::Off, w.in.vignette = false;

    // F3
    DebugScreen f3("");
    DebugScreen::Input about;
    about.options = &w.options, about.language = &w.language;
    const auto written = [&] {
        auto g = canvas();
        f3.draw(*g, about);
        const auto all = g->elements();
        return int(std::count_if(all.begin(), all.end(), [](const auto& e) { return e.kind == "text"; }));
    };
    check(!C::debug, "듣는 애드온이 없으면 고리도 없다");
    f3.toggleOverlay();
    const int own = written();
    f3.toggleOverlay();
    ask(a, "asked=0 hud.debug(function() asked=asked+1 return {'one','§atwo'},{'three'} end)"), ask(b, "hud.debug(function() return nil,{'four'} end)");
    written();
    check(C::debug && ask(a, "return asked") == "0", "F3 를 띄우지 않으면 묻지 않는다");
    f3.toggleOverlay();
    const int more = written() - own;
    written();
    check(more == 7 && ask(a, "return asked") == "1", "줄마다, 그리고 애드온마다 이름 한 줄. 틱에 한 번만 묻는다: " + std::to_string(more));
#if MC < 260400
    const auto& rows = f3.lines(about);
    const auto ends = [](const std::vector<std::string>& in, const std::vector<std::string>& with) { return in.size() > with.size() && std::equal(with.begin(), with.end(), in.end() - std::ptrdiff_t(with.size())); };
    check(ends(rows.left, {"", "§nkit", "one", "§atwo"}) && ends(rows.right, {"", "§nkit", "three", "", "§nProbe", "four"}), "양쪽의 끝에 id 순으로");
#endif
    tick(), written();
    check(ask(a, "return asked") == "2", "틱이 지나면 다시 묻는다");
    for (const char* wrong : {"return 'one'", "return {1}", "return {('x'):rep(257)}", "local t={} for i=1,33 do t[i]='x' end return t"}) {
        const int had = a.errors;
        ask(a, std::string("hud.debug(function() ") + wrong + " end)"), written();
        check(a.errors == had + 1 && written() - own == 2, std::string("틀린 줄은 그 애드온의 것만 빠진다: ") + wrong);
    }
    ask(a, "hud.debug(nil)"), ask(b, "hud.debug(nil)");
    check(!C::debug && written() == own, "물리면 게임의 줄만");
    a.errors = errors;
    ask(a, "asked=0 hud.debug(function() asked=asked+1 return {'one'} end)"), ask(b, "hud.debug(function() return {'two'} end)");
    written(), ask(b, "hud.debug(nil)"), written();
    check(ask(a, "return asked") == "1", "다른 애드온이 물러나도 같은 틱에 다시 묻지 않는다");
    for (int i = 0; i < int(DebugScreen::Id::Count); ++i) f3.setStatus(DebugScreen::Id(i), DebugScreen::Status::Never);
    const int alone = written();
    ask(a, "hud.debug(nil)");
    check(alone == 2 && written() == 0, "게임의 줄을 모두 꺼도 애드온의 줄은 나온다: " + std::to_string(alone));
    f3.loadProfile(DebugScreen::Profile::Default);
    w.feed.hidden = true, w.feed.debugOpen = [&] { return f3.overlay(); };
    check(ask(a, "return hud.is_hidden() and hud.is_debug_open()") == "true", "F1 과 F3");
    w.feed.hidden = false, f3.toggleOverlay();
    check(ask(a, "return not hud.is_hidden() and not hud.is_debug_open()") == "true", "틱을 기다리지 않고 안다");
    w.feed.debugOpen = {};

    // 알림
    check(ask(a, "return hud.toast{title='x'}") == "false", "알림이 없는 곳");
    ToastManager toasts(w.host);
    w.place.toasts = &toasts, w.feed.hud.guests = addons::chat(w.place);
    const auto shown = [&](std::int64_t at) {
        for (int t : {0, 10, 700}) toasts.update(at + t);  // 자리를 얻고, 미끄러져 들어오기 시작하고, 다 들어온다
        auto g = canvas();
        toasts.draw(*g);
        return g->elements();
    };
    check(ask(a, "return pcall(hud.toast,{title='x',icon='textures/none.png'})") == "false", "없는 그림");
    w.textures.clear();
    check(ask(a, "return hud.toast{title='Hi',text='There',icon='diamond'} and hud.toast{text=('word '):rep(40),icon='pictures/dot.png',time=2} and hud.toast{text='last'}") == "true" && w.textures.size() == 1, "아이템과 그림");
    const auto both = shown(1000);
    const auto find = [&](const char* kind, int n) { for (const auto& e : both) if (e.kind == kind && !n--) return e.bounds; return GuiRect{}; };
    const auto icon = find("item", 0), title = find("text", 0), body = find("text", 1), dot = [&] { for (const auto& e : both) if (e.kind == "blit" && e.bounds.w == 16 && e.bounds.h == 16) return e.bounds; return GuiRect{}; }();
    check(icon == GuiRect{488, 8, 16, 16} && title.x >= 509 && title.x <= 511 && title.y >= 6 && title.y <= 8 && body.y - title.y >= 9 && body.y - title.y <= 13, "발전 과제의 알림과 같은 자리");
    const int texts = int(std::count_if(both.begin(), both.end(), [](const auto& e) { return e.kind == "text"; }));
    check(texts >= 6 && dot.w == 16 && dot.x < 480 && find("text", 2).y >= 38 && find("text", texts - 1).y >= find("text", texts - 2).y + 14, "긴 글은 줄을 나누고 알림이 커지고, 다음 것은 그 아래에 온다");
    toasts.update(4400), toasts.update(5100);
    check(toasts.visible() && ask(a, "local n=0 while hud.toast{title='x'} do n=n+1 end return n") == "8", "기다리는 것은 여덟까지");
    w.textures.clear();
    check(ask(a, "return hud.toast{title='x',icon=client.picture(4,4)}") == "false" && w.textures.empty() && ask(b, "return hud.toast{title='x'}") == "true", "자리가 없으면 그림을 올리지 않는다. 다른 애드온의 자리는 따로다");
    toasts.resourcesChanged(), a.alive.reset(), b.alive.reset();
    for (int t : {5200, 5210, 6000}) toasts.update(t);
    check(!toasts.visible(), "주인이 사라지면 떠 있던 것도 기다리던 것도 사라진다");
    // 게임의 큰 알림은 바닐라의 자리(칸 x 제 높이)에 그려져서 제 칸보다 아래로 내려온다
    for (int i : {0, 1}) toasts.advancement(Component::literal(std::to_string(i)));
    toasts.system(ToastManager::System::PackCopyFailure, Component::literal("Big"), Component::literal("one\ntwo\nthree"));
    ask(a, "hud.toast{title='mine'}");
    const auto rowsAt = [&](std::int64_t at) { std::string ys; for (const auto& e : shown(at)) if (e.kind == "text") ys += std::to_string(e.bounds.y) + " "; return ys; };
    const auto crowd = rowsAt(7000), after = rowsAt(14000);
    check(std::count(crowd.begin(), crowd.end(), ' ') == 8 && std::count(after.begin(), after.end(), ' ') == 1, "애드온의 것은 게임의 큰 알림에 겹치지 않고 기다린다: " + crowd + "| " + after);
    toasts.clear();
    check(!C::toast, "듣지 않으면 묻지 않는다");
    ask(a, "seen={} client.on('toast',function(kind,title,text) seen[#seen+1]=kind..' '..title..' '..tostring(text) return kind=='system' end)");
    a.owner.joined = false, a.owner.hooks();
    toasts.system(ToastManager::System::LowDiskSpace, Component::literal("Disk"), Component::literal("Full")), toasts.system(ToastManager::System::LowDiskSpace, Component::literal("Disk"));
    a.owner.joined = true, a.owner.hooks();
    toasts.advancement(Component::literal("Age"));
    for (int i = 0; i < 300; i++) toasts.recipe(newItemStack("minecraft:stone"), newItemStack("minecraft:stone"));
    toasts.tutorial(ToastManager::Icon::Mouse, Component::literal("Look")), ask(a, "hud.toast{title='mine'}");
    const auto left = shown(6000);
    check(ask(a, "return #seen..seen[1]..seen[2]..seen[4]") == "4system Disk Fulladvancement Age niltutorial Look nil" && std::count_if(left.begin(), left.end(), [](const auto& e) { return e.kind == "text"; }) == 2, "게임이 새로 띄우는 것만 묻고, 거짓이면 뜨지 않는다. 한꺼번에 온 조합법은 한 번만 묻는다");
    ask(a, "seen={}"), toasts.handle({-1, {}}), toasts.recipe(newItemStack("minecraft:stone"), newItemStack("minecraft:stone"));
    check(ask(a, "return #seen") == "1", "다음 패킷의 조합법은 다시 묻는다");
    ask(a, "client.on('toast',function() return false end) seen={}");
    const auto token = toasts.downloadToken();
    for (int i = 0; i < 100; i++) toasts.download(token, 1, 1, i, 100);
    const auto asked = ask(a, "return #seen");
    toasts.downloadFinished(token, 1, 1);
    check(asked == "1" && ask(a, "return #seen") == "2", "막은 내려받기는 다 받을 때까지 다시 묻지 않는다. 실패는 따로 묻는다: " + asked);
    a.handlers[lua::Script::Toast].clear(), a.owner.hooks(), toasts.clear();
    {  // 접속하는 동안 로비에 뜬 것은 월드에 들어가도 이어진다
        ToastManager world(w.host);
        const auto lines = [&](ToastManager& board, std::int64_t at) {
            for (int t : {0, 10, 700}) board.update(at + t);
            auto g = canvas();
            board.draw(*g);
            const auto all = g->elements();
            return int(std::count_if(all.begin(), all.end(), [](const auto& e) { return e.kind == "text"; }));
        };
        const auto pack = toasts.downloadToken();
        toasts.download(pack, 1, 2, 30, 100);
        const int lobby = lines(toasts, 7000);
        world.unsecureServer(), world.inherit(toasts);
        const bool moved = !toasts.visible() && world.visible();
        const int together = lines(world, 7800);
        world.download(pack, 2, 2, 60, 100);
        check(lobby == 2 && moved && together > lobby && lines(world, 8600) == together, "로비의 알림에 이어서 적는다: " + std::to_string(lobby) + " " + std::to_string(together));
        world.downloadFinished(pack, 0, 2), lines(world, 9400);
        check(lines(world, 10200) == together - lobby && std::uint64_t(world.downloadToken()) == std::uint64_t(pack) + 1, "다 받으면 그것만 사라진다");
    }
    const fs::path hello = kRoot / "home/addons/hello/main.lua";
    put(hello, "hud.toast{title='x',icon='textures/dot.png'} hud.bar('left',9,function() end) hud.debug(function() end) hud.before('hud',function() end) client.on('toast',function() end)");
    auto& early = w.view("hello").on;
    early.start(), toasts.update(8000);
    check(toasts.visible() && C::debug && C::toast && !early.script->errors && !w.textures.empty() && w.textures.back().find("/hello/") != std::string::npos, "main.lua 를 읽는 동안에도 모두 부를 수 있다");
    put(hello, "hud.bar('left',9,function() drawn=(drawn or 0)+1 end)"), early.start(), toasts.update(8100);
    check(!toasts.visible() && !C::debug && !C::toast, "다시 읽으면 옛것은 남지 않는다");
    auto& idle = w.view("hello");
    const auto due = [&] { early.ticks++, early.due = true; return idle.frame(2, true); };
    draw(Hud::Health), due();
    const bool busy = due();
    ask(*early.script, "for i=1,3 do hud.bar('left',1,function() end):show(false) end"), early.changes.bars.begin()->second.shown = false, early.updateHud(hud), idle.frame(2, true);
    check(busy && !due(), "보이는 줄은 틱마다 다시 그리게 하고, 감춘 줄은 그러지 않는다");
    ask(*early.script, "hud.toast{title='x'}"), w.feed.hud.guests.clear();
    w.place.toasts = nullptr, early.stale = true, w.feed.hud.guests = addons::chat(w.place);
    for (int t : {8200, 8300}) toasts.update(t);
    check(!toasts.visible(), "뒤에 있던 세션의 알림도 다시 읽으면 사라진다");
    put(hello, kHello), early.start(), w.place.toasts = &toasts, w.feed.hud.guests.clear(), w.feed.hud.guests = addons::chat(w.place);
    ask(b, "hud.toast{title='x'} hud.bar('left',9,function() end) hud.debug(function() end) hud.before('chat',function() end)"), toasts.update(9000);
    const bool up = toasts.visible() && C::debug;
    b.stop(true), toasts.update(9100);
    check(up && !toasts.visible() && !C::debug && hud.custom->rows[0].size() == 15 && hud.custom->entries[P::Chat].before.empty(), "애드온이 멎으면 모두 물러난다");
    ask(a, "for name in ('crosshair hotbar'):gmatch('%S+') do hud.before(name,nil) end");
    a.owner.changes.bars.clear(), a.owner.updateHud(hud);
    w.place.toasts = nullptr, w.feed.hud.guests = addons::chat(w.place);
    w.in = before;
    check(a.errors == errors && !a.off && !b.off, "틀린 것 없이 끝났다");
}

static void hudExamples(Desktop& d, addons::Link& link) {  // 예제 vitals 와 aim. 설정은 값만 흉내 낸다
    auto& w = d.w;
    auto& hud = w.feed.hud;
    const HudInput before = w.in;
    w.in = {}, w.in.attack = HudInput::Attack::Off;
    auto& at = w.view("hello").on;
    const auto run = [&](const std::string& id, const std::string& prelude) -> lua::Script& {
        std::ifstream in(project / "examples/addons" / id / "main.lua");
        const std::string code{std::istreambuf_iterator<char>(in), {}};
        check(!code.empty(), "예제: " + id);
        put(kRoot / "home/addons/hello/main.lua", "function setting(id) return values[id] end " + prelude + code), at.start();
        return *at.script;
    };

    lua::Script& v = run("vitals", "values={warn=10} sent,room=0,true hud.toast=function() sent=sent+1 return room end ");
    auto& bag = w.play.inventory;
    ItemStack &hand = bag.item(bag.selected()), &other = bag.item(40);
    const ItemStack held = hand, off = other;
    const auto worn = [](const char* id, int damage) {
        ItemStack s = newItemStack(id);
        Nbt n;
        n.type = Nbt::Int, n.integer = damage, s.components["minecraft:damage"] = n;
        return s;
    };
    const auto sent = [&](const char* first = "") { ask(v, first); for (int i = 0; i < 3; i++) link.tick(); return ask(v, "return sent"); };
    hand = worn("minecraft:diamond_pickaxe", 1550), other = worn("minecraft:diamond_pickaxe", 3);
    check(sent() == "1", "낡은 것과 새것을 두 손에 들어도 한 번만 알린다: " + ask(v, "return sent"));
    hand = worn("minecraft:diamond_sword", 1550);
    check(sent("room=false") == "4" && sent("room=true") == "5" && sent() == "5", "자리가 없어 못 띄운 것은 띄울 때까지 다시 한다");
    hand = worn("minecraft:diamond_pickaxe", 1550);
    check(sent() == "5", "번갈아 들어도 되풀이하지 않는다");
    hand = worn("minecraft:diamond_pickaxe", 0), sent(), hand = worn("minecraft:diamond_pickaxe", 1550);
    check(sent() == "6", "고친 다음에 다시 닳으면 또 알린다");
    hand = held, other = off;
    check(!v.errors, "vitals 에 오류가 없다");

    lua::Script& aim = run("aim", "values={shape=1,color=1,size=8,width=2,gap=3,invert=true,spread=true,target=true,hit=true} charge=1 player.attack_charge=function() return charge end window.size=function() return 1280,720 end ");
    int edge = 0;  // 맨 왼쪽
    const auto drawn = [&](const std::string& change) {  // 파이프라인마다 네모가 몇 개인가와 맨 왼쪽 위
        ask(aim, change), link.tick(), w.frame();
        GuiGraphics g(1280, 720, 2, w.atlas, w.fonts, w.font, w.language);
        hud.draw(g, w.in, Hud::Crosshair);
        std::string out;
        for (const auto& one : GuiRenderer().prepare(g).draws) out += one.pipeline + std::to_string(one.quads) + " ";
        edge = 640;
        for (const auto& e : g.elements()) edge = std::min(edge, e.bounds.x);
        return out;
    };
    const auto cross = drawn("");
    const int still = edge;
    drawn("charge=0");
    check(still == 314 && edge == 310, "때린 다음에는 벌어진다: " + std::to_string(still) + " " + std::to_string(edge));
    ask(aim, "charge=1");
    const auto whole = drawn("values.gap=0"), solid = drawn("values.invert=false"), point = drawn("values.shape=2"), circle = drawn("values.shape=3");
    check(cross == "gui_invert4 " && whole == "gui_invert5 " && solid == "gui5 " && point == "gui32 " && circle == "gui32 ", "십자, 점, 원: " + cross + whole + solid + point + circle);
    aim.fire(lua::Script::Key, [](lua_State* l) { return lua_pushliteral(l, "draw"), lua_pushboolean(l, 1), 2; });
    check(bool(d.now), "그리는 화면");
    if (!d.now) return;
    d.draw(), d.click(320, 180), d.click(330, 180), d.click(340, 180), d.click(340, 180, 3), d.click(5, 5);
    w.host.open(nullptr), d.leaving.clear();
    check(ask(aim, "local d,n=save.get().dots,0 for i=1,225 do n=n+(d[i] and 1 or 0) end return n..tostring(d[113])..tostring(d[114])") == "2truetrue" && drawn("values.shape=4") == "gui2 ", "눌러 그린 두 점이 저장되고 조준점이 된다: " + drawn(""));
    aim.fire(lua::Script::Attack, [](lua_State* l) { return lua_newtable(l), lua_pushliteral(l, "entity"), lua_setfield(l, -2, "type"), 1; });
    check(drawn("") == "gui6 ", "맞힌 표시");
    check(!aim.errors, "aim 에 오류가 없다");
    put(kRoot / "home/addons/hello/main.lua", kHello), at.start();
    w.in = before;
}

static void encoding(lua::Script& a) {  // 정답은 표준 문서의 것: RFC 1321, RFC 3174, FIPS 180-4, RFC 4231, RFC 7748, NIST SP 800-38A 와 GCM 규격의 시험 14~16
    const auto same = [&](const std::string& what, const std::string& code) { const auto got = ask(a, code); check(got == "true", what + ": " + got); };
    ask(a, "h=bytes.unhex function is(v,x) return v~=nil and bytes.hex(v)==x end return 1");
    same("해시", "return is(crypto.hash('md5','abc'),'900150983cd24fb0d6963f7d28e17f72') and is(crypto.hash('sha1','abc'),'a9993e364706816aba3e25717850c26c9cd0d89d') and "
        "is(crypto.hash('sha256','abc'),'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad') and "
        "is(crypto.hash('sha384','abc'),'cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7') and "
        "is(crypto.hash('sha512','abc'),'ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f')");
    same("HMAC", "return is(crypto.hmac('sha256','Jefe','what do ya want for nothing?'),'5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843')");
    same("X25519", "local a,b=h'a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4',h'e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c' "
        "return is(crypto.agree(a,b),'c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552') and crypto.agree(a,('\\0'):rep(32))==nil");
    same("두 쪽이 만든 열쇠가 같다", "local a,A=crypto.keypair() local b,B=crypto.keypair() return #a==32 and #A==32 and a~=b and crypto.agree(a,B)==crypto.agree(b,A) and #crypto.random(12)==12 and crypto.random(16)~=crypto.random(16)");
    ask(a, "K=h'feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308' N=h'cafebabefacedbaddecaf888' "
           "P=h'd9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255' "
           "C='522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662898015ad' return 1");
    same("AES-GCM", "local z=('\\0'):rep(32) return is(crypto.seal(z,z:sub(1,12),z:sub(1,16)),'cea7403d4d606b6e074ec5d3baf39d18d0d1c8a799996bf0265b98b5d48ab919') and "
        "is(crypto.seal(K,N,P),C..'b094dac5d93471bdec1a502270e3cc6c') and crypto.open(K,N,crypto.seal(K,N,P))==P and crypto.open(K,N,crypto.seal(K,N,''))==''");
    same("AES-GCM 의 함께 지키는 글", "local extra=h'feedfacedeadbeeffeedfacedeadbeefabaddad2' local s=crypto.seal(K,N,P:sub(1,60),extra) "
        "return is(s,C:sub(1,120)..'76fc6ece0f4e1768cddf8853bb2d551b') and crypto.open(K,N,s,extra)==P:sub(1,60) and crypto.open(K,N,s)==nil");
    same("고친 것과 다른 열쇠는 열리지 않는다", "local s=crypto.seal(K,N,'hello') return crypto.open(K,N,s:sub(1,-2)..'x')==nil and crypto.open(crypto.random(32),N,s)==nil and crypto.open(K,N,'short')==nil and #crypto.seal(K:sub(1,16),N,'')==16");
    same("AES-CBC", "local k,iv,p=h'603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4',h'000102030405060708090a0b0c0d0e0f',h'6bc1bee22e409f96e93d7e117393172a' local s=crypto.encrypt(k,iv,p) "
        "return #s==32 and is(s:sub(1,16),'f58c4c04d6e5f1ba779eabfb5f7bfbd6') and crypto.decrypt(k,iv,s)==p and crypto.decrypt(k,iv,'')==nil and crypto.decrypt(k,iv,'123')==nil and crypto.decrypt(k,iv,crypto.encrypt(k,iv,''))==''");
    same("RSA 서명과 봉하기", "local pub=bytes.unbase64'MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQDIo1tYH3mXALrwFROio184f8Ku7ZONhdR2R0D7PAOC3FYe82eYYzB8QIGS+RH0YOx7uyl9Pg+rMltprcioLm7dYQwIPcr6IBJRD8mJmMm6Br/+RPu01b+PMyP1F/hQ6tijJfwOUERhaMggt9h9GEiu+Kp44kb60iK2ynUii8hhpwIDAQAB' "
        "local sign=bytes.unbase64'EWblySjV+E7qJjvRG9htowxwdMij9pTrAXb/IpJSXBBO/aQS74CxvBO6mxXsUyN0pBUdvzJ3oJpLucd5TE0BdZGfUCiAudTC0UakasCAz0/jM0CtDvyt6Vtt1dJr9c5OgUV8ALMz/owG+dMgRTIr4gOe11vgc4t3AijXjWuDGbY=' "
        "return crypto.verify(pub,'hello',sign) and not crypto.verify(pub,'hellp',sign) and not crypto.verify(pub,'hello','') and #crypto.rsa(pub,'secret')==128 and not pcall(crypto.rsa,'junk','x') and not pcall(crypto.rsa,pub,('x'):rep(200))");
    for (const std::string call : {"crypto.random(0)", "crypto.random(65537)", "crypto.hash('sha3','x')", "crypto.hash('md5',1)", "crypto.agree('x','y')", "crypto.seal('short',N,'x')", "crypto.seal(K,'short','x')", "crypto.encrypt(K,N,'x')",
                                   "crypto.hash('md5',('x'):rep(1048577))", "bytes.pack('nope',1)", "bytes.pack('nbt',{})", "bytes.pack('byte',128)", "bytes.pack('varint',1.5)", "bytes.pack('bool',1)", "bytes.pack('uuid','x')", "bytes.pack('int')",
                                   "bytes.unpack('int','abc')", "bytes.unpack('text','\\5ab')", "bytes.unpack('varint',('\\255'):rep(6))", "bytes.unpack('nbt','\\12')", "bytes.compress('x','rar')", "bytes.decompress('x','zlib',0)"})
        check(ask(a, "return pcall(function() return " + call + " end)").rfind("false", 0) == 0, "거절: " + call);

    same("글로 바꾸기", "return bytes.hex('\\0\\255k')=='00ff6b' and bytes.unhex('00FF6b')=='\\0\\255k' and bytes.unhex('0')==nil and bytes.unhex('zz')==nil and "
        "bytes.base64('\\251\\255\\1')=='+/8B' and bytes.base64('\\251\\255\\1',true)=='-_8B' and bytes.unbase64('-_8B')=='\\251\\255\\1' and bytes.base64('ab')=='YWI=' and bytes.base64('ab',true)=='YWI' and bytes.unbase64('YWI')=='ab' and bytes.unbase64('Y')==nil and bytes.unbase64('a b=')==nil");
    same("누르고 풀기", "local t=('hello '):rep(500) for _,k in ipairs{'raw','zlib','gzip'} do local s=bytes.compress(t,k) if #s>=200 or bytes.decompress(s,k)~=t or bytes.decompress(s,k,100)~=nil then return k end end "
        "return bytes.decompress(h'1f8b08080000000002ff612e74787400cb48cdc9c957c84090008088f9e511000000','gzip')=='hello hello hello' and bytes.decompress('junk','gzip')==nil and bytes.decompress('junk')==nil and bytes.decompress(h'1f8b08080000000002ff612e74787400cb48cdc9c957c84090008088f9e611000000','gzip')==nil");
    same("통신 모양으로 묶기", "return is(bytes.pack('varint text bool',300,'hi',true),'ac0202686901') and is(bytes.pack('pos',1,2,3),'0000004000003002') and is(bytes.pack('varlong',-1),'ffffffffffffffffff01') and is(bytes.pack('short float',-2,1),'fffe3f800000')");
    same("묶은 그대로 풀리기", "local all='bool byte ubyte short ushort int long float double varint varlong text bytes uuid pos rest' local id='069a79f4-44e9-4726-a5be-fca90e38aaf5' "
        "local v={false,-128,255,-32768,65535,-2147483648,math.mininteger,0.5,1e300,-1,math.maxinteger,'한글','\\0\\1',id,-33554432,-2048,33554431,'end'} local s=bytes.pack(all,table.unpack(v)) local got=table.pack(bytes.unpack(all,s)) "
        "if got.n~=#v+1 or got[got.n]~=#s+1 then return got.n end for i=1,#v do if got[i]~=v[i] then return i end end return select(1,bytes.unpack('byte',s,2))==-128");
    same("NBT 풀기", "local t,at=bytes.unpack('nbt',h'0a0100016101080001730002686909000178030000000200000005000000060b000179000000010000000700') return t.a==1 and t.s=='hi' and #t.x==2 and t.x[2]==6 and t.y[1]==7 and at==45");
}

struct FakeWindow final : addons::WindowHost {
    std::string told, chosen;
    Mode now_ = Windowed;
    Habits habit;
    Mode mode() const override { return now_; }
    void mode(Mode m) override { now_ = m, told += std::string("mode ") + kModes[m] + ";"; }
    void start(const std::string& addon, When when, std::optional<Mode> m) override { told += (when == Entering ? "join " : "start ") + addon + " " + (m ? kModes[*m] : "nil") + ";"; }
    std::vector<Monitor> monitors() const override { return {{"One", "One", 2560, 1440, 143.9f, true}, {"One #2", "One", 1920, 1080, 60, false}}; }
    std::string monitor() const override { return chosen; }
    bool monitor(const std::string& id) override { return id.empty() || id == "One #2" ? chosen = id, true : false; }
    void habits(const Habits& h) override { habit = h; }
    std::pair<int, int> size() const override { return {1280, 720}; }
    void flash() override { told += "flash;"; }
    void option(const std::string& name, const std::string& value) override { told += name + "=" + value + ";"; }
};
static void gameWindow(Desktop& d, lua::Script& a, lua::Script& b) {
    using C = addons::Controls;
    FakeWindow fake;
    auto* before = std::exchange(addons::WindowHost::now, nullptr);
    check(ask(a, "return window.mode()=='windowed' and #window.monitors()==0 and window.monitor()==nil and window.size()==0") == "true", "창이 없는 곳에서도 부를 수 있다");
    addons::WindowHost::now = &fake;
    for (const char* call : {"window.mode('borderless')", "window.monitor('One #2')"})
        check(ask(a, std::string("local ok,why=pcall(function() ") + call + " end) return not ok and why:find('a key, a click or a command')~=nil") == "true" && fake.told.empty(), std::string("시키지 않았는데 바꾸지 못한다: ") + call);
    a.inKey = true;
    check(ask(a, "window.mode('borderless') return window.mode()") == "borderless" && fake.told == "mode borderless;", "키를 누른 동안에는 바꾼다");
    check(ask(a, "return window.monitor('One #2') and window.monitor()=='One #2' and not window.monitor('Two') and window.monitor(nil) and window.monitor()==nil") == "true", "모니터 고르기");
    check(ask(a, "return pcall(window.mode,'full')") == "false" && ask(a, "return pcall(window.mode,1)") == "false" && ask(a, "return pcall(window.mode,nil)") == "false", "모르는 모양");
    a.inKey = false, a.runningCommand = true;
    check(ask(a, "window.mode('exclusive') return window.mode()") == "exclusive", "명령어로도 바꾼다");
    a.runningCommand = false, fake.told.clear();
    check(ask(a, "local m=window.monitors() return #m==2 and m[1].current and not m[2].current and m[2].id=='One #2' and m[2].name=='One' and m[2].width==1920 and m[2].height==1080 and m[2].rate==60 and m[1].x==0 and m[2].y==0") == "true", "모니터의 칸");
    ask(a, "window.start('windowed') window.start(nil) window.flash()");
    ask(a, "window.start('borderless',{join=true}) window.start(nil,{join=true}) window.start('exclusive',{join=false}) window.start(nil,nil)");
    check(ask(a, "return pcall(window.start,'borderless',true)") == "false" && ask(a, "return pcall(window.start,'borderless',{join=1})") == "false" && ask(a, "return pcall(window.start)") == "false", "들어갈 때의 모양: 잘못된 값");
    check(fake.told == "start kit windowed;start kit nil;flash;join kit borderless;join kit nil;start kit exclusive;start kit nil;" && ask(a, "local w,h=window.size() return w==1280 and h==720") == "true", "켤 때의 모양, 깜박임, 크기: " + fake.told);
    ask(a, "window.grab(true) window.minimize(false) window.title('Mine')"), ask(b, "window.minimize(true)");
    check(fake.habit.grab && fake.habit.minimize == true && fake.habit.title == "Mine", "버릇은 여럿을 모은다");
    ask(b, "window.minimize(nil)"), ask(a, "window.grab(false) window.title(nil)");
    ask(a, "window.background_fps(30)"), ask(b, "window.background_fps(15)");
    check(C::backgroundFps == 15 && ask(a, "return pcall(window.background_fps,4)") == "false" && ask(a, "return pcall(window.background_fps)") == "false", "뒤에 있을 때의 프레임은 작은 것이 이긴다");
    ask(b, "window.background_fps(nil)");
    check(C::backgroundFps == 30 && (ask(a, "window.background_fps(nil)"), C::backgroundFps == 0), "거두기");
    ask(a, "screen.server_address(true) screen.confirm_leave(true)"), ask(b, "screen.server_address(false) screen.confirm_leave(false)");
    check(C::serverAddress && C::confirmLeave && ask(a, "return pcall(screen.confirm_leave)") == "false", "하나라도 켜면 켠다");
    {   // 나가기 전에 묻기
        int left = 0;
        const auto normal = std::exchange(d.w.host.disconnect, [&] { left++; });
        const auto lowest = [&](int x) {  // 그 세로줄에서 가장 아래의 단추를 누른다
            const Screen* was = d.now.get();
            const int prior = left;
            for (int y = 358; y > 0 && d.now.get() == was && left == prior; y -= 4) d.click(x, y);
            return d.now.get() != was;
        };
        const auto paused = [&] { d.w.host.open(menus::pause(d.w.host)), d.draw(); };
        paused();
        check(lowest(320) && !left && d.now && ask(a, "return screen.title()") != "", "연결 끊기를 누르면 묻는다");
        check(lowest(400) && !left && d.now && std::string(d.now->panel().name) == "pause", "취소하면 일시 정지 화면으로");
        paused();
        check(lowest(320) && !lowest(240) && left == 1, "나가겠다고 하면 나간다");
        C::confirmLeave = false, left = 0, paused();
        check(!lowest(320) && left == 1, "아무도 묻지 않으면 바로 나간다");
        d.w.host.disconnect = normal, d.w.host.open(nullptr);
    }
    ask(a, "screen.server_address(false) screen.confirm_leave(false)");
    check(!C::serverAddress && !C::confirmLeave, "끄면 처음으로");
    check(C::packScreen && ask(a, "client.pack_screen(false) return pcall(client.pack_screen)") == "false" && !C::packScreen, "팩을 다시 읽을 때 덮지 않기");
    ask(a, "client.pack_screen(true)");
    check(C::packScreen, "되돌리기");
    {   // 다시 읽기와 언어
        addons::PackHost packs;
        std::string did;
        packs.reload = [&] { did += "reload;"; }, packs.language = [&](const std::string& code) { did += code + ";"; };
        packs.languages = [] { return std::vector<addons::PackHost::Language>{{"en_us", "English", "US"}, {"ko_kr", "한국어", "대한민국"}}; };
        check(ask(a, "return #client.languages()") == "0" && ask(a, "return type(client.language())") == "string", "본체가 없는 곳에서도 부를 수 있다");
        addons::PackHost::now = &packs;
        check(ask(a, "return pcall(client.reload)").rfind("false", 0) == 0 && ask(a, "return pcall(client.language,'ko_kr')").rfind("false", 0) == 0 && did.empty(), "누르지 않았으면 다시 읽지 않는다");
        a.inKey = true;
        check(ask(a, "client.reload() local l=client.languages() return tostring(client.language('ko_kr'))..tostring(client.language('xx_xx'))..l[2].code..l[2].name..l[2].region") == "truefalseko_kr한국어대한민국" && did == "reload;ko_kr;", "키를 누른 동안에는 된다");
        a.inKey = false, addons::PackHost::now = nullptr;
    }
    check(ask(a, "local t,p=client.time(),client.time(true) return math.type(client.time(0))=='integer' and math.type(t)=='integer' and math.type(p)=='float' and p-t>=0 and p-t<1000") == "true", "소수점까지의 시각");
    {
        Game& game = d.w.game;
        const bool was = std::exchange(game.reducedDebug, true);
        const std::string on = ask(a, "return server.reduced_debug()");
        game.reducedDebug = was;
        check(on == "true" && ask(a, "return server.reduced_debug()") == (was ? "true" : "false"), "서버가 좌표를 감추게 했나");
    }
    check(!fake.habit.grab && fake.habit.minimize == false && fake.habit.title.empty(), "버릇을 물린다");
    ask(a, "window.minimize(nil) window.grab(true)");

    // 게임 설정
    fake.told.clear();
    check(ask(a, "return options.get('gamma')==0.5 and options.get('renderDistance')==12 and options.get('ao')==true and options.get('renderClouds')=='true' and options.get('fov')==0") == "true", "설정을 제 꼴로 읽는다");
    ask(a, "options.set('gamma',1) options.set('renderDistance',8) options.set('ao',false) options.set('renderClouds','fast') options.set('soundCategory_music',.25) options.set('ao',true)");
    check(fake.told == "gamma=1.0;renderDistance=8;ao=false;renderClouds=\"fast\";soundCategory_music=0.25;", "바뀌는 것만 옵션의 모양으로 맡긴다: " + fake.told);
    for (const char* call : {"options.set('gamma',2)", "options.set('gamma','x')", "options.set('renderDistance',1)", "options.set('ao',1)", "options.set('renderClouds','many')", "options.get('lastServer')", "options.set('resourcePacks','[]')",
                             "options.get('key_key.jump')", "options.get('nope')", "options.set('fullscreen',true)", "options.get('equilient.zoom')", "options.set('gamma')"})
        check(ask(a, std::string("return pcall(function() return ") + call + " end)").rfind("false", 0) == 0, std::string("거절: ") + call);
    const std::string limits = ask(a, "local a,b=options.range('renderDistance') local c,d=options.range('soundCategory_music') local e,f=options.range('fov') return table.concat({a,b,c,d,e,f},' ')..' '..tostring(options.range('ao'))..' '..table.concat(options.range('renderClouds'),' ')");
    check(limits == "2 32 0 1 -1 1 nil false fast true", "설정의 범위와 고를 것: " + limits);
    check(ask(a, "local n=options.names() local has={} for _,v in ipairs(n) do has[v]=true end return #n>50 and has.gamma and has.guiScale and not has.lastServer and not has['key_key.jump']") == "true", "이름의 목록");
    addons::WindowHost::now = before;
    (void)d;
}

static void gameFacts(Desktop& d, lua::Script& a, addons::Link& link) {  // 게임이 이미 아는 것 읽기: 점수판, 보스 막대, 접속자, 엔티티, 블록의 내용, 태그, 상자의 숫자, 월드
    namespace in = packets::play_in;
    auto& w = d.w;
    auto& game = w.game;
    auto& board = game.scoreboard;
    const auto yes = [&](const char* code, const std::string& what) {
        const std::string got = ask(a, code);
        check(got == "true", what + ": " + got);
    };
    const auto text = [](Writer& to, std::string_view s) -> Writer& { return to.u8(Nbt::String).u16(int(s.size())).raw(s.data(), s.size()); };
    const int errors = a.errors;
    ask(a, "function colors(parts) local t={} for i,p in ipairs(parts) do t[i]=('%s/%x'):format(p.text,p.color or 0) end return table.concat(t,' ') end");

    // 점수판
    yes("return server.scoreboard()==nil and server.scoreboard('list')==nil and server.team('red')==nil", "걸린 점수판도 팀도 없다");
    check(ask(a, "return pcall(server.scoreboard,'side')").rfind("false", 0) == 0 && ask(a, "return pcall(server.team)").rfind("false", 0) == 0, "모르는 자리, 없는 이름");
    board.teams["red"] = {parseSnbt(R"({text:"Reds",color:"red"})"), parseSnbt(R"({text:"[R] ",color:"gold"})"), parseSnbt(R"("!§a")"), 0, 0, 12, false, {}};
    board.handle(in::SET_PLAYER_TEAM, Reader(Writer().utf("red").u8(3).varint(1).utf("Tester").data), game.registries);
    board.objectives["main"] = {parseSnbt(R"({text:"SKY",color:"gold",extra:[{text:"BLOCK",color:"aqua"}]})"), {}, 0}, board.slots[1] = "main";
    auto& scores = board.scores["main"];
    scores["Tester"] = {3, {}, {}}, scores["b"] = {7, parseSnbt(R"({text:"Purse: 12",color:"green"})"), parseSnbt(R"({type:"minecraft:blank"})")};
    scores["A"] = {7, {}, parseSnbt(R"({type:"minecraft:fixed",value:{text:"ok",color:"blue"}})")}, scores["#gone"] = {99, {}, {}};
    yes(R"lua(
        local s=server.scoreboard()
        local one,two,me=s.lines[1],s.lines[2],s.lines[3]
        return s.name=="main" and s.title=="SKYBLOCK" and colors(s.title_parts)=="SKY/ffaa00 BLOCK/55ffff" and #s.lines==3
          and one.owner=="A" and one.text=="A" and one.score==7 and one.value=="ok" and colors(one.value_parts)=="ok/5555ff"
          and two.owner=="b" and two.text=="Purse: 12" and colors(two.parts)=="Purse: 12/55ff55" and two.score==7 and two.value=="" and #two.value_parts==1 and two.value_parts[1].text==""
          and me.owner=="Tester" and me.text=="[R] Tester!" and colors(me.parts)=="[R] /ffaa00 Tester!/ff5555" and me.value=="3" and colors(me.value_parts)=="3/ff5555"
    )lua", "옆 점수판: 점수와 이름의 차례, 감춘 것, 팀의 꾸밈, 서버가 정한 글과 숫자");
    for (int i = 0; i < 20; i++) scores["n" + std::to_string(i)] = {-i, {}, {}};
    yes("local s=server.scoreboard('sidebar') return #s.lines==15 and s.lines[15].owner=='n11'", "화면처럼 열다섯 줄");
    board.objectives["mine"] = {parseSnbt(R"("Reds only")"), {}, 0}, board.slots[3 + 12] = "mine";
    yes("local s=server.scoreboard() return s.title=='Reds only' and #s.lines==0", "내 팀의 색에 따로 건 것이 먼저다");
    board.slots[3 + 12].clear();
    board.objectives["kills"] = {parseSnbt(R"("Kills")"), {}, 0}, board.slots[0] = board.slots[2] = "kills", board.scores["kills"]["Tester"] = {4, {}, {}};
    yes("local l,b=server.scoreboard('list'),server.scoreboard('below_name') return l.lines[1].value=='4' and colors(l.lines[1].value_parts)=='4/ffff55' and b.title=='Kills' and colors(b.lines[1].value_parts)=='4/0'", "목록과 이름 밑의 점수");
    yes(R"lua(
        local t=server.team("red")
        return t.name=="red" and t.text=="Reds" and colors(t.parts)=="Reds/ff5555" and t.prefix=="[R] " and #t.prefix_parts==1 and t.suffix=="!" and t.color==0xff5555
          and #t.members==1 and t.members[1]=="Tester" and player.team()=="red"
    )lua", "팀과 내 팀");

    // 보스 막대, 접속자 목록
    Writer bar;
    text(bar.uuid({1}).varint(0), "Dragon").f32(.25f).varint(5).varint(2).u8(0), w.feed.handle(in::BOSS_EVENT, Reader(bar.data), 0);
    Writer second;
    text(second.uuid({2}).varint(0), "Raid").f32(1).varint(2).varint(0).u8(0), w.feed.handle(in::BOSS_EVENT, Reader(second.data), 0);
    Writer tab;
    text(text(tab, "Welcome\nhere"), ""), w.feed.handle(in::TAB_LIST, Reader(tab.data), 0), w.feed.tick();
    yes(R"lua(
        local b,t=server.bossbars(),server.tab_list()
        return #b==2 and b[1].text=="Dragon" and b[1].parts[1].text=="Dragon" and b[1].progress==.25 and b[1].color=="purple" and b[1].notches==10 and b[2].color=="red" and b[2].notches==0
          and t.header=="Welcome\nhere" and #t.header_parts==1 and t.footer==nil and t.footer_parts==nil
    )lua", "보스 막대, 목록의 머리글과 바닥글");
    {  // 레지스트리에 없는 채팅 종류를 내용째 보낸다 (ChatType.DIRECT_STREAM_CODEC)
        Writer said;
        text(said, "hi").varint(0);
        for (int i = 0; i < 2; i++) said.utf("%s: %s").varint(2).varint(0).varint(2).u8(Nbt::Compound).u8(Nbt::End);
        text(said, "Bob").u8(0), w.feed.handle(in::DISGUISED_CHAT, Reader(said.data), 0), w.frame();
        check(w.line(0) == U"Bob: hi", "내용째 온 채팅 종류");
    }
    const auto add = [&](std::uint8_t id, const char* name) -> packet::PlayerInfo& {
        auto& p = game.players[Uuid{id}];
        p.id = {id}, p.listed = true, p.profile = parseSnbt(std::string("{name:\"") + name + "\"}");
        return p;
    };
    add(1, "zed").gameMode = 3, add(2, "Bob").displayName = parseSnbt(R"({text:"[VIP] Bob",color:"yellow"})"), add(3, "amy").latency = 9, add(4, "Top").listOrder = 5, add(5, "npc").listed = false;
    game.players[Uuid{4}].displayName = parseSnbt(R"({text:"Top",click_event:{action:"run_command",command:"help"}})");  // 서버는 / 를 빼고 보내기도 한다
    game.players[game.myUuid].gameMode = 1;
    yes(R"lua(
        assert(server.players()[1].text==nil)
        local all,names=server.players{text=true},{}
        for i,p in ipairs(all) do names[i]=p.name end
        local top,amy,bob,me,zed=table.unpack(all)
        return table.concat(names," ")=="Top amy Bob Tester zed" and amy.ping==9 and amy.uuid=="03000000-0000-0000-0000-000000000000" and amy.gamemode=="survival" and amy.text=="amy" and not amy.team and not amy.score
          and bob.text=="[VIP] Bob" and colors(bob.parts)=="[VIP] Bob/ffff55" and me.text=="[R] Tester!" and me.team=="red" and me.score==4 and me.gamemode=="creative"
          and zed.gamemode=="spectator" and zed.parts[1].italic and not amy.parts[1].italic
          and top.parts[1].run=="/help" and pcall(chat.show,top.parts) and pcall(chat.show,server.scoreboard().lines[2].value_parts)
    )lua", "접속자: 화면의 차례, 보이는 이름, 팀, 점수. 조각은 그대로 되돌려 줄 수 있다");

    // 엔티티
    const auto type = [&](const char* name) { return game.registries.id("minecraft:entity_type", name); };
    const auto put = [&](int id, const char* name, const char* field, EntityValue value) -> Entity& {
        Entity& e = game.entities.add(id, type(name));
        if (field) e.data[std::size_t(entityField(field))] = std::move(value);
        return e;
    };
    Entity& sign = put(200, "text_display", "TextDisplay.DATA_TEXT_ID", parseSnbt(R"({text:"Shop\n",extra:[{text:"open",color:"green"}]})"));
    sign.uuid = {9, 9};
    put(201, "item", "ItemEntity.DATA_ITEM", newItemStack("minecraft:apple", 3)), put(202, "item_display", "ItemDisplay.DATA_ITEM_STACK_ID", newItemStack("minecraft:diamond")), put(203, "item_frame", "ItemFrame.DATA_ITEM", newItemStack("minecraft:stone"));
    const int log = game.blocks.defaultState("minecraft:oak_log");
    put(204, "block_display", "BlockDisplay.DATA_BLOCK_STATE_ID", log), put(205, "falling_block", nullptr, {}).spawnData = log, put(206, "falling_block", nullptr, {}).spawnData = 1 << 30;
    Entity &zombie = put(207, "zombie", "Zombie.DATA_BABY_ID", true), &horse = put(208, "horse", "Entity.DATA_CUSTOM_NAME", parseSnbt(R"({text:"Bolt",color:"aqua"})"));
    zombie.data[std::size_t(entityField("Entity.DATA_SHARED_FLAGS_ID"))] = 64, zombie.pos = {3, 65, 1}, zombie.old = {2.5, 65, 1}, zombie.onGround = true;
    zombie.vehicle = 208, horse.passengers = {207}, zombie.uuid = {8};
    board.handle(in::SET_PLAYER_TEAM, Reader(Writer().utf("red").u8(3).varint(1).utf(lua::uuidText(zombie.uuid)).data), game.registries);
    yes(R"lua(
        local t,i,d,f=world.entity(200),world.entity(201),world.entity(202),world.entity(203)
        return t.uuid=="09090000-0000-0000-0000-000000000000" and t.text=="Shop\nopen" and colors(t.parts)=="Shop\n/0 open/55ff55" and not t.item and not t.block and t.baby==nil
          and i.item.id=="minecraft:apple" and i.item.count==3 and not i.text and d.item.id=="minecraft:diamond" and f.item.id=="minecraft:stone"
    )lua", "글과 아이템: 디스플레이, 떨어진 것, 액자");
    yes(R"lua(
        local d,f=world.entity(204),world.entity(205)
        return d.block=="minecraft:oak_log" and d.state.axis=="y" and f.block==d.block and world.entity(206).block==nil and world.entity(207).block==nil
    )lua", "블록 디스플레이와 떨어지는 블록. 없는 상태 번호는 모르는 것");
    yes(R"lua(
        local z,h,c=world.entity(207),world.entity(208),world.entity(7)
        return z.baby and z.glowing and z.on_ground and z.vx==.5 and z.vy==0 and z.vehicle==208 and #z.passengers==0 and z.team=="red" and z.width>0 and z.height<1.2 and z.name_parts==nil
          and h.passengers[1]==207 and h.vehicle==nil and h.baby==false and h.name=="Bolt" and colors(h.name_parts)=="Bolt/55ffff" and h.height>1.5 and not h.glowing and not h.team
          and c.head.id=="minecraft:iron_helmet"
    )lua", "새끼, 빛, 탄 것과 태운 것, 팀, 크기, 이름의 꾸밈");
    yes("for _,e in ipairs(world.entities()) do if e.uuid or e.passengers or e.item or e.text then return false end end return #world.entities()>=10", "여럿을 훑는 것은 가볍다");

    // 블록 엔티티의 내용과 태그
    const auto tile = [&](BlockPos at, const char* block, const std::string& data) {
        game.world.setBlock(at, game.blocks.defaultState(std::string("minecraft:") + block));
        if (auto* e = const_cast<BlockEntity*>(game.world.blockEntity(at))) e->data = parseSnbt(data);
    };
    tile({20, 65, 4}, "oak_sign", R"({front_text:{messages:["Hi",{text:"Bob",color:"red"},"",""],color:"black",has_glowing_text:0b},back_text:{messages:["","","",""],color:"red",has_glowing_text:1b},is_waxed:1b})");
    tile({21, 65, 4}, "campfire", R"({Items:[{Slot:0b,id:"minecraft:beef",count:1},{Slot:1b,id:"minecraft:diamond_sword",count:1,components:{"minecraft:damage":5}}]})");
    yes(R"lua(
        local s,c=world.data(20,65,4),world.data(21,65,4)
        local front,second=s.front_text,c.Items[2]
        return #front.messages==4 and front.messages[1]=="Hi" and front.messages[2]=="Bob" and front.color=="black" and front.has_glowing_text==false and s.back_text.has_glowing_text and s.is_waxed==true
          and c.Items[1].Slot==0 and c.Items[1].id=="minecraft:beef" and second.Slot==1 and item.component(second,"damage")==5
          and next(world.data(10,65,-4))==nil and world.data(0,60,0)==nil and world.data(9999,65,4)==nil
    )lua", "표지판의 글, 모닥불의 아이템, 내용을 보내지 않는 상자, 블록 엔티티가 없는 곳");
    std::string deep = "1", wide = "[0";
    for (int i = 0; i < 40; i++) deep = "{a:" + deep + "}";
    for (int i = 0; i < 40000; i++) wide += ",0";
    for (const std::string& big : {"{a:" + deep + "}", "{a:" + wide + "]}"}) tile({22, 65, 4}, "oak_sign", big), yes("return not pcall(world.data,22,65,4)", "너무 깊거나 많은 내용");
    auto& reg = game.registries;
    reg.readTags(Reader(Writer().varint(3).utf("block").varint(2).utf("logs").varint(1).varint(reg.id("minecraft:block", "oak_log")).utf("burns").varint(1).varint(reg.id("minecraft:block", "oak_log"))
        .utf("entity_type").varint(1).utf("undead").varint(1).varint(type("zombie")).utf("worldgen/biome").varint(1).utf("is_flat").varint(1).varint(0).data));
    yes(R"lua(
        return world.tagged("block","minecraft:oak_log","minecraft:logs") and world.tagged("block","oak_log","burns") and world.tagged("block","stone","logs")==false and world.tagged("block","oak_log","nothing")==false
          and world.tagged("entity",world.entity(207).id,"undead") and world.tagged("biome",world.biome(),"is_flat") and world.tagged("item","apple","logs")==false and world.tagged("block","myaddon:none","logs")==nil
          and table.concat(world.tags("block","oak_log")," ")=="minecraft:burns minecraft:logs" and #world.tags("fluid","water")==0 and world.tags("block","nope")==nil
    )lua", "태그");
    for (const char* call : {"world.tagged('blocks','stone','logs')", "world.tagged('block','stone','#logs')", "world.tagged('block',1,'logs')", "world.tagged('block','stone')", "world.tags('block','Oak Log')", "world.tags()", "world.data(1,2)", "world.data(0/0,1,2)"})
        yes((std::string("return not pcall(function() ") + call + " end)").c_str(), std::string("거절 ") + call);

    // 플레이어와 월드
    BlockPhysics table;
    PlayerPhysics body(table);
    body.swimming = true, game.playerPhysics = &body, game.mayFly = true;
    w.play.inventory.cooldown(newItemStack("minecraft:ender_pearl"), 20), w.play.inventory.tick();
    yes(R"lua(
        local left,total=player.cooldown("ender_pearl")
        local none,zero=player.cooldown({id="minecraft:apple"})
        return player.uuid()=="07000000-0000-0000-0000-000000000000" and left==19 and total==20 and none==0 and zero==0 and player.cooldown(nil)==nil and not pcall(player.cooldown) and not pcall(player.cooldown,"nope")
          and player.swimming() and not player.gliding() and not player.flying() and player.can_fly() and not player.sneaking() and player.last_death()==nil
    )lua", "기다릴 시간, 헤엄, 날기");
    body.swimming = false, body.fallFlying = game.flying = true, game.lastDeath = GlobalPos{"minecraft:the_nether", {4, 5, -6}}, game.spawn = GlobalPos{"minecraft:overworld", {8, 64, 8}};
    yes("local x,y,z,where=player.last_death() local a,b,c,home=world.spawn() return x==4 and y==5 and z==-6 and where=='minecraft:the_nether' and b==64 and home=='minecraft:overworld' and player.gliding() and player.flying() and not player.swimming()", "마지막으로 죽은 곳과 나침반이 가리키는 곳, 겉날개");
    game.playerPhysics = nullptr, game.flying = game.mayFly = false;
    worldOptionsPacket(w.host, nullptr, {in::CHANGE_DIFFICULTY, Writer().varint(3).boolean(false).data});
    game.border.handle(in::SET_BORDER_CENTER, Reader(Writer().f64(16).f64(-8).data));
    game.border.handle(in::SET_BORDER_LERP_SIZE, Reader(Writer().f64(200).f64(100).varint(50).data));
    for (int i = 0; i < 25; i++) game.border.tick();
    game.simulationDistance = 5, w.feed.hardcore = true;
    yes("local b=world.border() return world.difficulty()=='hard' and world.hardcore() and b.x==16 and b.z==-8 and b.size==150 and b.target==100 and b.ticks==25 and server.view_distance()==8 and server.simulation_distance()==5",
        "난이도, 움직이는 경계, 시야 거리");
    w.feed.hardcore = false, game.border = {};

    // 열린 상자의 숫자
    auto& inv = w.play.inventory;
    const auto open = [&](const char* menu, std::initializer_list<int> values) {
        inv.open(9, menu);
        int i = 0;
        for (const int v : values) inv.handle({in::CONTAINER_SET_DATA, Writer().varint(9).u16(i++).u16(v).data});
        w.host.open(containerScreen(w.host));
    };
    yes("return screen.progress()==nil and screen.enchantments()==nil and screen.anvil_cost()==nil and screen.trades()==nil", "열린 상자가 없다");
    open("blast_furnace", {400, 1600, 25, 100});
    yes("local p=screen.progress() return p.done==.25 and p.left==75 and p.fuel==.25 and p.fuel_left==400 and screen.trades()==nil", "화로");
    open("furnace", {0, 0, 0, 200});
    yes("local p=screen.progress() return p.done==0 and p.left==0 and p.fuel==0 and p.fuel_left==0", "꺼진 화로");
    open("smoker", {0, 100, 25, 100});
    yes("local p=screen.progress() return p.done==.25 and p.left==0", "불이 꺼져 식는 중");
    open("brewing_stand", {100, 5, 400, 20});
    yes("local p=screen.progress() return p.done==.75 and p.left==100 and p.fuel==.25 and p.fuel_left==5", "양조기");
    const auto key = [](Writer& to, int kind, std::string_view name) -> Writer& { return to.u8(kind).u16(int(name.size())).raw(name.data(), name.size()); };
    Writer sharp;
    key(sharp.utf("enchantment").varint(1).utf("sharpness").boolean(true).u8(Nbt::Compound), Nbt::String, "description").u16(5).raw("Sharp", 5), key(sharp, Nbt::Int, "max_level").i32(5).u8(0);
    reg.readRegistryData(Reader(sharp.data)), w.language.entries["enchantment.level.4"] = "IV";
    open("enchantment", {8, 0, 30, 1234, 0, -1, -1, 4, -1, -1});
    yes(R"lua(
        local e=screen.enchantments()
        return #e==3 and e[1].needs==8 and e[1].cost==1 and e[1].id=="minecraft:sharpness" and e[1].level==4 and e[1].name=="Sharp IV" and e[2]==false and e[3].needs==30 and e[3].cost==3 and e[3].id==nil and screen.progress()==nil
    )lua", "마법부여대: 셋, 비어 있는 자리, 무엇인지 모르는 것");
    open("anvil", {}), inv.slot(0) = newItemStack("minecraft:diamond_sword"), inv.slot(2) = newItemStack("minecraft:diamond_sword");
    const auto cost = [&](int n) { return inv.handle({in::CONTAINER_SET_DATA, Writer().varint(9).u16(0).u16(n).data}), ask(a, "local cost,far=screen.anvil_cost() return cost..tostring(far)"); };
    game.gameMode = 0;
    const std::string cheap = cost(7);
    inv.slot(2) = {};
    check(cheap == "7false" && cost(7) == "0false" && cost(45) == "45true", "모루: 값, 결과가 없을 때, 너무 비쌀 때");
    game.gameMode = 1;
    inv.open(9, "merchant");
    const int emerald = reg.id("minecraft:item", "emerald"), apple = reg.id("minecraft:item", "apple"), book = reg.id("minecraft:item", "book");
    Writer deals;
    deals.varint(9).varint(2);
    deals.varint(emerald).varint(10).varint(0).varint(2).varint(apple).varint(0).varint(0).boolean(true).varint(book).varint(1).varint(0).boolean(false).i32(3).i32(12).i32(5).i32(-4).f32(.05f).i32(0);
    deals.varint(apple).varint(1).varint(0).varint(1).varint(emerald).varint(0).varint(0).boolean(false).boolean(true).i32(0).i32(16).i32(2).i32(0).f32(0).i32(0);
    inv.handle({in::MERCHANT_OFFERS, deals.varint(2).varint(30).boolean(true).boolean(true).data}), w.host.open(containerScreen(w.host));
    yes(R"lua(
        local t=screen.trades()
        local a,b=t[1],t[2]
        return #t==2 and #a.price==2 and a.price[1].id=="minecraft:emerald" and a.price[1].count==6 and a.price[2].id=="minecraft:book" and a.result.id=="minecraft:apple" and a.result.count==2
          and a.uses==3 and a.max_uses==12 and a.xp==5 and a.sold_out==false and #b.price==1 and b.sold_out and b.result.id=="minecraft:emerald"
    )lua", "주민의 거래: 깎인 값, 두 가지 값, 다 팔린 것");
    w.host.open(nullptr), inv.close(w.host.send);

    // 많아도 한 번의 부름 안에
    for (int i = 0; i < 300; i++) {
        Uuid id{200};
        id[1] = std::uint8_t(i), id[2] = std::uint8_t(i >> 8);
        auto& p = game.players[id];
        p.listed = true, p.profile = parseSnbt("{name:\"p" + std::to_string(i) + "\"}"), p.displayName = parseSnbt(R"({text:"[",extra:[{text:"VIP",color:"gold"},"] player"]})");
    }
    timing(a, "server.players 300", "return #server.players()", "305");
    timing(a, "server.players{text} 300", "return #server.players{text=true}", "305");
    timing(a, "server.scoreboard x 10", "for i=1,10 do server.scoreboard() end return true", "true");
    timing(a, "world.entity x 300", "for i=1,300 do world.entity(207) end return true", "true");

    link.event(addons::Leave);
    yes(R"lua(
        for _,f in ipairs{server.scoreboard,server.bossbars,server.players,server.tab_list,server.view_distance,server.simulation_distance,player.uuid,player.team,player.flying,player.can_fly,player.swimming,player.gliding,player.last_death,
                          world.difficulty,world.hardcore,world.border,world.spawn,screen.progress,screen.enchantments,screen.anvil_cost,screen.trades} do
          if select("#",f())~=1 or f()~=nil then return false end
        end
        return server.team("red")==nil and world.data(20,65,4)==nil and world.tagged("block","stone","logs")==nil and world.tags("block","stone")==nil and player.cooldown("apple")==nil
    )lua", "월드 밖에서는 모두 nil");
    link.event(addons::Join);
    check(a.errors == errors, "읽는 동안 난 오류는 없다");
    const packet::PlayerInfo me = game.players[game.myUuid];
    game.players.clear(), game.players[game.myUuid] = me, board = {}, game.simulationDistance = 0, game.lastDeath.reset(), game.spawn.reset();
    game.entities.handle(in::REMOVE_ENTITIES, Reader(Writer().varint(9).varint(200).varint(201).varint(202).varint(203).varint(204).varint(205).varint(206).varint(207).varint(208).data));
}

static void gameWidgets(Desktop& d, lua::Script& a) {  // 게임 화면의 위젯과 거기 온 키와 마우스 (이슈 12)
    using C = addons::Controls;
    using In = addons::ScreenInput;
    auto& w = d.w;
    FakeWindow fake;
    auto* before = std::exchange(addons::WindowHost::now, &fake);
    std::shared_ptr<Screen> layer;
    const auto show = [&] { return C::screen(w.host, *d.now, d.now->panel(), layer); };
    const auto open = [&](OptionPage page) {
        OptionHooks h;
        h.inGame = h.vulkanOnly = h.extras = true;
        if (layer) layer->closed(), layer.reset();
        w.host.open(optionScreen(w.host, page, h));
        return show();
    };
    const auto draw = [&] {
        GuiGraphics g(1280, 720, 2, w.atlas, w.fonts, w.font, w.language);
        d.now->draw(g, 5, 5, 0), layer->draw(g, 5, 5, 0);
    };
    const auto place = [&](const std::string& name) {  // 화면에서의 자리. 붙인 위젯(own)은 붙은 곳에서 잰 자리를 준다
        const std::string at = ask(a, "local g,f=" + name + ":get()," + (name == "own" ? "full:get()" : "{x=0,y=0}") + " return g.x+f.x..' '..g.y+f.y..' '..g.w..' '..g.h");
        GuiRect r;
        std::istringstream(at) >> r.x >> r.y >> r.w >> r.h;
        return r;
    };
    ask(a, R"lua(
      client.on("screen", function(info, s)
        game, page = s, info.type
        if info.type ~= "video" then return end
        full, exclusive = s:find("fullscreen"), s:find("exclusiveFullscreen")
        full:set{visible = false}
        exclusive:set{visible = false}
        local modes = {"windowed", "borderless", "exclusive"}
        own = s:choice{at = full, w = 310, text = "Window", options = modes, value = 1, on = function(i) window.mode(modes[i]) end}
        gamma = s:find("gamma")
      end)
      heard = ""
      client.on("screen_key", function(name, pressed, info) heard = heard .. name .. (pressed and "+" or "-") return name ~= "q" end)
      client.on("screen_click", function(x, y, button, pressed, info)
        heard = heard .. ("%d,%d,%d"):format(x, y, button) .. (pressed and "+" or "-") .. info.type
        if pressed then client.copy("clicked") window.mode("windowed") else late = pcall(client.copy, "late") end
        return button ~= 3
      end)
      client.on("screen_drag", function(x, y, button, dx, dy) heard = heard .. ("drag%d,%d"):format(dx, dy) end)
      client.on("screen_wheel", function(x, y, amount) heard = heard .. ("wheel%d"):format(amount) return false end)
    )lua");
    check(open(OptionPage::Video) && layer && ask(a, "return page") == "video", "설정의 쪽 이름");
    check(ask(a, "local g=full:get() return g.id..' '..g.kind..' '..tostring(g.visible)..' '..tostring(g.text)..' '..#game:widgets()").rfind("fullscreen choice false ", 0) == 0 &&
          ask(a, "return #game:widgets()>25 and game:find('nope')==nil and game:find('gui.done'):get().kind") == "button", "게임의 위젯을 이름으로 찾는다");
    draw();
    GuiRect mine = place("own"), theirs = place("full");
    check(mine.x == theirs.x && mine.y == theirs.y && mine.w == 310 && mine.h == 20 && ask(a, "return own:get().kind..own:get().value") == "choice1", "감춘 위젯의 자리에 놓인다");
    check(!d.now->pressed({double(theirs.x + 5), double(theirs.y + 5), 1}), "감춘 위젯은 눌리지 않는다");
    fake.told.clear();
    check(layer->pressed({double(mine.x + 200), double(mine.y + 5), 1}) && layer->released({double(mine.x + 200), double(mine.y + 5), 1}) && fake.told == "mode borderless;",
          "게임 화면에 붙인 위젯을 눌러 창의 모양을 바꾼다: " + fake.told);
    check(ask(a, "return pcall(window.mode,'windowed')").rfind("false", 0) == 0, "누르지 않았으면 여전히 바꾸지 못한다");
    check(!layer->scrolled(mine.x + 200, mine.y + 5, 0, -1) && d.now->scrolled(mine.x + 200, mine.y + 5, 0, -2), "휠은 목록의 것이다");
    draw();
    theirs = place("full");
    check(theirs.y < mine.y && place("own").y == theirs.y, "목록을 굴리면 따라간다");
    d.now->scrolled(320, 150, 0, -100), draw();
    const GuiRect gone = place("own");
    check(gone.y < 33 && !layer->pressed({double(gone.x + 200), double(gone.y + 5), 1}), "목록 밖으로 나간 것은 눌리지 않는다");
    d.now->scrolled(320, 150, 0, 100), draw();
    const int brightness = place("gamma").y, done = std::atoi(ask(a, "return game:find('gui.done'):get().y").c_str());
    check(ask(a, "return gamma:room(25) and not game:find('gui.done'):room(5)") == "true" && place("gamma").y == brightness + 25 &&
          std::atoi(ask(a, "return game:find('gui.done'):get().y").c_str()) == done, "목록에 빈 줄을 만든다");
    ask(a, "local g=gamma:get() gamma:set{x=g.x+3,y=g.y+4,w=60,text='Light',tooltip='Tip'}"), d.now->scrolled(320, 150, 0, -1), draw(), d.now->scrolled(320, 150, 0, 1), draw();
    check(place("gamma").y == brightness + 29 && place("gamma").w == 60 && ask(a, "return gamma:get().text") == "Light", "옮긴 줄은 굴려도 그 자리에서 움직인다");
    ask(a, "gamma:set{active=false}");
    check(ask(a, "return tostring(gamma:get().active)") == "false" && !d.now->pressed({double(place("gamma").x + 5), double(place("gamma").y + 5), 1}), "게임의 위젯 끄기");
    check(ask(a, "return pcall(own.set,own,{x=4,y=6,w=20}) and own:get().w") == "20" && (draw(), place("own").x == place("full").x + 4) && place("own").y == place("full").y + 6, "제 위젯도 옮긴다");
    check(ask(a, "local g=own:get() own:set{x=g.x,y=g.y,w=g.w,h=g.h} local n=own:get() return g.x==4 and g.y==6 and n.x==4 and n.y==6") == "true", "읽은 자리를 그대로 적으면 움직이지 않는다");

    // 누르기: 부른 함수가 끝난 다음에. 화면을 새로 놓는 동안과 필수 화면에서는 하지 않는다
    ask(a, "old=gamma");
    check(ask(a, "return game:find('gui.done'):press()") == "true" && !d.now, "완료를 누르면 닫힌다");
    layer->closed(), layer.reset();
    check(ask(a, "local ok,why=pcall(old.get,old) return not ok and why:find('closed screen')~=nil") == "true", "닫힌 화면의 위젯은 낡은 것이다");
    open(OptionPage::Main);
    check(ask(a, "return page") == "main" && ask(a, "vid=game:find('options.video') return vid:press()") == "true" && d.now && d.now->panel().type == "video", "게임의 단추로 다른 쪽을 연다");
    open(OptionPage::Packs);
    check(ask(a, "for _,p in ipairs(game:widgets()) do local g=p:get() if g.kind=='field' then return page..tostring(g.text)..tostring(pcall(p.set,p,{text='x'})) end end") == "packsnilfalse", "게임의 글자 칸에 적힌 것은 주지 않는다");
    if (layer) layer->closed(), layer.reset();
    w.host.open(menus::pause(w.host, {}));
    show();
    check(ask(a, "local p=game:find('menu.returnToGame') return p:get().kind..tostring(pcall(p.set,p,{visible=false}))..tostring(p:press())") == "buttonfalsefalse" && d.now, "나가는 데 필요한 화면은 볼 수만 있다");
    layer->closed(), layer.reset();
    ask(a, R"lua(
      pressed = ""
      client.on("screen", function(info, s)
        if info.name ~= "pause" then return end
        local leave = s:find("menu.disconnect")
        for name, at in pairs{under = {0, 24}, over = {0, 0}, near = {210, 20}} do s:button{at = leave, x = at[1], y = at[2], text = name, on = function() pressed = pressed .. name end} end
        s:button{x = 2, y = 300, w = 50, text = "left", on = function() pressed = pressed .. "left" end}
      end)
    )lua");
    w.host.open(menus::pause(w.host, {})), show(), draw();
    const GuiRect leave = place("game:find('menu.disconnect')");
    const auto hits = [&](int x, int y) { const MousePress at{double(x), double(y), 1}; return layer->pressed(at) && layer->released(at); };
    const int below = d.now->panel().below;
    const bool under = hits(leave.x + 100, leave.y + 30), left = hits(10, 310), over = hits(leave.x + 100, leave.y + 10), astride = hits(leave.x + 220, leave.y + 30);
    const std::string told = ask(a, "return pressed");
    check(below == leave.bottom() + 4 && under && left && !over && !astride && told == "underleft", "일시 정지 메뉴에서는 나가기 밑에도 놓는다. 게임의 단추 위나 그 줄에 걸친 것은 눌리지 않는다: " +
          std::to_string(below) + " " + std::to_string(leave.y) + " " + std::to_string(under) + std::to_string(left) + std::to_string(over) + std::to_string(astride) + " " + told);

    // 키와 마우스
    open(OptionPage::Sound);
    const auto say = [&](const In& in) { return C::input(w.host, *d.now, d.now->panel(), in); };
    w.copied.clear(), fake.told.clear();
    check(say({In::Key, 4}) && say({In::Key, 4, false}) && !say({In::Key, 20}) && ask(a, "return heard") == "a+a-q+", "화면에서 누른 키를 보고 막는다: " + ask(a, "return heard"));
    ask(a, "heard=''");
    check(say({In::Button, 1, true, 10, 20}) && say({In::Button, 1, false, 10, 20}) && !say({In::Button, 3, true, 1, 2}) && ask(a, "return heard") == "10,20,1+sound10,20,1-sound1,2,3+sound", "누른 자리와 단추");
    check(w.copied.size() == 2 && w.copied[0] == "clicked" && fake.told == "mode windowed;mode windowed;" && ask(a, "return tostring(late)") == "false", "누른 때에만 플레이어가 시킨 것으로 친다");
    ask(a, "heard=''");
    check(say({In::Drag, 1, true, 10, 20, 3, 4}) && !say({In::Wheel, 0, true, 1, 1, 0, 2}) && ask(a, "return heard") == "drag3,4wheel2", "끌기와 휠");
    if (layer) layer->closed(), layer.reset();
    w.host.open(nullptr);
    addons::WindowHost::now = before;
}

static void soundWork(Desktop& d, lua::Script& a, lua::Script& b) {  // sound.*
    auto& w = d.w;
    auto link = std::make_unique<addons::Link>(w.bridge());
    link->event(addons::Join), link->tick();
    SoundEngine engine(samples(), {{}, "", false, 255});
    w.heard = &engine;
    std::vector<std::string> captions;
    engine.onSubtitle = [&](const SoundPlayback& p, const SoundPosition&) { captions.push_back(*p.sound.subtitle); };
    const auto last = [&] { const auto all = engine.takeStarts(); return all.empty() ? SoundPlayback{} : all.back(); };
    const auto now = [&](const SoundPlayback& p) { return engine.playing(p.handle).value_or(SoundPlayback{}); };
    const auto loud = [&](SoundHandle h) { return engine.playing(h).value_or(SoundPlayback{}).gain; };
    const auto close = [](double x, double y) { return std::abs(x - y) < 1e-3; };
    const auto pass = [&](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)), engine.tick(), link->tick(); };

    for (const char* call : {"sound.play()", "sound.play('')", "sound.play('A b')", "sound.play('tone',.5)", "sound.play('tone',{volume=1.1})", "sound.play('tone',{volume='x'})", "sound.play('tone',{pitch=.4})", "sound.play('tone',{pitch=0/0})",
                             "sound.play('tone',{x=1,y=2})", "sound.play('tone',{x=1,y=2,z=1/0})", "sound.play('tone',{x=1,y=2,z=3,entity=7})", "sound.play('tone',{category='musik'})", "sound.play('tone',{loop=1})", "sound.play('tone',{fade=61})",
                             "sound.play('tone',{distance=5})", "sound.play('sounds/none.ogg')", "sound.stop('tone','x')", "sound.volume('x')", "sound.volume('music',2)", "sound.volume('music',1,{fade=-1})"})
        check(ask(a, std::string("return pcall(function() ") + call + " end)") == "false", std::string("거절: ") + call);
    check(ask(a, "local _,why=pcall(sound.play,'tone',{volume='x'}) return why").find("volume: a number expected, got string") != std::string::npos && ask(a, "local _,why=pcall(sound.play,'tone',{pitch=3}) return why").find("pitch: from 0.5 to 2 expected") != std::string::npos,
          "틀린 칸의 이름을 말한다");
    check(engine.takeStarts().empty() && ask(a, "return tostring(sound.play('nothing'))..tostring(sound.play('tone',{entity=999}))") == "nilnil", "없는 소리와 없는 엔티티는 nil");

    // 하나하나
    check(ask(a, "s=sound.play('tone') return tostring(s~=nil and s:playing())..s:volume()..s:pitch()") == "true1.01.0", "물건을 준다");
    SoundPlayback p = last();
    check(p.id == "minecraft:tone" && p.source == SoundSource::UI && p.relative && p.attenuation == Attenuation::NONE && p.gain == 1 && !p.loop && captions == std::vector<std::string>{"caption"}, "아무것도 고르지 않으면 UI 소리로 어디서나 똑같이");
    ask(a, "s:volume(.25) s:pitch(2)");
    check(close(now(p).gain, .25) && now(p).pitch == 2 && ask(a, "s:pause(true) return s:volume()") == "0.25" && now(p).paused && ask(a, "s:pause(false) return s:playing()") == "true" && !now(p).paused, "크기, 높이, 잠깐 멈추기는 틱을 기다리지 않는다");
    check(ask(a, "s:stop() return tostring(s:playing())..tostring(s:volume())..tostring((s:stop()))") == "falsenilnil" && !engine.playing(p.handle), "멈추면 끝난 것이다");
    check(ask(a, "return pcall(s.volume) or pcall(s.stop,{}) or pcall(function() s:pause() end) or pcall(function() s:volume(2) end) or getmetatable(s)") == "false", "틀린 부름, 속은 보이지 않는다");

    captions.clear();
    ask(a, "s=sound.play('chime',{x=1,y=2,z=3,volume=.5,pitch=.5,category='blocks',distance=50,subtitle='50% off'})");
    p = last();
    check(p.source == SoundSource::BLOCKS && !p.relative && p.attenuation == Attenuation::LINEAR && p.position == std::array<float, 3>{1, 2, 3} && p.maxDistance == 50 && p.gain == .5f && p.pitch == .5f && captions == std::vector<std::string>{"50%% off"} && lua::plain(Component::translatable(captions[0]), &w.language) == "50% off", "자리, 들리는 거리, 분류, 자막");
    ask(a, "s:place(4,5,6)");
    check(now(p).position == std::array<float, 3>{4, 5, 6} && ask(a, "return tostring(s:follow(999))..tostring(s:follow(7))") == "falsetrue", "옮기기와 따라가기");
    Entity& cat = *w.game.entities.find(7);
    const Double3 home = cat.pos;
    cat.pos = {20, 70, -8}, engine.tick();
    check(now(p).position == std::array<float, 3>{20, 70, -8}, "엔티티를 따라간다");
    ask(a, "s:follow(nil)"), cat.pos = home, engine.tick();
    check(now(p).position == std::array<float, 3>{20, 70, -8} && ask(a, "s:follow(7) ui=sound.play('tone') return tostring(pcall(ui.place,ui,1,2,3))..tostring(pcall(ui.follow,ui,7))") == "falsefalse", "놓으면 그 자리에 남는다. 자리 없이 낸 것은 옮길 수 없다");
    const Uuid id = cat.uuid;
    cat.uuid[0] ^= 1, engine.tick();  // 같은 번호의 다른 것
    check(!engine.playing(p.handle) && ask(a, "return s:playing()") == "false" && ask(a, "return ui:playing()") == "true", "따라가던 것이 사라지면 끝난다");
    cat.uuid = id;

    // 서서히
    ask(a, "ui:stop() s=sound.play('tone',{fade=20})");
    p = last();
    check(p.gain < .01f && ask(a, "return s:playing()") == "true", "들리지 않는 크기에서 시작한다");
    pass(50);
    const float rising = now(p).gain;
    ask(a, "s:volume(.5,{fade=.02})"), pass(40);
    check(rising > 0 && rising < .5f && now(p).gain == .5f, "서서히 커진다: " + std::to_string(rising));
    ask(a, "s:stop{fade=20} s:volume(1)"), pass(50);
    check(now(p).gain > 0 && now(p).gain < .5f && ask(a, "return s:playing()") == "true", "서서히 멈추는 동안에는 아직 나고 있다");
    ask(a, "s:stop{fade=.02}"), pass(40);
    check(!engine.playing(p.handle) && ask(a, "return s:playing()") == "false", "다 작아지면 끝난다");

    // 되풀이와 장면이 바뀔 때
    captions.clear();
    ask(a, "cut=sound.play('tone',{loop=true}) cut:pause(true)");
    p = last();
    const auto pass20 = [&] { for (int i = 0; i < 20; i++) engine.tick(); };
    pass20();
    check(captions.size() == 1, "멈춰 둔 되풀이는 자막을 다시 내지 않는다");
    ask(a, "cut:pause(false)"), pass20();
    check(captions.size() == 3 && now(p).loop, "나고 있으면 열 틱마다 낸다");
    engine.finish(p.handle), pass20(), link->tick();  // 파일이 도중에 깨져 있었다
    check(engine.takeStarts().empty() && ask(a, "return cut:playing()") == "false", "스스로 끝난 되풀이는 되살리지 않는다");

    ask(a, "loop=sound.play('tone',{loop=true,volume=.5}) once=sound.play('chime')");
    const auto two = engine.takeStarts();
    check(two.size() == 2 && two.at(0).loop && !two.at(1).loop, "되풀이");
    engine.restart({{}, "", false, 255}), link->tick();
    check(engine.takeStarts().size() == 1 && ask(a, "return loop:playing()") == "true", "소리 장치를 다시 열면 되풀이하던 것만 다시 낸다");
    SoundEngine other(samples(), {{}, "", false, 255});
    w.heard = &other, engine.restart({{}, "", false, 255}), link->tick();
    auto again = other.takeStarts();
    check(again.size() == 1 && again.at(0).loop && again.at(0).gain == .5f && ask(a, "return tostring(loop:playing())..tostring(once:playing())") == "truefalse", "팩을 다시 읽어 엔진이 바뀌면 되풀이하던 것만 다시 낸다");
    ask(a, "fall=sound.play('tone',{loop=true})"), w.heard = nullptr, link->tick();
    check(ask(a, "fall:stop{fade=.02} return loop:playing()") == "true" && ask(a, "wait=sound.play('chime') no=sound.play('chime') return wait:playing()") == "true", "장면을 짓는 동안에는 기다린다");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    check(ask(a, "return fall:playing()") == "false", "기다리는 동안에도 멈출 때가 되면 끝난다");
    SoundEngine third(samples(), {{}, "", false, 255});
    w.heard = &third;
    check(ask(a, "local on=no:playing() no:stop() return tostring(on)..tostring(no:playing())") == "truefalse" && third.takeStarts().empty(), "묻거나 멈추는 것이 기다리던 소리를 내지 않는다");
    link->tick(), again = third.takeStarts();
    check(again.size() == 2 && ask(a, "return loop:playing() and wait:playing()") == "true", "장면이 서면 낸다");
    ask(a, "loop:stop() wait:stop()"), w.heard = &engine;

    // main.lua 에서 낸 것
    lua::Running& early = w.view("hello").on;
    const fs::path main = kRoot / "home/addons/hello/main.lua";
    const std::string text = slurp(main);
    put(main, "one=sound.play('minecraft:tone') two=sound.play('sounds/ding.ogg',{loop=true}) function wrong() return pcall(sound.play,'sounds/ding.ogg',{volume=2}) end"), early.start();
    check(engine.takeStarts().empty() && ask(*early.script, "return one:playing() and two:playing()") == "true", "main.lua 에서 낸 것은 월드의 틱을 기다린다");
    link->tick();
    check(engine.takeStarts().size() == 2 && early.sounds.size() == 1, "첫 틱에 난다");
    put(main, "function wrong() return pcall(sound.play,'sounds/ding.ogg',{volume=2}) end"), early.start();
    check(ask(*early.script, "return wrong()") == "false" && early.sounds.empty() && engine.playing(engine.play([] { SoundRequest q; q.id = "tone"; return q; }())), "틀린 부름은 파일을 맡기지 않는다");
    put(main, text), early.start(), engine.stop(), engine.takeStarts();

    // 자리가 적은 장치와 장치가 없는 PC
    SoundEngine small(samples());
    w.heard = &small;
    check(small.limits().fixed == 25 && ask(a, "local n=0 for i=1,20 do if sound.play('tone',{volume=0}) then n=n+1 end end return n") == "8", "애드온들은 채널의 셋 가운데 하나까지만 쓴다");
    SoundRequest r;
    r.id = "tone";
    int game = 0;
    while (small.play(r)) game++;
    check(game == 17, "나머지는 게임의 것이다: " + std::to_string(game));
    SoundEngine deaf(samples(), {"no/such.dll"});
    int read = 0;
    deaf.onSubtitle = [&](const SoundPlayback&, const SoundPosition&) { read++; };
    for (int i = 0; deaf.error().empty() && i < 200; i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    w.heard = &deaf;
    check(ask(a, "return tostring(sound.play('tone'))..tostring(sound.play('tone',{loop=true}))") == "nilnil" && read == (MC >= 260400 ? 2 : 0), "소리 장치가 없으면 nil. 26.4 부터는 자막은 나온다: " + std::to_string(read));
    w.heard = &engine, link->tick(), a.owner.played = 0;
    ask(a, "loop=sound.play('tone',{loop=true,volume=.5})");
    const auto mine = last().handle;

    // 게임의 소리: 목록, 멈추기, 줄이기
    r.source = SoundSource::MUSIC, r.position = {1, 2, 3}, r.volume = .5f;
    const auto music = engine.play(r);
    r.source = SoundSource::BLOCKS, r.id = "chime";
    const auto block = engine.play(r);
    check(ask(a, "local t=sound.list() return #t..' '..t[1].id..' '..t[1].category..' '..t[1].x..' '..t[1].volume..' '..t[2].category") == "2 minecraft:tone music 1.0 0.5 blocks", "게임이 내고 있는 것만 적는다: " + ask(a, "return #sound.list()"));
    ask(a, "sound.volume('music',.5)"), ask(b, "sound.volume('music',.5) sound.volume('master',.5)");
    check(close(loud(music), .0625) && close(loud(block), .25) && close(loud(mine), .5) && ask(a, "return sound.volume('music')..sound.volume('blocks')") == "0.51.0", "애드온들이 줄인 것을 곱한다. 애드온이 낸 소리는 그대로");
    ask(b, "sound.volume('music',1) sound.volume('master',1,{fade=.05})"), pass(60);
    check(close(loud(music), .25) && close(loud(block), .5) && b.owner.ducks.empty() && a.owner.ducks.size() == 1, "돌려주면 다른 애드온의 것만 남는다");
    engine.stop("tone", {}), engine.stop();
    check(!engine.playing(music) && !engine.playing(block) && engine.playing(mine), "서버와 차원 이동은 애드온의 소리를 멈추지 않는다");
    r.id = "tone", engine.play(r), r.id = "chime", engine.play(r), r.source = SoundSource::WEATHER, engine.play(r);
    check(ask(a, "return sound.stop('chime','blocks')..sound.stop('tone','music')..#sound.list()..sound.stop('weather')..sound.stop()..#sound.list()") == "102110" && engine.playing(mine), "이름과 분류로 멈추고 몇 개였는지 준다");
    check(ask(a, "return table.concat(sound.names(),' ')") == "minecraft:block.beacon.ambient minecraft:block.note_block.pling minecraft:chime minecraft:tone", "이름 모두");

    // 차원과 떠나기
    ask(a, "here=sound.play('tone',{x=1,y=2,z=3,loop=true})"), link->event(addons::Dimension);
    check(ask(a, "return tostring(here:playing())..tostring(loop:playing())") == "falsetrue", "차원을 옮기면 자리가 있는 것만 끝난다");
    r.source = SoundSource::MUSIC;
    const auto left = engine.play(r);
    check(close(loud(left), .25), "그동안에도 줄여 둔다");
    link->event(addons::Leave);
    check(!engine.playing(mine) && a.owner.tones.empty() && loud(left) == .5f && ask(a, "return tostring(loop:playing())..sound.volume('music')") == "false1.0", "월드를 떠나면 모두 멈추고 돌려준다");
    engine.stop(left), engine.takeStarts();
    ask(a, "client.on('join',function() if waiting then early=sound.play('tone',{loop=true}) end end) waiting=true");
    link->event(addons::Join);
    check(engine.takeStarts().empty() && ask(a, "return early:playing()") == "true", "join 에서 낸 것은 새 장면을 기다린다");
    link->tick();
    check(engine.takeStarts().size() == 1, "첫 틱에 난다");

    // 한도
    a.owner.played = 0;
    check(ask(a, "waiting=false early:stop() local n=0 for i=1,200 do if sound.play('tone') then n=n+1 end end return n") == "64", "1초에 예순넷까지");
    const auto crowd = engine.takeStarts();
    a.stop(true);
    check(crowd.size() == 64 && std::none_of(crowd.begin(), crowd.end(), [&](const SoundPlayback& one) { return engine.playing(one.handle); }) && a.owner.tones.empty(), "애드온이 꺼지면 모두 멈춘다");
    link->event(addons::Leave), link.reset(), w.heard = &w.audio;
}

static void particleWork(Desktop& d, lua::Script& a) {  // particles.spawn
    auto& w = d.w;
    ParticleEngine engine(7);
    engine.bindBlocks(w.game.blocks);
    engine.camera = {0, 64, 0};
    put(kRoot / "sparks/assets/minecraft/atlases/particles.json", R"({"sources":[{"type":"directory","source":"particle","prefix":""}]})"), put(kRoot / "sparks/assets/kit/textures/particle/spark.png", dot());
    const Resources sparks({Pack::open(kRoot / "sparks")});
    const Atlas pictures(sparks, "minecraft:particles");
    engine.reload(sparks, pictures);
    auto bridge = w.bridge();
    bridge.particles = [&] { return &engine; };
    auto link = std::make_unique<addons::Link>(std::move(bridge));
    check(ask(a, "return particles.spawn('flame',{x=1,y=2,z=3})") == "0", "월드 밖에서는 하나도 뿌리지 않는다");
    link->event(addons::Join), link->tick();
    using Shot = ParticleEngine::Snapshot;
    const auto spawned = [&](const std::string& code) {  // 뿌린 것들. 돌려준 수는 answer 에
        engine.clear();
        const std::string answer = ask(a, "return " + code);
        link->tick(), engine.tick();
        std::vector<Shot> all;
        engine.visit([&](const Shot& p) { all.push_back(p); });
        check(answer == std::to_string(all.size()), code + " = " + answer + ", " + std::to_string(all.size()));
        return all;
    };
    const auto close = [](double x, double y) { return std::abs(x - y) < 1e-4; };
    const auto red = [&](const Shot& p) { return p.color[0] > .4 && !p.color[1] && !p.color[2]; };

    for (const char* call : {"particles.spawn('flame')", "particles.spawn('flame',1,2,3)", "particles.spawn('flame',{})", "particles.spawn('flame',{x=1,y=2})", "particles.spawn('nope',{x=1,y=2,z=3})", "particles.spawn('flame',{x=0/0,y=2,z=3})",
                             "particles.spawn('block',{x=1,y=2,z=3})", "particles.spawn('block',{x=1,y=2,z=3,block='nope'})", "particles.spawn('item',{x=1,y=2,z=3})", "particles.spawn('item',{x=1,y=2,z=3,item='nope'})", "particles.spawn('dust',{x=1,y=2,z=3,color='red'})",
                             "particles.spawn('dust',{x=1,y=2,z=3,size=0})", "particles.spawn('dust',{x=1,y=2,z=3,count=0})", "particles.spawn('dust',{x=1,y=2,z=3,spread={1,2}})", "particles.spawn('dust',{points={1,2}})", "particles.spawn('dust',{points={1,2,'x'}})", "particles.spawn('dust',{points=1})", "particles.spawn('dust',{points={1,2,3,4,5,6},colors={0}})", "particles.spawn('dust',{x=1,y=2,z=3,colors={0}})"})
        check(ask(a, std::string("return pcall(function() ") + call + " end)") == "false", std::string("거절: ") + call);
    check(ask(a, "local _,why=pcall(particles.spawn,'block',{x=1,y=2,z=3}) return why").find("needs a block") != std::string::npos && ask(a, "local _,why=pcall(particles.spawn,'flaem',{x=1,y=2,z=3}) return why").find("unknown particle 'minecraft:flaem'") != std::string::npos, "무엇이 틀렸는지 말한다");

    auto all = spawned("particles.spawn('minecraft:dust',{x=1,y=65,z=3,color=0xff0000})");
    check(all.size() == 1 && all[0].type == "dust" && all[0].pos == Double3{1, 65, 3} && red(all[0]) && all[0].alpha == 1, "색 먼지");
    all = spawned("particles.spawn('end_rod',{x=1,y=65,z=3,color=0x8000ff00,size=3,life=77,vx=.5})");
    const auto plain = spawned("particles.spawn('end_rod',{x=1,y=65,z=3})");
    check(all.size() == 1 && all[0].color == Float3{0, 1, 0} && close(all[0].alpha, 128 / 255.) && all[0].life == 77 && close(all[0].vel[0], .5) && all[0].size > .2 && plain.size() == 1 && plain[0].color == Float3{1, 1, 1} && plain[0].size < .2 && plain[0].life < 77, "어느 종류든 색, 크기, 수명, 속도를 정한다");
    check(engine.picture("kit:spark") == &pictures.find("kit:spark") && engine.picture("kit:spark") != &pictures.missing() && engine.picture("kit:none") == &pictures.missing(), "꾸러미의 자원에 든 그림");
    Camera eye;
    eye.position = {1, 65, 6};
    const auto drawn = [&](const char* sprite) {
        spawned(std::string("particles.spawn('heart',{x=1,y=65,z=3,sprite=") + sprite + "})");
        const auto layers = engine.extract(eye, 1);
        float u = -1;
        if (const auto& quad = layers[ParticleEngine::Opaque]; quad.size() >= 28) std::memcpy(&u, quad.data() + 12, 4);
        return u;
    };
    check(drawn("'kit:spark'") == pictures.find("kit:spark").u1 && drawn("'kit:none'") == pictures.missing().u1, "입자를 제 그림으로 그린다: " + std::to_string(drawn("'kit:spark'")));

    all = spawned("particles.spawn('block',{x=1,y=65,z=3,block='stone'}) + particles.spawn('falling_dust',{x=1,y=65,z=3,block='minecraft:sand'}) + particles.spawn('item',{x=1,y=65,z=3,item='minecraft:apple'})");
    check(all.size() == 3 && all[0].type == "block" && all[2].type == "item", "블록과 아이템 조각");
    all = spawned("particles.spawn('trail',{x=1,y=65,z=3,target={5,65,3},life=4,color=0xff0000})");
    check(all.size() == 1 && all[0].life == 4 && red(all[0]) && all[0].pos == Double3{1, 65, 3}, "날아가는 입자");
    engine.tick();
    engine.visit([&](const Shot& p) { check(close(p.pos[0], 1 + 4 / 3.), "정한 곳으로 날아간다: " + std::to_string(p.pos[0])); });

    all = spawned("particles.spawn('flame',{x=1,y=65,z=3,count=200,spread={2,0,1},speed=.1})");
    double wide = 0, high = 0, deep = 0, fast = 0;
    for (const Shot& p : all) wide += std::abs(p.pos[0] - 1), high += std::abs(p.pos[1] - 65), deep += std::abs(p.pos[2] - 3), fast += std::abs(p.vel[1]);
    check(all.size() == 200 && wide / 200 > 1.2 && wide / 200 < 2 && high / 200 < .1 && deep / 200 > .6 && deep / 200 < 1 && fast / 200 > .05 && fast / 200 < .12, "퍼짐과 속도");
    engine.clear(), ask(a, "particles.spawn('flame',{x=1,y=65,z=40})"), link->tick(), engine.tick();
    check(!engine.count() && spawned("particles.spawn('flame',{x=1,y=65,z=40,force=true})").size() == 1, "멀면 보이지 않는다. force 면 보인다");

    all = spawned("particles.spawn('dust',{x=10,y=60,z=0,points={0,1,0, 1,1,0, 2,1,0},colors={0xff0000,0x00ff00,0x0000ff},count=2})");
    check(all.size() == 6 && all[0].pos == Double3{10, 61, 0} && all[2].pos == Double3{11, 61, 0} && all[5].pos == Double3{12, 61, 0} && red(all[1]) && all[2].color[1] > .4 && all[5].color[2] > .4, "점마다의 자리와 색");
    check(ask(a, "return particles.spawn('dust',{points={}})") == "0", "빈 목록");
    engine.clear();
    ask(a, "ring={} for i=1,4096 do ring[#ring+1]=math.cos(i)*20 ring[#ring+1]=64 ring[#ring+1]=math.sin(i)*20 end");
    const auto begun = lua::Clock::now();
    const std::string many = ask(a, "return particles.spawn('dust',{points=ring})..' '..particles.spawn('dust',{x=1,y=2,z=3})");
    const auto asked = lua::Clock::now();
    link->tick(), engine.tick();
    std::printf("timing 4096 particles: lua %.3f ms, spawn %.3f ms\n", std::chrono::duration<double, std::milli>(asked - begun).count(), std::chrono::duration<double, std::milli>(lua::Clock::now() - asked).count());
    check(many == "4096 0" && engine.count() == 4096 && ask(a, "return pcall(particles.spawn,'dust',{points=table.move(ring,1,3,#ring+1)})") == "false", "한 틱에 4096개까지: " + many);
    engine.clear(), ask(a, "client.on('tick',function() if greedy then got=particles.spawn('dust',{x=1,y=65,z=3,count=4096}) end end) greedy=true");
    check(ask(a, "return particles.spawn('dust',{x=1,y=65,z=3,count=4000})") == "4000", "틱 사이에 뿌린 것");
    link->tick(), engine.tick();
    check(engine.count() == 4096 && ask(a, "greedy=false return got") == "96", "도 다음 틱의 몫에 든다: " + std::to_string(engine.count()));
    check(ask(a, "local n=particles.names() local has={} for _,v in ipairs(n) do has[v]=true end return #n>100 and has['minecraft:dust'] and n[1]<n[2]") == "true", "이름 모두");
}

static void cameraWork(Desktop& d, lua::Script& a, lua::Script& b) {
    using C = addons::Controls;
    auto& w = d.w;
    const auto view = [] { return C::lens ? C::lens(lua::seconds()).view : ViewTweaks{}; };
    const auto close = [](double x, double y) { return std::abs(x - y) < 1e-4; };
    ask(a, "camera.zoom(1,{time=0}) camera.fov(1)"), ask(b, "camera.zoom(1,{time=0}) camera.fov(1)");
    check(!C::lens, "쓰는 애드온이 없으면 고리도 없다");
    for (const char* call : {"camera.light(-.1)", "camera.light(1.1)", "camera.light(1,{sensitivity=true})", "camera.fog(0)", "camera.place()", "camera.place(1,2)", "camera.place(1,2,3,0)", "camera.place(1,2,3,0,91)", "camera.turn(1)", "camera.place(0/0,2,3,0,0)", "camera.show('legs',true)",
                             "camera.show('hand')", "camera.outline()", "camera.outline(0xffffff,0)", "camera.follow('x')", "world.ray(0,0,0,0,0,0,5)", "world.ray(0,0,0,1,0,0,500)"})
        check(ask(a, std::string("return pcall(function() ") + call + " end)") == "false", std::string("거절: ") + call);

    ask(a, "camera.light(.25)"), ask(b, "camera.light(.75,{time=0})");
    check(close(view().light, .75) && ask(a, "return camera.light()") == "0.25", "빛은 가장 밝은 것을 쓴다");
    ask(b, "camera.light(0)");
    check(close(view().light, .25), "하나가 놓으면 나머지의 것");
    ask(a, "camera.light(1,{time=2,ease='linear'})");
    check(C::lens && close(C::lens(a.owner.changes.camera.light.start + 1).view.light, .625), "빛도 서서히 바뀐다");
    ask(a, "camera.light(0) camera.fog(4,{color=0xff8000}) camera.show('hand',false) camera.show('clouds',false) camera.outline(0x80ff0000,2)"), ask(b, "camera.fog(2) camera.show('sky',false)");
    ViewTweaks v = view();
    check(close(v.fog, 8) && v.fogColor && close((*v.fogColor)[0], 1) && close((*v.fogColor)[1], 128 / 255.) && v.hidden == std::array<bool, ViewTweaks::Parts>{true, false, true, false, true} && v.outline && v.outlineWidth == 2 && !v.light, "안개, 감춘 것, 윤곽선을 모은다");
    ask(a, "camera.fog(1) camera.show('hand',true) camera.show('clouds',true) camera.outline(nil)"), ask(b, "camera.fog(1) camera.show('sky',true)");
    check(!C::lens, "모두 처음 값이면 다시 고리가 없다");

    // 카메라 놓기: 틱마다 부르면 그 사이를 이어 준다
    auto link = std::make_unique<addons::Link>(w.bridge());
    link->event(addons::Join);
    ThirdPerson eyes;
    const auto look = [&](float partial) { w.game.tweaks = view(); return eyes.setup(w.game, partial); };
    ask(a, "camera.place(0,70,0,170,10)");
    check(look(.5f).position == Double3{0, 70, 0} && !eyes.firstPerson(w.game) && w.game.tweaks.detached(), "처음 놓을 때는 바로 그 자리");
    link->tick(), ask(a, "camera.place(2,71,-4,-170,30,20)");
    const Camera half = look(.5f), full = look(1);
    check(close(half.position[0], 1) && close(half.position[1], 70.5) && close(half.position[2], -2) && close(std::abs(mth::wrapDegrees(half.yaw)), 180) && close(half.pitch, 20) && full.position == Double3{2, 71, -4}, "틱 사이는 가까운 쪽으로 돌며 이어진다");
    link->tick();
    check(look(0).position == Double3{2, 71, -4}, "더 부르지 않으면 그 자리에 머문다");
    ask(a, "camera.turn(-20,-200)");
    check(close(look(0).yaw, 170) && close(look(1).yaw, 170) && close(look(1).pitch, -90), "돌리는 것은 틱을 기다리지 않는다");
    check(ask(a, "camera.place(2,71,-4) local x,y,z,yaw,pitch=camera.pos() return x==2 and y==71 and z==-4 and math.abs(yaw-170)<1e-3 and pitch==-90") == "true", "방향을 적지 않으면 보던 쪽 그대로이고, 방금 놓은 자리를 알려 준다");
    ask(b, "camera.place(5,80,5,0,0)");
    check(look(1).position == Double3{5, 80, 5}, "나중에 부른 것을 쓴다");
    ask(b, "camera.place(nil)");
    check(look(1).position == Double3{2, 71, -4}, "놓으면 앞의 것");
    check(ask(a, "return camera.follow(999)") == "false" && look(1).position == Double3{2, 71, -4} && ask(a, "return camera.follow(7)") == "true", "없는 것은 따라가지 않는다");
    check(look(1).position[0] == 13 && look(1).position[1] > 65 && w.game.tweaks.follow == 7, "고양이의 눈으로 본다");
    w.game.health = 0, link->tick();
    check(!view().detached() && ask(a, "camera.place(1,1,1,0,0) return camera.follow(7)") == "false" && !view().detached(), "죽으면 내 눈으로 돌아오고 다시 놓지 못한다");
    w.game.health = 20, ask(a, "camera.place(1,70,1,0,0)"), link->event(addons::Dimension);
    check(!view().detached() && ask(a, "return camera.placed()") == "false" && ask(a, "camera.place(1,70,1,0,0) return camera.placed()") == "true" && ask(a, "camera.place(nil) return camera.placed()") == "false", "차원을 옮기면 돌아오고, 애드온이 그것을 안다");
    w.game.tweaks = {};

    // 마우스로 도는 것
    check(!C::turn, "듣는 애드온이 없으면 묻지 않는다");
    ask(a, "turns={} keep=true client.on('turn',function(yaw,pitch) turns[#turns+1]=yaw..' '..pitch if keep then return false end end)");
    check(C::turn && C::turn(1.5, -.5) && ask(a, "keep=false return turns[1]") == "1.5 -0.5" && !C::turn(2, 0), "각도를 주고, 거짓이면 몸을 돌리지 않는다");

    // 광선
    check(ask(a, "local e=world.entity(7) local t,x,y,z=world.ray(e.x,e.y+5,e.z,0,-1,0,10,{entities=true}) local u=world.ray(e.x,e.y+5,e.z,0,-1,0,10) "
                 "return t.type=='entity' and t.number==7 and y>e.y and y<e.y+3 and (u==nil or u.type=='block')") == "true", "엔티티까지 보는 광선");
    check(ask(a, "local e=world.entity(7) local t=world.ray(e.x,e.y+.1,e.z,0,1,0,3,{entities=true}) return t==nil or t.number~=7") == "true", "그 안에서 쏘면 그 몸은 뺀다");
    check(ask(a, "local t,x,y,z=world.ray(-.5,70,-.5,0,-1,0,20) return t.type=='block' and t.id=='minecraft:oak_log' and t.side=='up' and t.x==-1 and t.y==64 and math.abs(y-65)<1e-6") == "true", "아래로 쏘면 통나무의 윗면");
    check(ask(a, "local t,x,y,z=world.ray(.5,70,.5,0,-2,0,5.5) return t==nil and y==64.5") == "true" && ask(a, "local t=world.ray(.5,70,.5,0,-1,0,20,{fluids=true}) return t.id") == "minecraft:water" && ask(a, "local t=world.ray(.5,70,.5,0,-1,0,20) return t.id") == "minecraft:stone", "거리의 끝, 물에 닿기와 지나기");
}

// entity.look: 규칙이 어떻게 합쳐지고 언제 끝나나, 그리고 그리는 쪽이 그대로 따르나. 이름표의 글과 발광, 크기까지는 dev/tools/live/looks_live.py
static void looks(Bench& w, lua::Script& a, lua::Script& b) {
    using C = addons::Controls;
    using L = EntityLook;
    auto link = std::make_unique<addons::Link>(w.bridge());
    check(ask(a, "local ok,why=pcall(entity.look,'*',{hidden=true}) return not ok and why:find('join')~=nil and entity.look('*',nil)") == "true" && a.owner.looks.empty(), "월드 밖에서는 걸 수 없다고 말하고, 물리는 것은 된다");
    link->event(addons::Join);
    check(!C::look, "쓰는 애드온이 없으면 고리도 없다");
    for (const char* call : {"entity.look()", "entity.look('Alex')", "entity.look(nil,{})", "entity.look({},{})", "entity.look(7,5)", "entity.look(1e10,{})", "entity.look(6.6,{hidden=true})", "entity.look('minecraft:nope',{hidden=true})", "entity.look(7,{true})", "entity.look(7,{hidden=1})",
                             "entity.look(7,{outline='red'})", "entity.look(7,{outline=-1})", "entity.look(7,{outline=0/0})", "entity.look(7,{name=5})", "entity.look(7,{name={}})", "entity.look(7,{name=('x'):rep(257)})", "entity.look(7,{name_scale=0})", "entity.look(7,{scale=17})",
                             "entity.look(7,{scale=true})", "entity.look(7,{opacity=1.1})", "entity.look(7,{opacity=0/0})", "entity.look(7,{color=true})", "entity.look(999,{cape=0})"})
        check(ask(a, std::string("return pcall(function() ") + call + " end)") == "false", std::string("거절: ") + call);
    check(ask(a, "local _,x=pcall(entity.look,7,{outlien=1}) local _,y=pcall(entity.look,7,{name_scale='big'}) return x:find(\"'outlien'\",1,true)~=nil and y:find('name_scale: a number',1,true)~=nil") == "true" && a.owner.looks.empty() && !C::look, "어느 칸이 틀렸는지 말하고, 틀린 것은 걸리지 않는다");

    w.game.entities.find(1)->uuid = w.game.myUuid;
    const Entity &cat = *w.game.entities.find(7), &item = *w.game.entities.find(8), &me = *w.game.entities.find(1);
    const auto at = [&](const Entity& e) { return C::look ? C::look(w.game, e) : L{}; };
    ask(a, "entity.look('*',{cape=false,outline=0x112233}) entity.look('minecraft:cat',{outline=0x80445566,hidden=true,name='Tom'}) entity.look(7,{hidden=false})");
    check(at(item).has(L::NoCape) && at(item).outline == 0xff112233 && !at(item).name && at(cat).has(L::NoCape) && at(cat).outline == 0xff445566 && at(cat).name && !at(cat).has(L::Hidden), "칸마다 가장 좁은 규칙: 번호, 종류, 모두");
    check(!at(me).stamp && !at(me).known, "나에게는 넓은 규칙이 걸리지 않는다");
    check(ask(a, "return entity.look('tESTER',{scale=2}) and not entity.look(1,{hidden=true}) and not entity.look(999,{hidden=true})") == "true" && at(me).scale == 2 && !at(me).knows(L::Outline), "이름을 적으면 나에게도. 내 번호와 없는 번호는 거짓");
    const auto stamp = at(item).stamp, other = at(cat).stamp;
    ask(a, "entity.look('*',{outline=0x112233,cape=false})");
    check(at(item).stamp == stamp, "같은 것을 또 걸면 그대로다");
    ask(a, "entity.look(7,{name=false})");
    check(at(item).stamp == stamp && at(cat).stamp != other && at(cat).has(L::NoName) && !at(cat).name && at(cat).has(L::Hidden), "바뀐 것만 달라진다. 새로 걸면 앞의 것을 갈아 끼운다");
    ask(a, "entity.look(7,{name=true})");
    check(at(cat).knows(L::NoName) && !at(cat).has(L::NoName) && !at(cat).name, "name=true 는 게임의 이름");
    // 애드온 둘 (kit, probe)
    ask(a, "entity.look('minecraft:cat',{hidden=true,outline=0xff,scale=2,color=0xff8000,opacity=.5,name='A',name_always=false}) entity.look(7,nil)");
    ask(b, "entity.look(7,{hidden=false,cape=true,outline=false,scale=3,color=0x80ff80,opacity=.5,name='B',name_always=true})");
    const L both = at(cat);
    check(both.has(L::Hidden) && both.has(L::NoCape) && both.has(L::NameAlways) && both.knows(L::Outline) && !both.outline && both.scale == 6 && both.opacity == .25f && both.color == 0xff808000 && both.name && both.name->text == "B", "애드온 둘: 감추기가 이기고, 크기와 색은 곱하고, 나머지는 id 가 뒤인 것");
    ask(b, "entity.look(7,{name=true})");
    check(at(cat).knows(L::NoName) && !at(cat).has(L::NoName) && !at(cat).name, "뒤의 애드온이 게임의 이름으로 되돌린다");
    ask(b, "entity.look(7,{})");
    check(b.owner.looks.empty() && at(cat).scale == 2, "빈 표는 물리는 것과 같다");
    const auto still = at(cat).stamp;
    ask(b, "entity.look('minecraft:cow',{hidden=true}) entity.look('Alex',{hidden=true})");
    check(at(cat).stamp == still, "저에게 걸리지 않는 규칙이 생겨도 그대로다");
    // 규칙이 모두 갈렸는데 표시가 같아져 옛 이름표가 남은 적이 있다
    ask(a, "entity.look('*',nil) entity.look('minecraft:cat',nil) entity.look(7,{name='Old',armor=false})"), ask(b, "entity.look('minecraft:cow',nil) entity.look('Alex',nil) entity.look('*',{fire=false}) entity.look(7,{shadow=false})");
    const auto old = at(cat).stamp;
    ask(a, "entity.look(7,nil)"), ask(b, "entity.look(7,{name='New'})");
    check(at(cat).stamp != old && at(cat).name && at(cat).name->text == "New" && !at(cat).has(L::NoArmor), "모두 갈리면 표시도 다르다");
    ask(b, "entity.look('*',nil) entity.look(7,nil)");
    ask(a, "entity.look('*',nil) entity.look('minecraft:cat',nil) entity.look('Tester',nil)");
    check(!C::look && a.owner.looks.empty(), "모두 물리면 고리도 없다");
    // 끝나는 때
    auto& cow = w.game.entities.add(70, w.game.registries.id("minecraft:entity_type", "cow"));
    check(ask(a, "return entity.look(70,{outline=true}) and entity.look('Tester',{outline=true})") == "true" && at(cow).outline == L::kTeam, "outline=true 는 게임이 고를 색");
    Writer gone;
    gone.varint(1).varint(70);
    w.game.entities.handle(packets::play_in::REMOVE_ENTITIES, Reader(gone.data));
    link->tick();
    check(a.owner.looks.size() == 1, "엔티티가 사라지면 그 번호의 규칙도 끝난다");
    const auto spawn = [&](const char* type, std::uint8_t who) -> const Entity& { auto& e = w.game.entities.add(70, w.game.registries.id("minecraft:entity_type", type)); return e.uuid[0] = who, e; };
    spawn("cow", 1);
    ask(a, "entity.look(70,{hidden=true}) entity.look('minecraft:pig',{scale=2})");
    w.game.entities.handle(packets::play_in::REMOVE_ENTITIES, Reader(gone.data));
    check(at(spawn("pig", 2)).scale == 2 && !at(*w.game.entities.find(70)).has(L::Hidden), "틱 사이에 번호를 물려받은 다른 엔티티에는 걸리지 않는다");
    check(ask(a, "return entity.look(70,{hidden=true})") == "true" && at(*w.game.entities.find(70)).has(L::Hidden), "그것에 새로 걸면 걸린다");
    w.game.entities.handle(packets::play_in::REMOVE_ENTITIES, Reader(gone.data));
    check(at(spawn("cow", 2)).scale == 1, "종류만 바뀌어도 다시 합친다");
    w.game.entities.handle(packets::play_in::REMOVE_ENTITIES, Reader(gone.data));
    spawn("cow", 3), link->tick();
    check(a.owner.looks.size() == 2, "물려받은 번호의 규칙은 다음 틱에 치운다");
    w.game.entities.handle(packets::play_in::REMOVE_ENTITIES, Reader(gone.data));
    ask(a, "entity.look('minecraft:pig',nil)");
    check(ask(a, "local n=0 for i=1,5000 do if not pcall(entity.look,'p'..i,{hidden=true}) then n=n+1 end end return n") == std::to_string(5001 - int(lua::kLooks)) && a.owner.looks.size() == lua::kLooks, "개수의 한도");
    link->event(addons::Leave);
    check(!C::look && a.owner.looks.empty(), "월드를 떠나면 모두 되돌아간다");
    link->event(addons::Join);

    // 그리는 쪽: 낸 그림의 이름을 모은다
    put(kRoot / "looks/assets/minecraft/equipment/iron.json", R"({"layers":{"humanoid":[{"texture":"iron"}],"humanoid_leggings":[{"texture":"iron_legs"}]}})");
    put(kRoot / "looks/assets/minecraft/equipment/plate.json", R"({"layers":{"humanoid":[{"texture":"plate"}]}})");
    put(kRoot / "looks/assets/minecraft/equipment/angel.json", R"({"layers":{"humanoid":[{"texture":"plate"}],"wings":[{"texture":"feather"}]}})");
    put(kRoot / "looks/assets/minecraft/equipment/elytra.json", R"({"layers":{"wings":[{"texture":"elytra","use_player_texture":true}]}})");
    const Resources pack({Pack::open(kRoot / "looks")});
    const EntityModels& models = EntityModels::shared("data/entity_models.bin");
    std::map<std::string, gpu::Texture> textures;
    std::set<std::string> drawn;
    std::map<std::string, std::pair<std::string, std::uint32_t>> how;  // 그림 -> 파이프라인과 첫 점의 색 (ABGR)
    float tag = 0;
    bool through = false;
    EntityCallbacks cb;
    cb.resources = &pack;
    cb.texture = [&](const std::string& id) { return &textures[id]; };
    cb.sprite = [](const std::string&) { return Float4{0, 0, 1, 1}; };
    cb.shadowBlock = [](int, int, int) { return EntityShadowBlock{15}; };
    cb.item = [&](const ItemStack& stack, ItemDisplayContext, const EntityPose&, int, int) { drawn.insert(stack.item.substr(10)); };
    cb.nameTag = [&](const std::string& which, const EntityPose& p, int, bool seen, int) { drawn.insert("tag:" + which), tag = p.pose.m[5], through = seen; };
    cb.observe = [&](Features::Phase, Features::Kind kind, const RenderType& type, const std::string& texture, const Bytes& data, int) {
        const std::string name = kind == Features::Shadow ? "shadow" : kind == Features::Flame ? "fire" : fs::path(texture).stem().string();
        drawn.insert(name);
        std::uint32_t color = 0;
        if (data.size() >= 16) std::memcpy(&color, &data[12], 4);
        how[name] = {type.pipeline.str(), color};
    };
    EntityView v;
    gpu::Texture skin, cape;
    v.type = "player", v.name = "Robin", v.id = 70, v.skin = &skin, v.cape = &cape, v.pos = v.prevPos = {0, 0, 3};
    const auto wear = [&](const char* slot, const char* id, const char* asset) {
        v.equipment[slot] = newItemStack(std::string("minecraft:") + id);
        if (*asset) v.equipment[slot].components["minecraft:equippable"] = parseSnbt(std::string("{slot:\"") + slot + "\",asset_id:\"minecraft:" + asset + "\"}");
    };
    wear("head", "iron_helmet", "iron"), wear("chest", "iron_chestplate", "plate"), wear("mainhand", "stick", "");
    v.data.set("DATA_ARROW_COUNT_ID", 2), v.data.set("DATA_STINGER_COUNT_ID", 1), v.data.set("DATA_SHARED_FLAGS_ID", 1);
    const auto show = [&](const char* fields) {  // 비었으면 규칙 없이
        L style;
        if (fields) ask(a, std::string("entity.look('minecraft:cat',{") + fields + "})"), style = at(cat), v.look = &style;
        drawn.clear(), how.clear();
        renderEntity(models, v, nullptr, cb);
        v.look = nullptr;
        std::string out;
        for (const std::string& name : drawn) out += (out.empty() ? "" : " ") + name;
        return out;
    };
    const std::string all = show(nullptr), left = show("armor=false,fire=false,shadow=false,name=false,arrows=false,held_items=false");
    check(all == "arrow bee_stinger cape fire iron plate shadow skin stick tag:Robin", "떼지 않은 것: " + all);
    check(left == "cape skin", "떼어 낸 다음: " + left);
    const auto same = [&](const char* fields, const std::string& want, const std::string& what) { const std::string got = show(fields); check(got == want, what + ": " + got); };
    same("cape=false,elytra=false", "arrow bee_stinger fire iron plate shadow skin stick tag:Robin", "망토만");
    wear("chest", "elytra", "elytra");
    same("armor=false", "arrow bee_stinger cape fire shadow skin stick tag:Robin", "겉날개는 갑옷이 아니고");
    check(how["cape"].first.rfind("armor_", 0) == 0, "망토의 무늬를 쓴다: " + how["cape"].first);
    same("elytra=false", "arrow bee_stinger cape fire iron shadow skin stick tag:Robin", "겉날개를 떼면");
    check(how["cape"].first == "entity_solid", "망토가 보인다: " + how["cape"].first);
    same("cape=false,armor=false", "arrow bee_stinger elytra fire shadow skin stick tag:Robin", "망토를 끄면 겉날개는 제 무늬");
    wear("chest", "iron_chestplate", "angel");
    same("armor=false", "arrow bee_stinger feather fire shadow skin stick tag:Robin", "갑옷이면서 겉날개인 것에서 갑옷만");
    same("elytra=false", "arrow bee_stinger cape fire iron plate shadow skin stick tag:Robin", "겉날개만");
    // 색과 투명도
    show("color=0xff8000");
    check(how["skin"] == std::pair<std::string, std::uint32_t>("entity_translucent", 0xff0080ff) && how["iron"] == std::pair<std::string, std::uint32_t>("armor_cutout_no_cull", 0xff0080ff), "색을 입힌다");
    show("opacity=.5");
    check(how["skin"].second == 0x7fffffff && how["iron"] == std::pair<std::string, std::uint32_t>("entity_translucent", 0x7fffffff), "비치게 한다: " + how["iron"].first);
    v.equipment["head"].components["minecraft:enchantments"] = parseSnbt("{\"minecraft:protection\":1}");
    show("opacity=.5");
    check(how["iron"] == std::pair<std::string, std::uint32_t>("item_translucent_glint", 0x7fffffff), "비쳐도 마법이 걸린 것은 반짝인다: " + how["iron"].first);
    v.equipment["head"].components["minecraft:trim"] = parseSnbt("{material:\"minecraft:gold\",pattern:\"minecraft:coast\"}");
    check(show(nullptr).find("enchanted_glint_armor") != std::string::npos && how["iron"].first == "armor_cutout_no_cull" && show("opacity=.5").find("enchanted_glint_armor") == std::string::npos && how["iron"].first == "item_translucent_glint", "무늬가 있는 갑옷도: " + how["iron"].first);
    // 이름표
    show(nullptr);
    const float usual = tag;
    show("name_scale=2,name_through=false");
    check(std::abs(tag - 2 * usual) < 1e-6f && !through, "이름표의 크기와 벽 너머");
    v.data.set("DATA_SHARED_FLAGS_ID", 2), v.pos[2] = v.prevPos[2] = 90;
    check(show(nullptr).find("tag:") == std::string::npos && show("name_always=true").find("tag:Robin") != std::string::npos && !through, "멀고 웅크려도 늘 보이고, 벽 너머로는 보이지 않는다");
    show("name_always=true,name_through=true");
    check(through, "웅크려도 벽 너머로");
    v.data.set("hideHud", 1);
    check(show("name_always=true").find("tag:") == std::string::npos, "F1 은 따른다");
}

static void channels(Bench& w, lua::Script& a) {
    auto link = std::make_unique<addons::Link>(w.bridge());
    ask(a, "got={} net.on('kit:hello',function(data,phase) got[#got+1]=data..' '..phase if data=='ping' then answered=net.send('kit:hello','pong') end end) return 1");
    a.owner.joined = false, w.sent.clear();
    link->payload(Writer().utf("minecraft:register").raw("kit:hello\0other:one", 19).data);
    check(ask(a, "return net.can_send('kit:hello') and not net.can_send('kit:bye') and table.concat(net.channels(),' ')") == "kit:hello other:one", "서버가 듣는 채널");
    link->payload(Writer().utf("kit:hello").raw("ping", 4).data);
    check(ask(a, "return answered and got[1]") == "ping configuration" && w.sent.size() == 1 && w.body(0) == std::string("\x09kit:hellopong"), "접속 설정 단계에서 온 것에 바로 답한다");
    check(ask(a, "return net.send('kit:hello','x')") == "false", "그 밖의 때에는 월드에 들어가야 보낼 수 있다");
    link->event(addons::Join);
    link->payload(Writer().utf("kit:hello").raw("ping", 4).data);
    check(ask(a, "return got[2]") == "ping play", "월드 안에서는 play");
    link->payload(Writer().utf("minecraft:unregister").raw("kit:hello", 9).data);
    check(ask(a, "return not net.can_send('kit:hello') and #net.channels()") == "1", "그만 듣는다는 말");
    link = std::make_unique<addons::Link>(w.bridge());
    check(ask(a, "return #net.channels()") == "0", "새 접속은 처음부터");
}

static void port() {
    Bench w;
    terrain(w);
    w.place.home=kRoot/"port";
    Desktop d(w);
    w.feed.hud.guests=addons::chat(w.place);
    auto link=std::make_unique<addons::Link>(w.bridge());
    link->event(addons::Join);
    auto& a=w.script("kit");
    auto& b=w.script("probe");
    extraWidgets(d,a,b);
    escapeMenu(d,a);
    sessionHost(d,a,b);
    encoding(a);
    hudAdditions(d,a,b);
    hudExamples(d,*link);
    gameWindow(d,a,b);
    gameWidgets(d,a);
    gameFacts(d,a,*link);
    cameraWork(d,a,b);
    soundWork(d,a,b);
    particleWork(d,a);
    channels(w,a);
    looks(w,a,b);
    sights(d,a,b);
    link->event(addons::Join);
    arrival(w,a,*link);
    transfers(d,a,b), disk(a);
    departures(d,a,b,link);
}

static void skinSwap() {  // GCB 서버는 리스폰 없이 내 스킨을 바꾼다: 목록에서 뺐다가 새것으로 다시 넣고 SKIN 을 보낸다
    Bench w;
    addons::enable({"gcb"});
    addons::Link link(w.bridge());
    link.event(addons::Join);
    const Uuid me = w.game.myUuid;
    const auto feed = [&](int id, Bytes body) { w.game.handle(State::Play, {id, std::move(body)}); };
    const auto join = [&](const char* skin) { feed(packets::play_in::PLAYER_INFO_UPDATE, Writer().u8(1).varint(1).uuid(me).utf("Tester").varint(1).utf("textures").utf(skin).boolean(false).data); };
    const auto worn = [&](const char* skin) { const auto* info = w.game.infoOf(*w.game.entities.find(1)); return info && snbt(info->profile).find(skin) != std::string::npos; };
    w.game.players.erase(me), join("old-skin");  // 이미 있는 사람을 다시 넣는 것은 바닐라도 듣지 않는다
    check(worn("old-skin"), "gcb: 처음 스킨");
    feed(packets::play_in::PLAYER_INFO_REMOVE, Writer().varint(1).uuid(me).data), join("new-skin");
    check(worn("old-skin"), "gcb: 바닐라처럼 몸은 처음 것을 쥐고 있다");
    const int before = w.game.playersRevision;
    const Bytes line = Writer().utf("SKIN").data;
    link.payload(Writer().utf("minecraft:gcb").raw(line.data(), line.size()).data);
    check(worn("new-skin") && w.game.playersRevision != before, "gcb: SKIN 이면 새 스킨으로 바뀐다");
    addons::enable({});
}

static void roundThree() {
    using C=addons::Controls;
    dependencies();
    Bench w;
    terrain(w);
    w.place.home=kRoot/"third";
    Desktop d(w);
    w.feed.hud.guests=addons::chat(w.place);
    addons::Link link(w.bridge());
    link.event(addons::Join);
    auto& a=w.script("aaa");
    auto& z=w.script("zzz");
    sharing(a,z);
    commandHooks(d,a,z,link);
    inputHooks(d,a,z);
    overlayHooks(d,a,z);
    w.host.escaped=true;
    check(ask(a,"return not screen.open{} and not input.press('inventory')")=="true" && !d.now, "Escape 직후 다시 가두지 못함");
    w.host.escaped=false;
    ask(a,"particles.show('*',false)");
    for (int i=a.errors; i<lua::kErrors; ++i) ask(a,"error('turn off')");
    check(a.off && !C::particle && !w.host.extraCommands.count("tools") && ask(z,"return share.call('aaa','back')==nil")=="true", "꺼지면 규칙과 명령과 공유 함수가 사라짐");
    ask(z,"particles.scale('*',2) client.command('again',{run=function() end})");
    addons::reload();
    check(!C::press && !C::slot && !C::screen && !C::send && !C::particle && !C::sound && w.host.extraCommands.empty(),
          "다시 읽을 때 모든 연결을 놓음");
    w.feed.hud.guests=addons::chat(w.place);
    check(ask(w.script("aaa"),"return loaded and runs==1 and lib()==23 and not pressed")=="true","다시 읽으면 라이브러리와 공유 함수도 새로 시작");
    ask(w.script("zzz"),"share.offer('slow',function() while true do end end)");
    ask(w.script("aaa"),"share.call('zzz','slow')",20);
    check(w.script("aaa").off && !w.script("zzz").off && ask(w.script("zzz"),"return 3")=="3","공유 함수 시간 초과는 호출자에게 계산");
    link.event(addons::Leave);
    addons::reload();
}

static void thirdExamples(Desktop& d, addons::Link& link) {
    auto& w=d.w;
    auto& s=w.script("sorter");
    auto& locks=w.script("locks");
    auto& quiet=w.script("quiet");
    ChatSession chat(w.host);
    w.host.millis=[] { return 42; };
    w.host.say=[&](std::string_view text) { return chat.submitTyped(text); };
    std::shared_ptr<Screen> layer;
    auto& inv=w.play.inventory;
    inv.open(7,"generic_9x3");
    inv.slot(0)=newItemStack("minecraft:stone",3);
    inv.slot(1)=newItemStack("minecraft:stone",6);
    inv.slot(2)=newItemStack("minecraft:stone",12);
    w.host.open(containerScreen(w.host));
    auto& menu=*d.now;
    addons::Controls::screen(w.host,menu,menu.panel(),layer);
    const auto box=menu.slotBox(0).value();
    menu.draw(w.g,box.x+5,box.y+5,0);
    locks.fire(lua::Script::Key,[](lua_State* l) { return lua_pushliteral(l,"locks"),lua_pushboolean(l,1),2; });
    check(ask(s,"return share.call('locks','locked',1)")=="true" && !addons::Controls::slot(0,0,Inventory::Throw),
          "locks 가리킨 칸을 잠그고 알림");
    const auto bar=menu.slotBox(54+inv.selected()).value();
    menu.draw(w.g,bar.x+5,bar.y+5,0);
    locks.fire(lua::Script::Key,[](lua_State* l) { return lua_pushliteral(l,"locks"),lua_pushboolean(l,1),2; });
    check(!addons::Controls::slot(1,inv.selected(),Inventory::Swap) && !addons::Controls::press("key.drop",true) &&
          !addons::Controls::press("key.swapOffhand",true) && !addons::Controls::press("key.pickItem",true) &&
          !addons::Controls::press("key.loadToolbarActivator",true),"locks 단축칸 보호와 버리기, 고르기, 바꾸기 차단");
    layer->draw(w.g,0,0,0);
    chat.submit("/sort count");
    for (int i=0;i<4;i++) link.tick();
    check(inv.carried().empty() && inv.slot(0).count==3 && inv.slot(1).count==12 && inv.slot(2).count==6 && !s.errors && !locks.errors,
          "sorter 수량순과 같은 아이템 교환, 잠근 칸과 커서");
    for (int i=1;i<27;i++) inv.slot(i)=newItemStack("minecraft:stone",i==2 ? 32 : 1);
    chat.submit("/sort count");
    bool empty=true;
    for (int i=0;i<6;i++) link.tick(), empty &= inv.carried().empty();
    check(empty && inv.slot(1).count==32 && inv.slot(2).count==1 && inv.slot(0).count==3 && !s.errors,
          "정리할 빈칸 없이 같은 물건만 가득 찬 상자");
    inv.slot(1)=newItemStack("minecraft:stone",12);
    inv.slot(2)=newItemStack("minecraft:diamond",1);
    chat.submit("/sort type");
    inv.slot(3)=newItemStack("minecraft:stone",2);
    link.tick();
    check(inv.slot(1).count==12 && inv.carried().empty(),"정리 중 칸이 달라지면 중단");
    layer->closed(), layer.reset(), w.host.open(nullptr);
    inv.close(w.host.send);
    SoundRequest sound;
    sound.id="minecraft:tone";
    for (int i=0;i<10;i++) addons::Controls::sound(sound);
    w.host.open(std::make_unique<ChatScreen>(w.host,chat,w.feed.hud));
    auto* native=d.now.get();
    check(chat.submitTyped("/quiet") && d.now.get()==native, "직접 보낸 명령으로 쓰던 채팅창을 가로채지 않음");
    static_cast<ChatScreen&>(*d.now).insertText("/quiet",true);
    d.now->key({40,13});
    check(d.now && d.now->guestScreen() && !quiet.errors,"quiet 명령으로 채팅에서 화면 열기");
    d.draw(), d.click(320,63);
    sound.volume=1;
    addons::Controls::sound(sound);
    check(sound.volume<1 && sound.volume>0, "quiet 소리 슬라이더");
    d.click(320,34), d.click(300,62);
    check(addons::Controls::particle && !addons::Controls::particle("flame") && !quiet.errors, "quiet 입자 숨기기");
    w.host.open(nullptr), w.host.say={};
    auto& retry=w.script("reconnect");
    using D=addons::Departure;
    auto delay=[&](int n,const char* reason) {
        return addons::depart({n?D::Failed:D::Lost,"example.org","","",n},Component::literal(reason),&w.language).delay();
    };
    check(delay(0,"timeout")==10 && delay(1,"timeout")==20 && delay(2,"timeout")==30 && !delay(3,"timeout"),
        "reconnect 처음 대기와 실패할 때마다 늘어나는 대기, 횟수 제한");
    w.options.extras["reconnect.wait"]=590;
    w.options.extras["reconnect.extra"]=20;
    w.options.extras["reconnect.attempts"]=2;
    check(delay(0,"timeout")==590 && delay(1,"timeout")==600 && !delay(2,"timeout"),"reconnect 설정과 600초 상한");
    check(chat.submit("/reconnect") && d.now && d.now->guestScreen(),"reconnect 제외할 문구 설정");
    if (d.now) {
        d.draw(),d.click(20,36);
        d.now->key({4,'a',{64}});
        for (auto c:std::string("busy")) d.now->typed(c);
        d.click(248,338);
    }
    check(!retry.errors && !d.now && !delay(0,"Server BUSY") && delay(0,"timeout")==590 &&
        ask(retry,"return save.get().words")=="busy","reconnect 줄 단위 문구 저장과 대소문자");
    w.host.open(nullptr);
}

static Bytes playSample(Bench& w) {
    Writer packets;
    auto send = [&](int id, const Writer& body) { packets.varint(id).varint(int(body.data.size())).raw(body.data.data(),body.data.size()); };
    InteractionInput in;
    in.hit = HitResult{};
    w.play.tick(send,in);
    w.play.inventory.item(0) = {};
    in.hit->type = HitResult::Block, in.hit->face = 1, in.hit->pos = {11,63,-4}, in.hit->location = {11.5,64,-3.5};
    in.attack = 1, w.play.tick(send,in);
    in.attack = 0, in.use = 1, in.hit->pos = {10,63,-4}, w.play.tick(send,in);
    in.hit->type = HitResult::Entity, in.hit->entity = 7, in.hit->location = {13,65,-3};
    in.attack = 1, in.use = 0, w.play.tick(send,in);
    in.hit = HitResult{}, w.play.tick(send,in);
    std::uint64_t sum = 14695981039346656037ull;
    for (auto byte : packets.data) sum = (sum ^ byte) * 1099511628211ull;
    std::printf("play sample %d %zu %llu\n",MC,packets.data.size(),sum);
    check(packets.data.size()==76 && sum==808040767568344536ull,"before와 같은 공격과 사용");
    return packets.data;
}

static void stackEvents(Desktop& d, addons::Link& link, lua::Script& a, lua::Script& b) {
    using C=addons::Controls;
    auto& w=d.w;
    auto& reg=w.game.registries;
    reg.readTags(Reader(Writer().varint(1).utf("item").varint(1).utf("swords").varint(1).varint(reg.id("minecraft:item","diamond_sword")).data));
    auto& sword=w.play.inventory.item(0);
    sword.components["minecraft:custom_name"]=parseSnbt(R"({text:"Mine",bold:1b})");
    sword.components["minecraft:custom_data"]=parseSnbt(R"({list:[11,22,33],word:"test",flag:1b})");
    sword.components.erase("minecraft:max_stack_size");
    check(ask(a,R"lua(
        held=player.item("mainhand")
        local data=item.component(held,"minecraft:custom_data")
        return item.component(held,"minecraft:custom_name")=="Mine" and data.list[2]==22 and data.flag
          and item.component(held.id,"minecraft:max_stack_size")==1 and not item.component(held,"minecraft:max_stack_size")
          and item.component(held,"minecraft:damage")==5 and #item.components(held)>3 and #item.components(held.id)>3
          and item.tagged(held,"minecraft:swords") and not item.tagged("apple","swords")
          and item.component("minecraft:apple","minecraft:food").nutrition==4 and not item.component("stone","minecraft:food")
    )lua")=="true","기본값과 바뀐 성분, 지운 값, 이름과 태그");
    sword.components["minecraft:damage"].integer=7;
    check(ask(a,"return item.component(held,'damage')")== "5","꺼내 놓은 표는 바뀌지 않음");
    check(ask(a,R"lua(
        for _,f in ipairs({item.component,item.components,item.tagged}) do
          if pcall(f) or pcall(f,false,'stone') or pcall(f,{},'x') or pcall(f,'bad:item','?') then return false end
        end
        for _,k in ipairs({'tooltip','item','use','attack','break','entities','block_entities','chunks','title'}) do
          if pcall(client.on,k,true) then return false end
        end
        return not pcall(item.redraw,1) and not pcall(item.components,{id='apple',count=0/0})
          and not pcall(item.components,{id='apple',damage=1e99}) and not pcall(item.tagged,'apple',false)
    )lua")=="true","아이템 인자와 사건 등록 검사");
    ask(b,R"lua(
        client.on("tooltip",function(v,t,i)
          second=(second or 0)+1
          assert(t[1].text=="added" and t[2].text=="one")
          table.insert(t,"end")
        end)
    )lua");
    ask(a,R"lua(
        client.on("tooltip",function(v,t,i)
          tipN=(tipN or 0)+1
          meta=i
          assert(v.count and t[1].text=="one")
          table.remove(t,2)
          table.insert(t,1,"added")
          t[3]={{text="two",color=0x345678,bold=true}}
          t[4]={item=v,count=3}
          t[5]={items={"apple",false,{id="stone",count=5},[5]="diamond"},columns=3}
          t[6]={image="pictures/dot.png",w=9,h=13}
          t[7]={bar=.4,color=0x55ff55,w=60}
          return dynamic
        end)
    )lua");
    if (!C::tooltip) return check(false,"설명 연결");
    auto tip=[&](int i, bool adv=false) {
        ItemLines lines;
        Style style;
        style.italic=true;
        lines.rows.resize(2),lines.rows[0].text={{style,U"one"}},lines.rows[1].text={{{},U"remove"}};
        lines.slot=i,lines.advanced=adv;
        C::tooltip(w.g,sword,lines);
        return lines.rows;
    };
    w.host.open(containerScreen(w.host));
    auto rows=tip(0);
    check(rows.size()==8 && rows[1].text.front().style.italic.value_or(false) && rows[2].text.front().style.bold.value_or(false)
        && rows[3].image && rows[4].width==54 && rows[4].height==36 && rows[5].height==13 && rows[6].width==60
        && ask(a,"return meta.slot==1 and meta.screen=='creative' and not meta.advanced and not meta.shift")=="true",
        "설명 줄 순서와 원래 모양, 아이템과 빈칸, 그림, 막대");
    if (rows.size()==8) for (auto& r:rows) if (r.image) r.image(w.g,5,5,r.width,r.height);
    for (int i=0;i<100;i++) tip(0);
    link.tick(),tip(0);
    check(ask(a,"return tipN")=="1" && ask(b,"return second")=="1","같은 설명은 틱과 프레임을 넘어 재사용");
    w.options.keys.shiftDown=true;
    tip(0),tip(0,true),tip(-1,true);
    check(ask(a,"return tipN==4 and meta.shift and meta.advanced and meta.slot==nil")=="true","Shift, 고급 정보와 칸에 따라 설명 갱신");
    ask(a,"dynamic=true"),sword.count++,tip(-1,true),tip(-1,true),link.tick(),tip(-1,true),tip(-1,true);
    check(ask(a,"return tipN")=="6" && ask(b,"return second")=="6","개수가 바뀌거나 요청한 틱마다 한 번만 새 설명");
    w.host.open(nullptr),w.options.keys.shiftDown=false;
    ask(a,"client.on('tooltip',function(v,t) t[1]='bad' t[2]=bad if not bad then error('bad tip') end end)");
    int errors=a.errors;
    for (auto code:{"nil","{bar=0/0}","{items={},columns=0}","{image='../x'}","{item='stone',count=1e40}","{items={[257]='stone'}}"}) {
        ask(a,std::string("bad=")+code);
        auto next=tip(++sword.count);
        check(next.size()==8 && next[0].text[0].text==U"added" && a.errors==++errors,"잘못된 설명은 한 함수의 수정만 버림");
    }
    ask(a,R"lua(
        client.on("draw_item",function(g,v,where)
          paints=(paints or 0)+1
          last=where
          g:fill(-40,-40,100,100,0xffffff)
        end)
    )lua");
    ask(b,"client.on('draw_item',function(g) g:fill(0,0,1,1,0xff0000) error('bad item') end)");
    if (!C::item) return check(false,"아이템 그리기 연결");
    const auto started=std::chrono::steady_clock::now();
    auto icon=newItemStack("minecraft:stone");
    auto draw=[&](const char* where="slot") { C::item(w.g,icon,20,20,where); };
    auto n=w.g.elements().size();
    auto before=b.errors;
    for (int i=0;i<1000;++i) draw();
    std::printf("timing item x 1000 %.3f ms\n",std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count());
    check(w.g.elements().size()==n+1000 && b.errors==before+1 && ask(a,"return paints")=="1","천 번 재생, 오류가 난 그림은 제외");
    w.view("probe").on.start();
    draw("hotbar"),draw("cursor"),draw("slot");
    icon.components["minecraft:damage"]=parseSnbt("3"),draw();
    check(ask(a,"return paints==4 and last=='slot'")=="true","위치와 성분별 그림");
    ask(a,"item.redraw()"),draw();
    for (int i=2;i<=512;++i) icon.count=i,draw();
    icon.count=1,draw(),icon.count=513,draw(),icon.count=1,draw();
    check(ask(a,"return paints")=="518","다시 그리기와 512개를 넘으면 오래된 것부터 버리기");
    auto& fresh=w.script("probe");
    ask(fresh,"client.on('draw_item',function(g) for i=1,65 do g:fill(i,0,1,1,1) end end)");
    n=w.g.elements().size(),draw();
    check(fresh.errors==1 && w.g.elements().size()==n+1,"한 아이템의 그리기 한도");
    w.view("probe").on.start();
    auto& paint=w.script("probe");
    ask(paint,"client.on('draw_item',function(g) count=(count or 0)+1 item.redraw() g:smooth() end)");
    draw(),draw(),draw(),link.tick(),draw(),draw();
    check(ask(paint,"return count")=="2","그리는 동안 다시 그리기를 요청해도 틱에 한 번만");
    w.view("probe").on.start();
}

static void interactionEvents(Bench& w, lua::Script& a, lua::Script& b, const Bytes& clean) {
    using C=addons::Controls;
    ask(b,"client.on('attack',function(t) other=(other or 0)+1 end) client.on('use',function() otherUse=true end)");
    ask(a,R"lua(
        attacks,uses=0,""
        client.on("attack",function(t,s)
          attacks=attacks+1
          last=t
          held=s
          if t and t.type=="entity" then entity=t end
          if stop then return false end
        end)
        client.on("use",function(t,s,h)
          uses=uses..h
          if stop or (main and h=="main") then return false end
        end)
        client.on("break",function(t) broken=t return false end)
    )lua");
    check(playSample(w)==clean && !clean.empty(),"통과한 공격과 양손 사용의 패킷 및 순서 번호");
    check(ask(a,R"(return attacks==3 and not last and entity.number==7 and entity.id=="minecraft:cat"
        and uses=="mainoff" and broken.id=="minecraft:stone" and broken.x==11 and broken.y==63 and broken.z==-4)")=="true",
        "엔티티 번호와 빈손 헛스윙, 깨기 전의 블록");
    ask(a,"stop=true attacks=0 uses='' broken=nil");
    ask(b,"other=0 otherUse=nil");
    InteractionInput in;
    in.hit=HitResult{};
    in.hit->type=HitResult::Block,in.hit->pos={10,63,-4},in.hit->face=1;
    in.hit->location={10.5,64,-3.5};
    in.attack=1,in.attackHeld=true;
    std::vector<int> sent;
    auto step=[&] { w.play.tick([&](int id,const Writer&){sent.push_back(id);},in); };
    step(),in.attack=0;
    for (int i=0;i<12;i++) step();
    check(sent.empty() && w.game.world.block(10,63,-4)!=0 && ask(a,"return attacks==1 and last.side=='up' and not broken")=="true"
        && ask(b,"return other")=="1","거절한 채굴은 반복하지 않고 다른 함수도 물음");
    in.hit->pos.x++,step(),in.attackHeld=false,step();
    in.hit=HitResult{},in.attack=1,step(),in.attack=0,in.use=1,step();
    check(sent.empty() && ask(a,"return uses=='mainoff' and attacks==3 and not last")=="true" && ask(b,"return otherUse")=="true",
          "다른 블록과 허공을 따로 물음, 두 손 모두 거절하면 전송 없음");
    ask(a,"stop=false main=true uses=''");
    in.hit->type=HitResult::Block,in.hit->pos={10,63,-4},in.hit->face=1,in.hit->location={10.5,64,-3.5};
    step();
    check(sent.size()==1 && ask(a,"return uses")=="mainoff","주 손을 막아도 다른 손으로 블록을 누름");
    sent.clear(),ask(a,"stop=true attacks=0 uses=''"),in.realAttack=in.realUse=0;
    in.attack=1,in.use=0,step(),in.attack=0,in.use=1,step();
    check(!sent.empty() && ask(a,"return attacks==0 and uses=='' and not broken")=="true","애드온이 누르면 공격·사용·깨기를 건너뜀");
    ask(a,"stop=false main=false");
    ask(b,"for _,name in ipairs({'attack','use','break'}) do client.on(name,function() error(name) end) end");
    int errors=b.errors;
    check(C::attack && C::use && C::broken && C::attack(*in.hit,{}) && C::use(*in.hit,{},1),"공격과 사용 오류는 통과");
    if (C::broken) C::broken({1,2,3},0);
    check(b.errors==errors+3,"깨기 알림 오류");
}

static void worldEvents(Bench& w, addons::Link& link, lua::Script& a, lua::Script& b) {
    using C=addons::Controls;
    const auto listen=R"lua(
        en,be,ch=0,0,0
        client.on("entities",function(add,del) en=en+1 e=add r=del end)
        client.on("block_entities",function(add,del) be=be+1 tiles=add erased=del end)
        client.on("chunks",function(add,del,change) ch=ch+1 l=add u=del c=change end)
    )lua";
    ask(w.script("zzz"),"client.on('entities',function() order=share.call('aaa','batched') end)");
    ask(w.script("aaa"),"share.offer('batched',function() return batched end) client.on('entities',function() batched=true end)");
    ask(b,listen),ask(a,listen);
    link.tick(),link.tick();
    check(ask(w.script("zzz"),"return order")=="true","의존 순서와 달라도 사건은 id 순서");
    for (auto* s:{&a,&b})
        check(ask(*s,"return en==1 and be==1 and ch==1 and #e==2 and #r==0 and #l==64 and #tiles==1 and tiles[1].id=='minecraft:chest'")=="true",
              "구독 시 현재 내용은 한 번만");
    auto& g=w.game;
    auto& world=g.world;
    auto set=[&](int x,const char* name) { world.setBlock({x,65,-4},g.blocks.defaultState(std::string("minecraft:")+name)); };
    set(10,"stone"),set(11,"chest"),set(9,"stone");
    g.entities.add(99,g.registries.id("minecraft:entity_type","cat")).pos={2,10,5};
    g.entities.handle(packets::play_in::REMOVE_ENTITIES,Reader(Writer().varint(1).varint(7).data));
    check(ask(a,"return en+be+ch")=="3","물체마다 호출하지 않음");
    link.tick(),link.tick();
    check(ask(a,R"(return en==2 and be==2 and ch==2 and e[1].number==99 and r[1].id=="minecraft:cat" and r[1].number==7
        and r[1].name and r[1].x==13 and r[1].z==-3 and #tiles==1 and #erased==1 and erased[1].x==10 and tiles[1].x==11
        and #c==1 and c[1].x==0 and c[1].z==-1)")=="true","추가와 삭제, 같은 청크의 중복 제거");
    auto& brief=g.entities.add(101,g.registries.id("minecraft:entity_type","cat"));
    brief.pos={9,66,1},brief.data[entityField("LivingEntity.DATA_HEALTH_ID")]=3.f;
    g.entities.handle(packets::play_in::REMOVE_ENTITIES,Reader(Writer().varint(1).varint(101).data));
    link.tick();
    check(ask(a,"return #e==1 and #r==1 and e[1].number==101 and e[1].yaw and e[1].health==3 and r[1].x==9")=="true","한 틱 사이에 생겼다 사라진 것");
    auto center=[&](int x) { world.handle(packets::play_in::SET_CHUNK_CACHE_CENTER,Reader(Writer().varint(x).varint(0).data)); };
    center(50),link.tick();
    check(ask(b,"return #u==64 and erased[1].x==11")=="true","시야를 벗어나면 청크와 블록 엔티티가 사라짐");
    center(0),link.tick();
    check(ask(b,"return #l==64 and tiles[1].x==11")=="true","시야에 다시 들어온 청크");
    link.event(addons::Dimension),link.tick();
    check(ask(a,"return #l==64 and #tiles==1 and #e==2 and #r==0")=="true","차원 전환 시 처음부터");
    if (C::block) for (int i=0;i<4097;i++) C::block(world,{0,i,0},-1,0);
    link.tick();
    check(ask(a,"return #tiles")=="4096","한 목록은 4096개");
    link.tick();
    check(ask(a,"return #tiles==1 and tiles[1].y==4096")=="true","나머지는 다음 틱에");
    ask(b,"for _,name in ipairs({'entities','block_entities','chunks'}) do client.on(name,function() error(name) end) end");
    int errors=b.errors;
    set(11,"stone"),g.entities.handle(packets::play_in::REMOVE_ENTITIES,Reader(Writer().varint(1).varint(99).data)),link.tick();
    check(b.errors==errors+3 && ask(a,"return r[1].number==99 and #erased==1 and #c==1")=="true","사건별 오류를 따로 처리");
}

static void nativeItems(Desktop& d, lua::Script& a) {
    auto& w=d.w;
    ask(a,R"lua(
        pictures={}
        client.on("draw_item",function(g,s,place)
          pictures[place..s.id]=(pictures[place..s.id] or 0)+1
          g:fill(0,0,2,2,0x77ff66)
        end)
        client.on("tooltip",function(s,lines,info)
          hovered=info.slot
          screenName=info.screen
          calls=(calls or 0)+1
          table.insert(lines,1,"first")
        end)
    )lua");
    w.in.hotbar[0].stack=w.in.hotbar[1].stack=newItemStack("minecraft:stone");
    w.in.offhand.stack=newItemStack("minecraft:apple");
    for (int i=0;i<2;i++) w.feed.hud.draw(w.g,w.in,Hud::Hotbar);
    check(ask(a,"return pictures['hotbarminecraft:stone']==1 and pictures['hotbarminecraft:apple']==1")=="true","실제 단축바의 겹치는 칸과 다른 손");
    auto& inv=w.play.inventory;
    inv.open(7,"generic_9x3");
    inv.slot(0)=newItemStack("minecraft:apple",3);
    w.host.open(containerScreen(w.host));
    auto panel=d.now->panel();
    for (int i=0;i<2;i++) d.now->draw(w.g,panel.x+12,panel.y+23,.5f);
    check(ask(a,"return screenName=='container' and hovered==1 and calls==1 and pictures['slotminecraft:apple']==1")=="true",
          "컨테이너의 실제 칸 그림과 설명");
    inv.carried()=newItemStack("minecraft:apple",2);
    d.now->draw(w.g,25,25,.5f);
    check(ask(a,"return pictures['cursorminecraft:apple']")=="1","마우스에 붙은 아이템");
    inv.carried()={};
    w.host.open(nullptr);
    inv.close(w.host.send);
}

// 글 속의 얼굴: 접속자 목록의 프로필을 담아 두어 나간 뒤에도 남는다
static void faces(Desktop& d, lua::Script& a) {
    auto& w=d.w;
    auto& hud=w.feed.hud;
    const Uuid id{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    const std::string text=lua::uuidText(id);
    check(lua::uuidFrom(text)==id && !lua::uuidFrom("Alex") && !lua::uuidFrom("01020304-0506-0708-090a-0b0c0d0e0fzz") && !lua::uuidFrom("0102030400506-0708-090a-0b0c0d0e0f10"),"UUID 읽기");
    auto& one=w.game.players[id];
    one.id=id;
    one.profile=parseSnbt(R"({id:[I;16909060,84281096,151653132,219025168],name:"Robin",properties:[{name:"textures",value:"c2tpbg=="}]})");
    const auto face=[&](const std::string& part) {  // 채팅의 맨 아래 줄에 있는 얼굴
        ask(a,"chat.show({"+part+",' hi'})");
        w.frame();  // 보일 것은 다음 프레임에 나온다
        w.line(0);
        std::optional<FontDescription> found;
        if (const StyledText* line=hud.visibleChatLine(0)) for (const StyledRun& run:*line) if (run.style.font && run.style.font->kind==FontDescription::PlayerSprite) found=*run.style.font;
        return found;
    };
    w.frame();  // 앞의 검사가 남긴 줄
    for (const std::string& who:{std::string("Robin"),text}) {
        const auto f=face("{player='"+who+"'}");
        check(f && f->kind==FontDescription::PlayerSprite && f->hat && snbt(f->profile)==snbt(one.profile),"목록에 있는 사람의 스킨을 담는다: "+who);
    }
    const auto bare=face("{player='Robin',hat=false,hover='x',color=0xff0000}");
    check(bare && !bare->hat,"겉 레이어 없이, 다른 꾸밈과 함께");
    w.game.players.erase(id);
    const auto gone=face("{player='"+text+"'}");
    check(gone && uuidOf(gone->profile)==id && !gone->profile.find("properties"),"목록에 없으면 UUID 만");
    const auto named=face("{player='Robin'}");
    check(named && named->profile.string("name")=="Robin" && !named->profile.find("id"),"목록에 없으면 이름만");
    check(ask(a,"for _,bad in ipairs{{player=''},{player=1},{player=('x'):rep(37)},{player='Robin',hat=1}} do if pcall(chat.show,{bad}) then return false end end return true")=="true","틀린 얼굴 조각");
    check(ask(a,"return client.translate('options.generic_value',{{player='Robin'}},'B')~=nil")=="true","번역의 인자로도");
    ask(a,"client.on('chat',function(t,i) returned=i.parts return {text=i.parts,before={{player='"+text+"'},' '}} end)");
    hud.addChat(Component::head(id),{},0,Hud::ChatSource::Server);
    w.line(0);
    int facesShown=0;
    if (const StyledText* line=hud.visibleChatLine(0)) for (const StyledRun& run:*line) facesShown+=run.style.font && run.style.font->kind==FontDescription::PlayerSprite;
    check(facesShown==2 && ask(a,"return returned[1].player")==text,"받은 얼굴 조각을 그대로 되돌려 준다: "+std::to_string(facesShown));
}

static void richText(Desktop& d, lua::Script& a, lua::Script& b) {
    using C=addons::Controls;
    auto& w=d.w;
    auto& hud=w.feed.hud;
    check(ask(a,R"lua(
        local cyclic={}
        cyclic[1]={text="x",hover=cyclic}
        local many={key=("%1$s"):rep(32),with={"X"}}
        for i=1,3 do many={key=("%1$s"):rep(32),with={many}} end
        if pcall(chat.show,{many}) then return false end
        if client.translate("options.generic_value",{{text="A",bold=true}},"B")~="A: B" then return false end
        for _,bad in ipairs({{},true,{false},cyclic,{{text="x",bold=1}},{{text="x",color=0/0}},{{text="x",color=1e80}},
             {{text="x",url="file:///x"}},{{text="x",run="cmd"}},{{text="x",copy="a",suggest="b"}},
             {{key=true}},{{key=""}},{{text="x",font="../bad"}},{{key="x",with=9}},{{text="x",hover={item="invalid_id"}}}}) do
          for _,f in ipairs({hud.title,chat.show,hud.actionbar}) do
            if pcall(f,bad) then return false end
          end
        end
        local parts={}
        for i=1,129 do parts[i]="a" end
        return not pcall(chat.show,parts)
    )lua")=="true","꾸민 글 길이, 순환, 색, 동작, 번역 검사");
    ask(b,R"lua(
        client.on("title",function(kind,text,i)
          last,what,info=kind,text,i
          if kind=="title" then return {"[",text,"]"} end
        end)
        client.on("chat",function(text,i) seen=text pieces=i.parts end)
    )lua");
    ask(a,R"lua(
        client.on("chat",function(text,i)
          orig=i.parts
          if text=="bad" then return {before="!",text={{text="bad",bold=2}}} end
          if text=="word" then return {before={{text="<",color=0x88ff99}},after={">"},text={{text="new",bold=true}}} end
        end)
        client.on("title",function(kind,text,i)
          kinds=(kinds or "")..kind
          if text=="error" then error("title") end
          if text=="parts" then return {
            {text="r",run="/help",hover={item="apple",count=3},strikethrough=true,font="minecraft:default"},
            {text="s",suggest="/say ",obfuscated=true},{text="u",url="https://example.org"}
          } end
          if kind=="title" then return {{text=text,color=0x557799,underlined=true,italic=true,copy="yes",hover={"hint"}}} end
          if kind=="times" then return {stay=i.stay+5} end
          if kind=="clear" or kind=="subtitle" then return false end
          if kind=="actionbar" then return {{key="options.generic_value",with={"a",{"b"}}}} end
        end)
    )lua");
    hud.setTitle(Component::literal("test"));
    check(ask(b,R"(local p=info.parts[1] return what=="test" and p.color==0x557799 and p.underlined and p.italic and p.copy=="yes" and p.hover[1].text=="hint")")=="true",
          "제목 색과 꾸밈, 복사와 마우스 설명 전달");
    Component line=Component::literal("original");
    int durations[]={10,50,20};
    check(C::title && C::title("title",&line,nullptr) && lua::plain(line,&w.language)=="[original]" &&
          C::title("times",nullptr,durations) && durations[1]==55 && ask(b,"return info.fade_in==10 and info.stay==55 and info.fade_out==20")=="true",
          "ID 순으로 제목과 시간 변경");
    check(C::title && !C::title("subtitle",&line,nullptr) && !C::title("clear",nullptr,nullptr),"부제와 지우기 거절");
    w.feed.handle(packets::play_in::CLEAR_TITLES,Reader(Writer().boolean(true).data),0);
    check(ask(b,"return last")=="clear","제목 초기화 패킷");
    hud.setOverlayMessage(Component::literal("bar"));
    check(ask(b,"return last=='actionbar' and what=='a: b'")=="true","번역과 인자가 있는 액션바");
    hud.setTitle(Component::literal("parts"));
    check(ask(b,R"lua(
        local p=info.parts
        return p[1].hover.id=="minecraft:apple" and p[1].hover.count==3 and p[1].run=="/help" and p[1].strikethrough
          and p[1].font=="minecraft:default" and p[2].obfuscated and p[2].suggest=="/say " and p[3].url=="https://example.org"
    )lua")=="true","꾸민 글과 아이템 설명·명령·제안·링크를 다시 읽음");
    hud.setTitle(Component::literal("error"));
    check(a.errors==1 && ask(b,"return what")=="error","제목 오류 때 원문");
    ask(a,"client.on('title',function(k) if k=='times' then return {fade_in=4,stay=0/0} end end)");
    if (C::title) C::title("times",nullptr,durations);
    check(a.errors==2 && durations[0]==10 && durations[1]==60,"잘못된 시간은 그 함수 전체를 제외");
    auto word=Component::literal("word");
    word.style.color=0x123456;
    word.style.clickEvent=std::make_shared<Nbt>(parseSnbt(R"({action:"run_command",command:"/tell player hello"})"));
    ChatInfo info{"player",nullptr,&w.game.myUuid,"secure"};
    hud.addChat(word,{},0,Hud::ChatSource::Player,&info);
    check(w.line(0)==U"<new>" && ask(a,"return orig[1].color==0x123456 and orig[1].run=='/tell player hello'")=="true"
          && ask(b,"return seen=='new' and pieces[1].bold")=="true",
          "서명한 말의 앞뒤와 본문, 원래 색과 클릭");
    const auto before=w.g.elements().size();
    hud.draw(w.g,w.in,Hud::Chat);
    bool marked=false;
    for (auto i=before;i<w.g.elements().size();i++) {
        const auto& box=w.g.elements()[i].bounds;
        if (box.x==0 && box.w==2 && box.h==9) marked=true;
    }
    check(marked,"바꾼 서명 메시지의 표시");
    for (const char* action:{R"({action:"run_command",command:"/AUTH:LOGIN secret"})",R"({action:"open_file",path:"local"})",R"({action:"custom",id:"private"})"}) {
        word.style.clickEvent=std::make_shared<Nbt>(parseSnbt(action));
        hud.addChat(word,{},0,Hud::ChatSource::Player,&info);
        check(ask(a,"local p=orig[1] return not p.run and not p.suggest and not p.copy and not p.url")=="true","비공개 동작을 내주지 않음");
    }
    hud.addChat(Component::literal("bad"),{},0,Hud::ChatSource::Server);
    check(a.errors==3 && w.line(0)==U"bad","잘못 꾸민 대체 문장 제외");
    check(ask(a,R"lua(
        client.command("colors",{help={{text="Help",italic=true}},usage={{text="<what>",color=0xff5500}},run=function() end})
        return not pcall(client.command,"invalid",{help={{color=1}},run=function() end})
    )lua")=="true" && w.host.extraCommands.count("colors") && w.host.extraCommands.at("colors").help &&
          w.host.extraCommands.at("colors").help->extra[0].style.italic.value_or(false),"명령 도움말과 사용법 꾸미기");
    check(ask(a,R"lua(
        local parts={{text="a",hover={item="apple"},run="/help",font="minecraft:default"},
          {text="b",suggest="/say ",strikethrough=true},{text="c",url="https://example.org",obfuscated=true}}
        chat.show(parts) hud.actionbar(parts) hud.title(parts,{subtitle=parts})
        page=screen.open{title=parts,layout=function(s)
          s:button{text=parts,tooltip=parts}
          s:choice{options={parts,"x"}}
          s:field{hint=parts}
          s:slider{text=parts,unit={"%"},min=1,max=10}
        end}
        return page~=nil
    )lua")=="true" && d.now && a.errors==3,"메시지와 화면·위젯에 같은 형식");
    w.host.open(nullptr);
}

static void videos(Desktop& d, addons::Link& link, lua::Script& a) {  // 플레이어를 정말로 켜는 것은 dev/tools/live/cinema_live.py
    auto& w=d.w;
    check(ask(a,R"lua(
        for _,t in ipairs{{},{id="short"},{id="aaaaaaaaaa!"},{id="aaaaaaaaaaa",start=-1},{id="aaaaaaaaaaa",volume=101},{id="aaaaaaaaaaa",captions="k o"}} do
          if pcall(video.play,t) then return "played" end
        end
        return not pcall(video.thumbnail,"x") and not pcall(video.play) and video.play{id="aaaaaaaaaaa"}==nil
    )lua")=="true","video: 잘못된 인자, 창이 없으면 nil");
    w.place.window=&w;
    w.feed.hud.guests=addons::chat(w.place);
    auto& v=w.view("kit");
    const auto answer=[&](bool yes) { for (int y=100;y<340 && d.now;y+=8) d.click(yes?240:400,y); };
    check(ask(a,"v=video.play{id='aaaaaaaaaaa',start=5} return v:state()=='asking' and v:time()==nil and getmetatable(v)==false")=="true","처음에는 묻는다");
    v.frame(2,true);
    check(d.now && std::string_view(d.now->panel().name)=="confirm","본체가 묻는 창");
    d.draw(), answer(false);
    check(!d.now && w.options.get("videoAllowed.kit").empty() && ask(a,"return v:state()=='stopped' and video.play{id='aaaaaaaaaaa'}==nil")=="true","아니요: 게임을 끌 때까지 다시 묻지 않는다");
    v.on.noVideo=false;
    ask(a,"v=video.play{id='aaaaaaaaaaa'}"), v.frame(2,true), answer(true);
    check(!d.now && w.options.get("videoAllowed.kit")=="true" && ask(a,"return v:state()")=="loading","예: 그 인스턴스에 적어 둔다");
    check(ask(a,"local old=v v=video.play{id='bbbbbbbbbbb',captions='ko',volume=0} v:volume(10) v:seek(3) return v:state()=='loading' and old:state()=='stopped' and not pcall(v.volume,v,101) and not pcall(v.place,v,0,0,0,9)")=="true","다음부터는 묻지 않고, 새 것이 앞의 것을 끝낸다");
    check(ask(a,R"lua(
        local flat=v
        v=video.play{id='aaaaaaaaaaa',picture=720}
        local fine=v:state()=='loading' and not pcall(v.place,v,1,2,300,200) and not pcall(video.play,{id='aaaaaaaaaaa',picture=100}) and not pcall(video.play,{id='aaaaaaaaaaa',picture=720.5})
        client.on("draw_world",function(w)
          if seen then return end
          seen=true
          w:image(v,1,2,3,"north",16,9) w:image(flat,1,2,3,"north",16,9)
          v=video.play{id='aaaaaaaaaaa'}
          refused=not pcall(w.image,w,v,1,2,3,"north",16,9)
        end)
        return fine
    )lua")=="true","그림으로 그리는 영상");
    v.on.ticks++;
    check(std::none_of(v.sketch(1).begin(),v.sketch(1).end(),[](const auto& m) { return m.kind==lua::Mark::Image; }) && ask(a,"return seen and refused")=="true","아직 장면이 없거나 끝난 영상은 그리지 않고, 창 위의 영상은 거절한다");
    check(ask(a,"v:stop() return v:state()")=="stopped","v:stop");
    ask(a,"v=video.play{id='aaaaaaaaaaa'}"), link.event(addons::Leave);
    check(!v.on.film,"서버를 떠나면 끝난다");
    link.event(addons::Join);
    w.place.window=nullptr;
    w.feed.hud.guests=addons::chat(w.place);
}
static void chatLines(Desktop& d, lua::Script& s) {
    auto& w = d.w;
    auto& hud = w.feed.hud;
    hud.clearChat();
    check(ask(s,R"lua(
        line=chat.show("waiting")
        local gone=chat.show("drop")
        return gone:remove() and not gone:remove() and not gone:get() and not gone:set("back")
            and line:set({{text="ready",bold=true}}) and line:get().parts[1].bold and line:get().kind=="local"
    )lua")=="true","아직 띄우지 않은 말의 교체와 삭제");
    w.view("kit").frame(2,true);
    check(w.line(0)==U"ready" && ask(s,"return line:set('shown') and line:get().text=='shown'")=="true" &&
          w.line(0)==U"shown" && ask(s,"return line:remove() and not line:get()")=="true" && w.line(0)!=U"shown","화면에 뜬 말");
    check(ask(s,"return pcall(chat.show,'a','b') and pcall(client.picture,4,4,2)")=="true","남는 인자는 전처럼 무시한다");
    ask(s,R"lua(client.on("chat",function(text,info)
        if info.overlay then overlay=info.line==nil
        else
            incoming=info.line
            inside=incoming:get().text
            assert(incoming:set("during") and incoming:get().text=="during")
        end
    end))lua");
    ChatInfo info{"player",nullptr,&w.game.myUuid,"secure"};
    hud.addChat(Component::literal("original"),{},73,Hud::ChatSource::Player,&info);
    hud.overlayChat(Component::literal("overlay"));
    check(ask(s,"local m=incoming:get() return overlay and inside=='original' and m.text=='during' and m.sender=='Tester' and m.kind=='player' and m.uuid and incoming:set('edited')")=="true","보낸 이와 액션바");
    hud.replaceChat(73,Component::literal("deleted"),{});
    check(ask(s,"return incoming:get().text")=="deleted","서명 번호로 바꿔도 같은 말");
    for (int i=0;i<hud.chatLimit;++i) hud.addChat(Component::literal("another"));
    check(ask(s,"return not incoming:get() and not incoming:set('late') and not incoming:remove()")=="true","밀려난 말");
    hud.clearChat();
    ChatSession history(w.host);
    auto screen = std::make_unique<ChatScreen>(w.host,history,hud);
    screen->visibleLine = [&](int i) { return hud.visibleChatLine(i); };
    screen->chat.scale = .5, screen->chat.width = 0, screen->chat.spacing = .5, screen->chat.focusedHeight = .0625;
    const auto before = w.in.chat;
    w.in.chat = screen->chat;
    w.host.open(std::move(screen));
    ask(s,"wrapped=chat.show(('Word '):rep(8))");
    w.view("kit").frame(2,true);
    hud.addChat(Component::literal("below"));
    check(w.line(0)==U"below","접힌 말 밑에 한 줄 더");
    hud.scrollChat(1);
    check(!w.line(1).empty() && ask(s,R"lua(
        local a,b=chat.at(4,317),chat.at(4,310)
        return a==wrapped and b==a and a:get().text==wrapped:get().text and b:remove() and not a:get() and not wrapped:get()
    )lua")=="true","배율과 간격이 있는 채팅의 두 줄이 같은 말");
    w.host.open(nullptr);
    check(ask(s,"return chat.at(4,317)")== "nil","닫힌 채팅");
    w.in.chat = before;
    hud.clearChat();
}

static void chatRequests(Desktop& d, lua::Script& a, lua::Script& b, addons::Link& link) {  // 이슈 48~51
    auto& w = d.w;
    auto& hud = w.feed.hud;
    auto& v = w.view("kit");
    // 설정이 바뀐 것 알기
    ask(a,"changes={} client.on('setting',function(id) changes[#changes+1]=id..'='..tostring(setting(id)) end)");
    link.tick();
    check(ask(a,"return #changes")=="0","처음 값은 바뀐 것이 아니다");
    w.options.extraText["kit.words"]="one", link.tick(), link.tick();
    check(ask(a,"return table.concat(changes,' ')")=="words=one","바뀌면 한 번");
    w.options.extraText["kit.words"]="two", w.options.extraText["kit.words"]="one", link.tick();
    check(ask(a,"return #changes")=="1","틱 사이에 돌아온 것은 알리지 않는다");
    w.options.extraText["kit.words"]="off", v.idle();
    check(ask(a,"return changes[2]")=="words=off","월드 밖에서 바꾼 것도");

    // 가운데에 끼우기
    hud.clearChat(), a.handlers[lua::Script::Chat].clear();
    ask(a,"put=nil client.on('chat',function(t) got=t if put then return put end end)");
    const auto say = [&](Component text, const ChatInfo* info = nullptr) { hud.addChat(std::move(text),{},0,Hud::ChatSource::Player,info); return w.line(0); };
    Component whole = Component::translatable("chat.type.text",{Component::literal("Alex"),Component::literal("hi 한글")});
    whole.with[0].style.insertion = "Alex", whole.with[0].style.clickEvent = std::make_shared<const Nbt>(parseSnbt("{action:custom,id:'a:b'}"));
    ask(a,"put={insert={at=2,text='*'}}");
    const auto shows = [&](Component text, std::u32string want, const std::string& what) {
        const auto line = say(std::move(text));
        std::u16string s;
        for (const char32_t c : line) s += char16_t(c);
        check(line==want,what+": "+widgets::utf8(s)+" <- "+ask(a,"return got"));
    };
    shows(whole,U"<*Alex> hi 한글","이름 앞에 끼운다");
    int kept = 0;
    if (const StyledText* line = hud.visibleChatLine(0)) for (const auto& run : *line) kept += run.style.insertion=="Alex" && run.style.clickEvent && run.text==U"Alex";
    check(kept==1,"나머지의 동작과 삽입 글은 그대로다");
    ask(a,"put={insert={at=5,text='|'}}");
    shows(whole,U"<Ale|x> hi 한글","낱말의 가운데");
    kept = 0;
    if (const StyledText* line = hud.visibleChatLine(0)) for (const auto& run : *line) kept += run.style.insertion=="Alex";
    check(kept==2,"나뉜 두 조각이 모두 꾸밈을 지닌다");
    ask(a,"put={insert={at=#got+1,text='!'},before='[',after=']'}");
    shows(whole,U"[<Alex> hi 한글!]","맨 끝과, 앞뒤에 붙인 것");
    ask(a,"put={insert={at=6,text='+'}}");
    shows(Component::literal("§cRed §lbold"),U"Re+d bold","색 글자도 글의 길이에 든다");
    bool red = false;
    if (const StyledText* line = hud.visibleChatLine(0)) for (const auto& run : *line) red |= run.text==U"d " && run.style.color==0xff5555u;
    check(red,"나뉜 뒤쪽도 색을 잇는다");
    w.in.chat.colors = false, w.line(0);
    bool plainText = true;
    if (const StyledText* line = hud.visibleChatLine(0)) for (const auto& run : *line) plainText &= !run.style.color;
    w.in.chat.colors = true;
    check(plainText && w.line(0)==U"Re+d bold","채팅의 색을 끄면 나뉜 뒤쪽도 꺼진다");
    ask(a,"put={insert={at=3,text='+'}}");
    shows(Component::literal("§cRed §lbold"),U"+Red bold","§ 와 그 글자를 떼어 놓지 않는다");
    ask(b,"client.on('chat',function() return {insert={at=1,text='b'}} end)");
    ask(a,"put={insert={at=3,text='a'}}");
    check(say(Component::literal("1234"))==U"b12a34","두 애드온의 자리는 모두 받은 글에서 센다");
    ask(b,"client.on('chat',function() return {text='new'} end)");
    check(say(Component::literal("1234"))==U"new","뒤에서 통째로 바꾸면 끼운 것도 사라진다");
    b.handlers[lua::Script::Chat].clear();
    const int errors = a.errors;
    for (const char* wrong : {"{insert={at=0,text='x'}}","{insert={at=6,text='x'}}","{insert={at=2}}","{insert={text='x'}}","{insert={at=1,text='x'},text='y'}"}) {
        ask(a,std::string("put=")+wrong);
        check(say(Component::literal("1234"))==U"1234",std::string("잘못 적으면 그대로 둔다 ")+wrong);
    }
    ask(a,"put={insert={at=2,text='x'}}");
    check(say(Component::literal("한글"))==U"한글" && a.errors==errors+6,"글자의 가운데에는 끼우지 못한다");
    a.errors = errors;
    ChatInfo secure{"player",nullptr,&w.game.myUuid,"secure"};
    say(Component::literal("signed"),&secure);
    check(w.line(0)==U"sxigned","서명된 말에도 끼우고, 고친 표시가 붙는다");

    // 한 줄의 투명도
    const auto alphaOf = [&] {
        GuiGraphics g(1280,720,2,w.atlas,w.fonts,w.font,w.language);
        HudInput in = w.in;
        in.chat.opacity = 1, in.backgroundOpacity = 1;
        auto others = std::exchange(hud.guests,{});  // 애드온들이 채팅 뒤에 그리는 것은 빼고
        hud.draw(g,in,Hud::Chat);
        hud.guests = std::move(others);
        std::pair<int,int> most{0,0};  // 배경, 글
        for (const auto& draw : GuiRenderer().prepare(g).draws) {  // 글자는 그림이 있고 배경은 없다
            const std::size_t stride = draw.vertices.size()/std::size_t(std::max(1,draw.quads*4));
            for (std::size_t at = draw.texture.empty() || stride==28 ? 15 : 23; at < draw.vertices.size(); at += stride) { auto& m = draw.texture.empty() ? most.first : most.second; m = std::max(m,int(draw.vertices[at])); }
        }
        return most;
    };
    hud.clearChat();
    ask(a,"put={opacity=0.5}"), ask(b,"client.on('chat',function(_,i) other=i.line return {opacity=0.5} end)");
    say(Component::literal("dim"));
    const auto both = alphaOf();
    check(ask(b,"return other:opacity(nil)")=="true","다른 애드온의 것을 거둔다");
    const auto one = alphaOf();
    ask(a,"put={opacity=1}"), b.handlers[lua::Script::Chat].clear();
    hud.clearChat(), say(Component::literal("dim"));
    const auto plain = alphaOf();
    check(plain.second>200 && std::abs(one.second*2-plain.second)<=2 && std::abs(both.second*4-plain.second)<=4 && one.first==plain.first && both.first==plain.first,
        "배경은 그대로 두고 글만, 애드온끼리는 곱한다: "+std::to_string(plain.second)+" "+std::to_string(one.second)+" "+std::to_string(both.second)+" / "+std::to_string(one.first)+" "+std::to_string(plain.first));
    ask(a,"put=nil"), a.handlers[lua::Script::Chat].clear();
    ask(a,"client.on('chat',function(_,i) i.line:opacity(0) error('no') end)");
    hud.clearChat(), say(Component::literal("dim"));
    check(alphaOf().second==plain.second,"처리기가 틀리면 흐리게 한 것도 없던 일이 된다");
    a.errors = errors, a.handlers[lua::Script::Chat].clear();
    ask(a,"mark=chat.show('mine') mark:opacity(0)"), v.frame(2,true), w.line(0);
    check(ask(a,"return mark:opacity(0.25) and mark:opacity(nil) and not pcall(mark.opacity,mark,2) and not pcall(mark.opacity,mark)")=="true","제 줄과 잘못된 값");
    check(ask(a,"mark:remove() return mark:opacity(1)")=="false","사라진 줄");

    // 채팅의 Tab 과 입력칸에 적기
    ChatSession history(w.host);
    const auto open = [&](const std::string& text) {
        auto screen = std::make_unique<ChatScreen>(w.host,history,hud,text);
        screen->visibleLine = [&](int i) { return hud.visibleChatLine(i); };
        w.host.open(std::move(screen));
        return static_cast<ChatScreen*>(d.now.get());
    };
    auto* chat = open("");
    const auto tells = [&](int key, int mods = 0) { return chat->tellsKey({key,0,{mods}}); };
    check(tells(43) && tells(43,1) && tells(75) && tells(78) && tells(58) && tells(69) && !tells(43,64) && !tells(4) && !tells(30) && !tells(44) && !tells(40) && !tells(42) && !tells(225) && !tells(57) && !tells(70),
        "채팅에서는 글자가 되지 않는 키만 알린다");
    chat->insertText("/login x",true);
    check(!tells(43),"로그인 명령어를 치는 동안에는 그것도 알리지 않는다");
    chat->insertText("/say x",true);
    check(tells(43) && chat->completes(),"명령어면 Tab 은 게임의 것이다");
    chat->insertText("",true);
    check(!chat->completes(),"빈칸의 Tab 은 아니다");
    chat->insertText("Tes",true);
    check(chat->completes(),"치던 이름을 완성할 수 있다");
    chat->insertText("zzz",true);
    check(!chat->completes(),"완성할 것이 없다");
    ask(a,"client.on('screen_key',function(name,down,info) keyed=name..tostring(down)..tostring(info.shift)..tostring(info.control)..tostring(info.alt)..tostring(info.completing) return name~='tab' end)");
    check(!addons::Controls::input(w.host,*chat,chat->panel(),{addons::ScreenInput::Key,43,true,0,0,0,0,1}) && ask(a,"return keyed")=="tabtruetruefalsefalsefalse","함께 눌린 것과 완성할지: "+ask(a,"return keyed"));
    int opened = 0;
    std::string with;
    w.host.chat = [&](const std::string& text) { ++opened, with = text, open(text); };
    check(ask(a,"return pcall(chat.write,'x')")=="false","누르지 않았으면 적지 못한다");
    a.gesture = true;
    check(ask(a,"return chat.write('/msg Alex ')")=="true" && chat->editor().value()=="/msg Alex " && !opened,"열린 채팅의 글을 바꾼다");
    check(ask(a,"return not pcall(chat.write,'a\\nb') and not pcall(chat.write,'§c') and not pcall(chat.write,('x'):rep(257)) and not pcall(chat.write)")=="true","한 줄이어야 한다");
    w.host.open(nullptr);
    check(ask(a,"return chat.write('hi')")=="true" && opened==1 && with=="hi" && static_cast<ChatScreen*>(d.now.get())->editor().value()=="hi","닫혀 있으면 적은 채로 연다");
    w.host.open(menus::pause(w.host));
    check(ask(a,"return chat.write('hi')")=="false" && opened==1,"게임의 다른 화면 위로는 열지 않는다");
    w.host.open(nullptr);
    history.draft = "/kept draft";
    ask(a,"chat.write('/')");
    check(dynamic_cast<ChatScreen*>(d.now.get()) && static_cast<ChatScreen*>(d.now.get())->editor().value()=="/","쓰다 만 글이 있어도 적은 것이 들어간다");
    w.host.open(nullptr), history.draft.clear(), opened = 1;
    ask(a,"screen.open{layout=function(s) s:button{x=5,y=5,text='Reply',on=function() wrote=chat.write('/r ') end} end}"), v.frame(2,true);
    a.gesture = false;
    check(d.now && lua::mine(&a,d.now.get()),"제 화면");
    d.click(20,12);
    check(ask(a,"return wrote")=="true" && opened==2 && dynamic_cast<ChatScreen*>(d.now.get()) && !a.page,"제 화면의 단추로 채팅을 열면 그 화면은 닫힌다");
    w.host.chat = {};
    w.host.open(nullptr);

    // 아이템 그림이 있는 단추
    ask(a,R"lua(screen.open{layout=function(s)
        only=s:button{x=10,y=10,w=20,h=20,icon="minecraft:ender_chest"}
        both=s:button{x=40,y=10,w=80,h=20,text="Chest",icon={id="minecraft:stone",count=2}}
        badIcon=pcall(s.button,s,{icon="minecraft:nope"})
        both:set{icon=false} both:set{icon="minecraft:apple"}
    end})lua"), v.frame(2,true);
    std::vector<std::pair<std::string,std::array<int,2>>> items;
    {
        GuiGraphics g(1280,720,2,w.atlas,w.fonts,w.font,w.language);
        g.resolveItem = [&](const ItemStack& s,const ItemContext&,ItemRender&) { items.push_back({s.item,{}}); };
        if (d.now) d.now->draw(g,0,0,0);
    }
    check(items.size()==2 && items[0].first=="minecraft:ender_chest" && items[1].first=="minecraft:apple" && ask(a,"return badIcon")=="false" && ask(a,"return only:get().kind")=="button","단추에 아이템을 그린다: "+std::to_string(items.size()));
    w.host.open(nullptr);
    hud.clearChat();
}

static void chatScrolling(Desktop& d, lua::Script& a) {  // 이슈 42
    auto& w = d.w;
    auto& hud = w.feed.hud;
    a.handlers[lua::Script::Chat].clear(), hud.clearChat();
    ask(a,"mark=chat.show('needle')"), w.view("kit").frame(2,true);
    for (int i=1;i<50;i++) hud.addChat(Component::literal("line "+std::to_string(i)));
    w.line(0);
    check(ask(a,"return chat.scroll()==nil and chat.rows()==nil and chat.scroll(3)==nil")=="true","닫힌 채팅에서는 아무 일도 없다");
    ChatSession history(w.host);
    auto screen = std::make_unique<ChatScreen>(w.host,history,hud);
    screen->visibleLine = [&](int i) { return hud.visibleChatLine(i); };
    w.host.open(std::move(screen));
    const auto draw = [&] {
        GuiGraphics g(1280,720,2,w.atlas,w.fonts,w.font,w.language);
        g.resolveItem = w.g.resolveItem;
        d.now->draw(g,0,0,0);
        int scissors = 0;
        for (const auto& one : GuiRenderer().prepare(g).draws) scissors += one.scissor.has_value();
        return scissors;
    };
    check(!draw(),"쓰지 않으면 자르지 않는다");
    const auto place = [&] { return ask(a,"local at,most=chat.scroll() return at..'/'..most"); };
    check(place()=="0.0/30","처음 자리와 가장 위: "+place());
    check(ask(a,"return chat.scroll(12.5)")=="12.5" && draw()>0 && w.line(0)==U"line 37","소수로 올린다");
    check(ask(a,"return chat.scroll(1000)")=="30.0" && !draw(),"끝을 넘지 않는다");
    hud.scrollChat(-7);
    check(place()=="23.0/30","휠은 그 자리에서부터");
    check(ask(a,"return chat.scroll(mark)")=="30.0","보이지 않는 줄이 보일 만큼만");
    check(ask(a,"return chat.scroll(chat.rows()[10].line)")=="30.0","이미 보이면 그대로");
    ask(a,"chat.scroll(0)"), draw();
    check(ask(a,"local r=chat.rows() last=r[20] return #r==20 and last.text=='line 49' and last.part==1 and last.x==4 and last.h==9 and last.y==311 and last.scale==1 and r[1].text=='line 30' and r[1].y==140")=="true","보이는 줄과 자리");
    check(ask(a,"local r=last return r:at(r.x)==1 and r:at(0)==1 and r:at(1e5)==#r.text+1 and r:x_of(1)==r.x and r:x_of(#r.text+1)==r.x+r.w and r:at(r:x_of(4))==4 and r:at(r:x_of(4)-0.5)==3")=="true","글자의 자리");
    check(ask(a,"chat.scroll(0.5) local r=chat.rows() return #r==21 and r[21].y==315.5 and chat.at(5,319)==r[21].line and chat.at(5,313)==r[20].line and chat.at(5,321)==nil")=="true","반 줄 내려간 자리와 눌리는 곳");
    hud.addChat(Component::literal("new")), w.line(0);
    check(place()=="1.5/31","위를 보고 있으면 새 말이 와도 그대로");
    hud.scrollChat(1);
    check(place()=="2.0/31","휠을 굴리면 줄에 맞는다");
    hud.addChat(Component::literal("한글 "+std::string(120,'x'))), ask(a,"chat.scroll(0)"), w.line(0);
    check(ask(a,"local r=chat.rows() local b=r[#r] local c=r[#r-b.part+1] return b.part>1 and b.line==c.line and c.part==1 and c:at(c:x_of(4))==4 and c:x_of(4)>c.x and c:x_of(5)==c:x_of(4) and c:x_of(7)>c:x_of(4)")=="true","여러 줄로 나뉜 말과 한글");
    hud.addChat(Component::literal("far")), w.line(0);
    ask(a,"chat.scroll(0) far=chat.rows()[#chat.rows()].line");
    for (int i=0;i<99;i++) hud.addChat(Component::literal(std::string(120,'w')));
    w.line(0);
    check(ask(a,"return far:get()~=nil and chat.scroll(far)==nil")=="true","남아 있지만 보일 수 없는 줄");
    ask(a,"chat.scroll(0)");
    ask(a,"old=chat.rows()[1]"), hud.clearChat();
    check(ask(a,"return old:at(5)==nil and old:x_of(1)==nil and #chat.rows()==0 and chat.scroll(mark)==nil")=="true","지운 줄");
    check(ask(a,"return not pcall(chat.scroll,-1) and not pcall(chat.scroll,'x')")=="true","잘못된 자리");
    w.host.open(nullptr);
}

static void titleScreens(Desktop& d, lua::Script& a, addons::Link& link) {  // 이슈 41. 세계 밖에서
    using C = addons::Controls;
    auto& w = d.w;
    link.event(addons::Leave);
    ask(a,R"lua(
        client.on("screen",function(info,s)
            seen=(seen or "")..info.name
            s:button{x=4,y=4,w=90,h=20,text="Log",on=function()
                page=screen.open{title="Log",layout=function(p) p:button{x=10,y=30,text="Next",on=function() page=screen.open{title="Two",background=false} end} end}
            end}
            s:button{x=4,y=338,w=90,h=20,text="Low",on=function() low=true end}
            s:button{x=300,y=4,w=90,h=20,text="Far",on=function() low=true end}
            local quit=s:find("menu.quit")
            can=tostring(pcall(quit.set,quit,{visible=false}))..tostring(quit:press())
            return false
        end)
        client.on("screen_closed",function(info) shut=info.name end)
        client.on("screen_key",function(name,down,info) keyed=info.name..name return false end)
    )lua");
    check(!a.owner.joined && C::screen && C::input && !C::slot && !C::attack,"세계 밖에서는 화면의 사건만 이어진다");
    std::shared_ptr<Screen> layer;
    LobbyHooks hooks;
    hooks.network = false, hooks.splash = "", hooks.servers = std::make_shared<ServerList>();
    const auto title = [&] { w.host.open(titleScreen(w.host,hooks)); return C::screen(w.host,*d.now,d.now->panel(),layer); };
    check(title() && ask(a,"return seen..can")=="titlefalsefalse","타이틀에 붙인다. 막거나 게임의 단추를 바꾸지 못한다: "+ask(a,"return seen..can"));
    check(ask(a,"return screen.open{}")=="nil" && ask(a,"return player.name()")=="nil","저절로는 열지 못한다");
    check(!layer->pressed({20,345,1}) && !layer->pressed({310,12,1}) && ask(a,"return low")=="nil","판 번호가 있는 아래와 가운데는 비워 둔다");
    C::input(w.host,*d.now,d.now->panel(),{addons::ScreenInput::Key,4});
    check(ask(a,"return keyed")=="titlea","타이틀의 키");
    layer->pressed({20,12,1}), layer->released({20,12,1});
    layer->closed();
    check(d.now && lua::mine(&a,d.now.get()) && ask(a,"return shut")=="title","단추로 제 화면을 연다");
    d.draw(), d.click(20,40);
    check(d.now && lua::mine(&a,d.now.get()) && d.now->screenTitle()==nullptr,"그 화면에서 다음 화면으로");
    d.draw(), d.now->tick(), d.now->tick();
    if (d.now) d.now->key({41,27});
    check(!d.now && !a.page,"Esc 로 닫는다");
    w.host.open(multiplayerScreen(w.host,hooks));
    ask(a,"seen=''");
    check(!d.now->panel().name,"서버 목록은 애드온에 보이지 않는다");
    w.host.open(directJoinScreen(w.host,hooks));
    check(!d.now->panel().name,"직접 연결도");
    w.host.open(nullptr);
    link.event(addons::Join);
}

static void serverOrder(Desktop& d, lua::Script& a, lua::Script& b) {  // 이슈 44
    using C = addons::Controls;
    auto& w = d.w;
    check(ask(a,"screen.server_sort('name') return not pcall(screen.server_sort,'x') and not pcall(screen.server_recent,21)")=="true" && C::serverSort==C::Name,"차례를 정한다");
    ask(b,"screen.server_sort('ping') screen.server_recent(2)"), ask(a,"screen.server_recent(1)");
    check(C::serverSort==C::Ping && C::serverRecent==2,"마지막에 부른 것이 이기고, 최근은 큰 쪽");
    ask(b,"screen.server_sort('saved') screen.server_recent(0)");
    check(C::serverSort==C::Name && C::serverRecent==1,"거두면 남은 것");
    ask(a,"screen.server_sort('saved') screen.server_recent(0)");

    const fs::path at = kRoot/"order";
    fs::create_directories(at);
    fs::remove(at/"recent.txt");
    LobbyHooks hooks;
    std::string went;
    hooks.network = false, hooks.serversFile = at/"servers.dat", hooks.servers = std::make_shared<ServerList>(), hooks.recent = std::make_shared<RecentServers>();
    hooks.join = [&](ServerData s) { went += s.ip+" "; };
    hooks.recent->file = at/"recent.txt";
    auto& list = *hooks.servers;
    list.load(hooks.serversFile), list.visible.clear(), list.hidden.clear();
    const auto add = [&](const char* name, const char* ip, int online, int ping) { auto& s = list.add(ServerData(name,ip)); s.online = online, s.ping = ping, s.state = ping ? ServerData::State::Successful : ServerData::State::Unreachable; };
    add("beta","b.net",5,80), add("Alpha","a.net",50,0), add("gamma","c.net",20,30);
    list.add(ServerData("Minecraft Server","d.net"),true);
    const auto order = [&] {  // 줄마다 들어가기 단추를 누른다
        went.clear();
        w.host.open(multiplayerScreen(w.host,hooks)), d.draw();
        for (int i=0;i<5;i++) d.click(193,33+4+36*i+18);
        return went;
    };
    check(order()=="b.net a.net c.net ","저장된 차례: "+went);
    C::serverSort = C::Name;
    check(order()=="a.net b.net c.net ","이름: "+went);
    C::serverSort = C::Players;
    check(order()=="c.net b.net a.net ","사람 수. 닿지 않는 것은 맨 뒤: "+went);
    C::serverSort = C::Ping;
    check(order()=="c.net b.net a.net ","핑. 닿지 않는 것은 맨 뒤: "+went);
    for (const char* ip : {"c.net","d.net","b.net","d.net"}) hooks.recent->joined(ip);
    check(slurp(at/"recent.txt")=="d.net\nb.net\nc.net\n" && !fs::exists(at/"recent.txt_old"),"들어간 차례를 적는다");
    C::serverSort = C::Recent;
    check(order()=="b.net c.net a.net ","최근: "+went);
    C::serverSort = C::Saved, C::serverRecent = 2;
    check(order()=="d.net b.net a.net c.net ","최근 둘을 맨 위에. 직접 연결한 것도: "+went);
    const auto before = slurp(hooks.serversFile);
    d.click(170+4,33+4+36+8);  // 화살표가 있던 자리
    d.now->key({81,0,{1}});
    check(list.visible[0].ip=="b.net" && list.visible[1].ip=="a.net" && slurp(hooks.serversFile)==before,"정렬한 목록에서는 차례를 옮기지 않는다");
    went.clear(), d.click(300,33+4+36*2+18), d.click(200,360-52+24+8);  // a.net 을 고르고 편집
    check(dynamic_cast<WidgetScreen*>(d.now.get()) && [&]{ for (auto* one : d.now->widgets()) if (auto* box = dynamic_cast<EditBox*>(one); box && box->value()=="a.net") return true; return false; }(),"고른 서버를 고친다");
    w.host.open(multiplayerScreen(w.host,hooks)), d.click(300,33+4+18), d.click(400,360-52+8);  // 직접 연결했던 것을 고르고 추가
    check([&]{ for (auto* one : d.now->widgets()) if (auto* box = dynamic_cast<EditBox*>(one); box && box->value()=="d.net") return true; return false; }(),"목록에 없는 최근 서버를 더한다");
    hooks.recent->forget("d.net");
    check(slurp(at/"recent.txt")=="b.net\nc.net\n","지운 서버는 최근에서도 뺀다");
    hooks.network = true;  // 그사이 다른 세션이 서버에 들어가 최근의 수가 달라진다
    C::serverSort = C::Ping, C::serverRecent = 3;
    list.visible.clear(), put(at/"recent.txt","x.invalid\ny.invalid\n");
    std::int64_t clock = 1000;
    w.host.millis = [&] { return clock; };
    add("gone","127.0.0.1:1",0,5);
    w.host.open(multiplayerScreen(w.host,hooks)), d.draw();
    put(at/"recent.txt","127.0.0.1:1\n"), clock += 9000;
    for (int i=0;i<3;i++) d.now->tick(), d.draw();
    d.now->layout(600,340), d.draw(), d.now->layout(640,360), d.draw();
    went.clear();
    for (int i=0;i<5;i++) d.click(193,33+4+36*i+18);
    check(went.find("127.0.0.1:1")!=std::string::npos && went.find("invalid")==std::string::npos,"줄이 줄면 사라진 서버로는 들어가지 못한다: "+went);
    w.host.open(nullptr), w.host.millis = {};
    C::serverSort = C::Saved, C::serverRecent = 0;
    RecentServers many;
    many.file = at/"many.txt";
    fs::remove(many.file);
    for (int i=0;i<60;i++) many.joined("s"+std::to_string(i));
    many.joined("bad\nline"), many.joined("");
    RecentServers again;
    again.file = many.file, again.load();
    check(again.ips.size()==50 && again.ips[0]=="s59" && again.place("s10")==49 && again.place("s9")==50,"쉰 곳까지");
    w.host.open(nullptr);
}

static void shots(lua::Script& s, addons::Link& link) {
    using C = addons::Controls;
    ask(s,R"lua(
        client.on("screenshot",function(shot)
            old=shot
            local p=shot:picture(2)
            valid=p:get(0,0)==0xffff0000 and p:get(0,1)==0xff0000ff and not pcall(shot.picture,shot,513)
            return false
        end)
        client.on("screenshot",function(shot) expired=not old:copy() and not old:picture(1) and shot:picture(1)~=nil end)
        client.on("screenshot_saved",function(path) saved=path end)
    )lua");
    const Image image{2,2,{0,0,255,0,0,0,0,1,255,0,0,0,0,0,0,2}};
    check(C::screenshot && !C::screenshot(image) && ask(s,"return valid and expired and not old:copy() and saved==nil")=="true","스크린샷의 위아래와 불투명도, 수명, 한 번의 거절");
    if (C::screenshotSaved) C::screenshotSaved("/screenshots/test.png");
    check(ask(s,"return saved")=="/screenshots/test.png","스크린샷 저장 경로");
    ask(s,R"lua(
        client.on("screenshot",function(shot)
            made={}
            started={shot:bytes({kind="png"},function(data) made.png=data end),shot:bytes({quality=90,width=20},function(data) made.jpg=data end),shot:bytes({},function() end)}
            wrong=not pcall(shot.bytes,shot,{kind="gif"},print) and not pcall(shot.bytes,shot,{quality=0},print) and not pcall(shot.bytes,shot,{})
        end)
    )lua");
    Image large{40,20,std::vector<std::uint8_t>(40*20*4)};  // 아랫줄이 먼저다: 아래 반은 파랑, 위 반은 빨강
    for (std::size_t i=0;i<large.rgba.size();i+=4) large.rgba[i+(i<large.rgba.size()/2?2:0)]=255;
    C::screenshot(large);
    check(ask(s,"return tostring(started[1])..tostring(started[2])..tostring(started[3])..tostring(wrong)..tostring(made.png)")=="truetruefalsetruenil","뒤에서 만든다. 한 번에 둘까지");
    for (int i=0;i<200 && ask(s,"return made.png~=nil and made.jpg~=nil")!="true";i++) std::this_thread::sleep_for(std::chrono::milliseconds(10)), link.tick();
    const std::string png=ask(s,"return made.png or ''"), jpg=ask(s,"return made.jpg or ''");
    const auto back=Image::decode(png.data(),png.size());
    const auto small=decodePicture(Bytes(jpg.begin(),jpg.end()),4096,4096);
    check(back && back->width==40 && back->height==20 && back->rgba[0]==255 && back->rgba[2]==0 && back->rgba[3]==255 && back->rgba[(19*40)*4+2]==255,"PNG: 크기와 위아래와 색");
    check(small && small->width==20 && small->height==10 && small->rgba[0]>200 && small->rgba[2]<60 && small->rgba[(9*20)*4+2]>200 && jpg.compare(0,3,"\xff\xd8\xff")==0,"JPEG: 줄인 크기와 위아래와 색");
    check(ask(s,"return not old:bytes({},print)")=="true","사건이 끝난 뒤에는 만들지 않는다");
}

static void wholeItems(Bench& w, lua::Script& s, addons::Link& link) {
    auto& sword = w.play.inventory.item(0);
    sword = newItemStack("minecraft:diamond_sword");
    sword.components["minecraft:custom_name"] = parseSnbt(R"({text:"A, ] sword",color:"red"})");
    sword.components["minecraft:enchantments"] = parseSnbt(R"({"minecraft:sharpness":3})");
    sword.components.erase("minecraft:max_stack_size");
    check(ask(s,R"lua(
        local text=item.save(player.item(1))
        loaded=item.load(text)
        return item.save(loaded)==text and text:find("!minecraft:max_stack_size",1,true)~=nil
            and text:find("red",1,true)~=nil and item.component(loaded,"custom_name")=="A, ] sword"
            and item.component(loaded,"enchantments")["minecraft:sharpness"]==3 and not item.component(loaded,"max_stack_size")
            and item.save(item.load("minecraft:stone 3"))=="minecraft:stone 3" and item.save(nil)==nil and item.save({id="stone",count=0})==nil
    )lua")=="true","마법과 빛깔, 지운 성분과 개수의 왕복");
    check(ask(s,R"lua(
        for _,bad in ipairs{"","unknown:item 1","stone 0","stone -1","stone 2x","stone*3","stone[unknown=1]",
            "stone[damage=]","stone[damage=2,damage=3]","stone[custom_name={","stone[custom_data="..("["):rep(1000)} do
            if item.load(bad) then return false end
        end
        return not pcall(player.set_slot,37,nil) and not pcall(player.set_slot,"mainhand",nil)
    )lua")=="true","잘못된 스택과 칸");
    auto send = w.host.send;
    std::vector<int> slots;
    w.host.send = [&](int packet,const Writer& body) {
        if (packet==packets::play_out::SET_CREATIVE_MODE_SLOT) slots.push_back(Reader(body.data).u16());
    };
    w.game.gameMode=0;
    check(ask(s,"return player.set_slot(1,nil)")=="false" && slots.empty() && !sword.empty(),"서바이벌에서는 바꾸지 않는다");
    w.game.gameMode=1;
    check(ask(s,R"lua(
        loaded=item.load('diamond_sword[custom_name={text:"A, ] sword",color:"red"},!max_stack_size]')  -- 마법은 서버의 목록이 있어야 보낸다 (dev/tools/live/items_live.py)
        return player.set_slot("offhand",loaded) and item.save(player.item("offhand"))==item.save(loaded)
            and player.set_slot("head",nil) and not player.item("head") and player.set_slot(10,"stone") and player.set_slot(1,nil)
    )lua")=="true" && slots==std::vector<int>{45,5,9,36},"크리에이티브의 칸과 패킷");
    check(ask(s,"for i=5,40 do assert(player.set_slot(1,nil)) end return player.set_slot(1,nil)")=="false" && slots.size()==40,"한 틱에 마흔 번");
    link.tick();
    check(ask(s,"return player.set_slot('offhand',nil)")=="true","다음 틱에는 다시 된다");
    w.host.send=std::move(send);
}

static void textSettings(Bench& w,lua::Script& s) {
    const auto path = w.place.home/"options.txt", hidden = w.place.home/"addons-data/kit.secrets.json";
    const auto file = path.u8string();
    check(ask(s,"return setting('words')=='ok' and setting('key')==''")=="true","문자열의 처음 값");
    w.options.extraText["kit.words"]="한글:!";
    w.options.extraText["kit.key"]="test-private";
    check(w.options.save(file) && slurp(file).find("test-private")==std::string::npos && slurp(file).find("equilient.kit.key")==std::string::npos &&
          slurp(hidden).find("test-private")!=std::string::npos,"비밀은 설정 파일과 따로 둔다");
    check(w.options.load(file) && ask(s,R"lua(
        return setting("words")=="한글:!" and setting("key")=="test-private"
            and not pcall(file.read,"/addons-data/kit.secrets.json")
    )lua")=="true","문자열을 다시 읽고 다른 애드온의 비밀은 닫는다");
    put(path,"equilient.kit.words:\"12345\"\nequilient.kit.key:\"wrong\"\n");
    put(hidden,"{broken");
    check(w.options.load(file) && ask(s,"return setting('words')=='ok' and setting('key')==''")=="true","너무 긴 글과 깨진 비밀");
    check(w.options.save(file) && slurp(hidden)=="{broken","읽지 못한 비밀은 새로 적은 것이 없으면 덮지 않는다");
    w.options.extraText["kit.key"]="again";
    check(w.options.save(file) && slurp(hidden).find("again")!=std::string::npos,"새로 적으면 저장한다");
    put(path,"equilient.kit.words:\"x\\ny\"\n");
    put(hidden,R"({"kit.key":42})");
    check(w.options.load(file) && ask(s,"return setting('words')=='ok' and setting('key')==''")=="true" &&
          !Options::validText("\xff",2) && Options::validText("🌲",1),"제어 문자와 잘못된 형식, 보충 문자");
}

static void roundFour() {
    using C=addons::Controls;
    Bytes plain;
    {
        Bench w(true);
        terrain(w);
        plain=playSample(w);
    }
    Bench w(true);
    terrain(w);
    w.place.home=kRoot/"four";
    Desktop d(w);
    w.feed.hud.guests=addons::chat(w.place);
    addons::Link link(w.bridge());
    link.event(addons::Join);
    auto reset=[&] { for (auto id:{"kit","probe"}) w.view(id).on.start(); };
    interactionEvents(w,w.script("kit"),w.script("probe"),plain);
    reset();
    worldEvents(w,link,w.script("kit"),w.script("probe"));
    reset();
    w.play.inventory.item(0)=newItemStack("minecraft:diamond_sword");
    w.play.inventory.item(0).components["minecraft:damage"]=parseSnbt("5");
    stackEvents(d,link,w.script("kit"),w.script("probe"));
    reset();
    nativeItems(d,w.script("kit"));
    reset();
    richText(d,w.script("kit"),w.script("probe"));
    faces(d,w.script("kit"));
    videos(d,link,w.script("kit"));
    auto& a=w.script("kit");
    ask(a,"for _,k in ipairs({'item','tooltip','attack','use','break','block_entities','entities'}) do client.on(k,function() end) end");
    for (int i=a.errors;i<lua::kErrors;i++) ask(a,"error('off')");
    check(a.off && !C::item && !C::tooltip && !C::attack && !C::use && !C::broken && !C::watchHands && C::entity && C::title,"끄면 다른 애드온의 연결만 남음");
    addons::reload();
    check(!C::title && !C::item && !C::tooltip && !C::entity,"다시 읽으면 이전 사건 해제");
    const auto path=kRoot/"home/addons/kit/main.lua";
    const auto original=slurp(path);
    put(path,R"lua(
        client.on("chunks",function(l) loaded=#l end)
        client.on("draw_item",function() painted=(painted or 0)+1 end)
    )lua");
    w.feed.hud.guests=addons::chat(w.place);
    link.tick();
    if (C::item) for (int i=0;i<2;i++) C::item(w.g,newItemStack("minecraft:apple"),0,0,"slot");
    check(ask(w.script("kit"),"return loaded==64 and painted==1")=="true","다시 읽은 스크립트는 청크와 그림을 처음부터 받음");
    put(path,original);
    link.event(addons::Leave);
    check(!C::chunk && !C::block,"떠나면 미니맵 연결 해제");
    addons::reload();
}

namespace {
std::atomic<int> webCalls{0}, waiting{0};
WebReply fakeWeb(const WebRequest& req) {
    ++webCalls;
    if (req.url=="https://api.example.com/redirect") return {302,{},{},"https://unlisted.example.com/"};
    if (req.url=="https://api.example.com/relative") return {302,{},{},"/png"};
    if (req.url=="https://api.example.com/other") return {307,{},{},"https://other.example.com/"};
    if (req.url=="https://api.example.com/big") return {200,std::string((4u<<20)+1,'x')};
    if (req.url=="https://api.example.com/png") return {200,dot(),"image/png"};
    if (req.url=="https://api.example.com/late") {
        waiting=1;
        for (int i=0;i<2000 && waiting==1;++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        waiting=3;
    }
    if (req.post) return {201,req.body,"application/json"};
    return {200,"ok","text/plain"};
}
}

static void webFiles(Desktop& d, lua::Script& s, addons::Link& link) {  // 이슈 45: 파일을 토막으로 보내기. 진짜 소켓으로
    auto& w = d.w;
    const auto data = w.place.home/"addons-data/kit";
    std::string movie(300000,'\0');
    for (std::size_t i=0;i<movie.size();i++) movie[i]=char(i*7+i/251);
    put(data/"clip.mp4",movie), put(w.place.home/"videos/long.mp4",movie+"end");
    WSADATA ready;
    WSAStartup(MAKEWORD(2,2),&ready);
    const SOCKET ear=socket(AF_INET,SOCK_STREAM,0);
    sockaddr_in at{};
    at.sin_family=AF_INET, at.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int length=sizeof at;
    check(!bind(ear,reinterpret_cast<sockaddr*>(&at),sizeof at) && !listen(ear,4) && !getsockname(ear,reinterpret_cast<sockaddr*>(&at),&length),"서버");
    static int port;
    port=ntohs(at.sin_port);
    static std::vector<std::pair<std::string,std::string>> got;  // 머리, 본문
    static std::mutex lock;
    got.clear();
    std::thread server([&] {
        for (;;) {
            const SOCKET c=accept(ear,nullptr,nullptr);
            if (c==INVALID_SOCKET) return;
            const DWORD most=5000;
            setsockopt(c,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&most),sizeof most);
            std::string all;
            char buffer[65536];
            std::size_t head=all.npos, want=0;
            while (head==all.npos || all.size()<head+4+want) {
                const int n=recv(c,buffer,sizeof buffer,0);
                if (n<=0) break;
                all.append(buffer,std::size_t(n));
                if (head==all.npos && (head=all.find("\r\n\r\n"))!=all.npos) if (const auto k=all.find("Content-Length: "); k<head) want=std::size_t(std::atoll(all.c_str()+k+16));
            }
            { std::lock_guard<std::mutex> guard(lock); got.emplace_back(all.substr(0,head),head==all.npos ? "" : all.substr(head+4)); }
            const bool moves=all.rfind("PUT /moved",0)==0;
            const std::string answer=moves ? "HTTP/1.1 302 Found: here\r\nLocation: /new\r\nContent-Length: 0\r\nConnection: close\r\n\r\n" : "HTTP/1.1 308 Resume: Incomplete\r\nRange: bytes=0-99\r\nX-Two: a\r\nX-Two: b\r\nX-Empty:\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
            send(c,answer.data(),int(answer.size()),0), shutdown(c,SD_SEND);
            while (recv(c,buffer,sizeof buffer,0)>0) {}
            closesocket(c);
        }
    });
    lua::webTransport=[](const WebRequest& r) { return httpWebAt(r,port); };
    w.options.set("webAllowed.kit.api.example.com","true");
    ask(s,"done={} function keep(name) return function(r,why) done[name]=r or why end end");
    const auto wait=[&](const char* name) { for (int i=0;i<400 && ask(s,std::string("return done.")+name+"~=nil")!="true";i++) std::this_thread::sleep_for(std::chrono::milliseconds(10)), link.tick(); };
    check(ask(s,"return file.size('clip.mp4')==300000 and file.size('/videos/long.mp4')==300003 and file.size('nope.txt')==nil and not pcall(file.size,'/servers.dat')")=="true","파일의 크기");
    ask(s,"web.post('https://api.example.com/up?x=1',{method='PUT',type='video/mp4',headers={['Content-Range']='bytes 100000-199999/300000'},file={path='clip.mp4',from=100000,size=100000}},keep('part'))"), wait("part");
    {
        std::lock_guard<std::mutex> guard(lock);
        const auto& h=got.empty() ? std::string() : got[0].first;
        check(got.size()==1 && h.rfind("PUT /up?x=1 HTTP/1.1",0)==0 && h.find("Content-Range: bytes 100000-199999/300000")!=h.npos && h.find("Content-Type: video/mp4")!=h.npos && h.find("Content-Length: 100000")!=h.npos && got[0].second==movie.substr(100000,100000),"가운데 토막을 그대로 보낸다: "+std::to_string(got.size())+" "+std::to_string(got.empty() ? 0 : got[0].second.size())+" "+std::regex_replace(h,std::regex("\r\n")," | "));
    }
    check(ask(s,"local r=done.part return type(r)=='table' and r.status==308 and r.body=='ok' and r.headers.range=='bytes=0-99' and r.headers['x-two']=='a, b' and r.headers['x-empty']==''")=="true","옮길 주소가 없는 308 과 답의 머리");
    ask(s,"web.post('https://api.example.com/all',{file={path='/videos/long.mp4',from=299999}},keep('rest'))"), wait("rest");
    ask(s,"web.post('https://api.example.com/none',{method='DELETE'},keep('none'))"), wait("none");
    {
        std::lock_guard<std::mutex> guard(lock);
        check(got.size()==3 && got[1].first.rfind("POST /all",0)==0 && got[1].second==movie.substr(299999)+"end" && got[2].first.rfind("DELETE /none",0)==0 && got[2].second.empty(),"끝까지, 그리고 본문 없이 지우기");
    }
    ask(s,"web.post('https://api.example.com/moved',{method='PUT',file={path='clip.mp4',size=70000}},keep('moved'))"), wait("moved");
    {
        std::lock_guard<std::mutex> guard(lock);
        check(got.size()==5 && got[3].second.size()==70000 && got[4].first.rfind("PUT /new",0)==0 && got[4].second==movie.substr(0,70000),"옮겨진 주소에도 같은 것을 같은 방법으로");
    }
    check(ask(s,"for k in pairs(done.moved.headers) do if k:find('http') then return k end end return 'ok'")=="ok","답의 첫 줄은 머리가 아니다");
    w.options.set("webAllowed.kit.api.example.com","false");
    ask(s,"web.post('https://api.example.com/later',{file={path='clip.mp4'}},keep('later'))");
    check(ask(s,"return file.append('clip.mp4.txt','x') and file.size('clip.mp4')==300000 and file.read('clip.mp4')~=nil")=="true","허락을 기다리는 동안 파일을 잡고 있지 않는다");
    fs::remove(data/"clip.mp4");
    w.options.set("webAllowed.kit.api.example.com","true"), link.tick(), link.tick();
    check(ask(s,"return done.later")=="file not available","그사이에 사라진 파일: "+ask(s,"return tostring(done.later)"));
    put(data/"clip.mp4",movie);
    ask(s,R"lua(
        wrong={} local function try(o) web.post('https://api.example.com/x',o,function(r,why) wrong[#wrong+1]=tostring(why) end) end
        try{file={path='nope.mp4'}} try{file={path='/servers.dat'}} try{file={path='clip.mp4',from=300001}} try{file={path='clip.mp4',from=-1}} try{file={}} try{file={path='clip.mp4'},body='x'} try{method='GET',body='x'} try{file='clip.mp4'}
    )lua");
    for (int i=0;i<4;i++) link.tick();
    check(ask(s,"return table.concat(wrong,'|')")=="file not available|file not available|file is shorter|invalid file|invalid file|choose json, body or file|invalid method|invalid file","잘못된 부탁: "+ask(s,"return table.concat(wrong,'|')"));
    check(ask(s,"return file.write('clip.txt','x') and file.remove('clip.mp4')")=="true","다 보낸 파일은 놓아준다");
    closesocket(ear), server.join(), WSACleanup();
    lua::webTransport=httpWeb;
    w.options.set("webAllowed.kit.api.example.com","false");
    s.owner.requests.clear();
}

static void webRequests(Desktop& d, addons::Link& link) {
    auto& w=d.w;
    auto& v=w.view("kit");
    auto& s=w.script("kit");
    auto transport=std::exchange(lua::webTransport,fakeWeb);
    const auto frame=[&]{ link.tick(); };  // 창을 내려도 도는 자리
    const auto answer=[&](bool yes){ for (int y=80;y<340 && d.now;y+=5) d.click(yes?240:400,y); };
    const auto until=[&](auto condition) {
        for (int i=0;i<2000;++i) {
            frame();
            if (condition()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    };
    check(ask(s,R"lua(
        errors=0
        function denied(r,reason) assert(not r and type(reason)=="string") errors=errors+1 end
        for _,url in ipairs{"https://unlisted.example.com","http://api.example.com","https://127.0.0.1",
            "https://api.example.com:80/","https://a@api.example.com","https://localhost","https://no-dot"} do
            web.get(url,denied)
        end
        for _,name in ipairs{"Host","Cookie","user-agent","Connection","Content-Length","Transfer-Encoding","bad\r\nheader"} do
            web.get("https://api.example.com/",{headers={[name]="bad"}},denied)
        end
        web.post("https://api.example.com/",{body=("x"):rep(1048577)},denied)
        return errors
    )lua")=="0","웹 거절도 나중에 알린다");
    for (int i=0;i<4;++i) frame();  // 한 틱에 넷씩
    check(!d.now && webCalls==0 && ask(s,"return errors")=="15","주소와 헤더, 보내는 크기를 먼저 확인한다");
    ask(s,R"lua(
        local loop={}
        loop.body=loop
        web.post("https://api.example.com/",{json=loop},function(r,reason) badJson=not r and type(reason)=="string" end)
    )lua");
    frame();
    check(ask(s,"return badJson")=="true" && !d.now && !webCalls,"JSON으로 바꿀 수 없어도 나중에 알린다");
    ask(s,"web.get('https://refused.example.com/',denied)");
    frame();
    check(d.now && !webCalls,"허락 전에는 보내지 않는다");
    ask(s,"web.get('https://refused.example.com/second',denied)");
    frame();
    answer(false),frame();
    check(!d.now && !webCalls && ask(s,"return errors")=="17","대답을 기다린 두 요청을 함께 거절한다");
    ask(s,"web.get('https://refused.example.com/',function(r,why) again=not r and why end)"),frame();
    check(!d.now && !webCalls && ask(s,"return again")=="host not allowed" && w.options.get("webAllowed.kit.refused.example.com").empty(),"거절한 곳은 게임을 끌 때까지 다시 묻지 않고, 적어 두지는 않는다");
    ask(s,R"lua(
        web.get("https://api.example.com/redirect",denied)
        web.get("https://api.example.com/other",denied)
        web.get("https://api.example.com/big",denied)
        web.post("https://api.example.com/post",{json={n=3},headers={Accept="application/json"}},function(r)
            ok=r.status==201 and r.type=="application/json" and json.decode(r.body).n==3
        end)
        web.get("https://api.example.com/fifth",denied)
    )lua");
    frame();
    check(d.now && !webCalls,"새 호스트는 따로 묻는다");
    answer(true);
    check(until([&]{return ask(s,"return errors==21 and ok")=="true";}) && webCalls==4 && !d.now,"미등록과 미허용 리디렉션, 큰 답, 동시 요청 제한과 JSON");
    ask(s,"web.get('https://api.example.com/relative',function(r) picture=client.picture(r.body) end)");
    check(until([&]{return ask(s,"return picture~=nil")=="true";}) && !d.now && webCalls==6,"허락한 곳 안에서 상대 주소를 따라가 받은 PNG를 그림으로 만든다");
    auto& owner=v.on;
    check(owner.requests.size()==6,"리디렉션도 요청 수에 넣는다");
    owner.requests.resize(60,lua::Clock::now());
    ask(s,"web.get('https://api.example.com/limit',denied)");
    frame();
    check(ask(s,"return errors")=="22" && webCalls==6,"1분에 예순 번까지");
    owner.requests.resize(6);
    ask(s,"web.get('https://api.example.com/late',function() save.set({late=true}) end)");
    check(until([]{return waiting==1;}),"늦은 요청을 시작했다");
    addons::reload();
    check(waiting==1,"다시 읽을 때 웹을 기다리지 않는다");
    owner.start();
    waiting=2;
    check(until([&]{return waiting==3 && std::all_of(owner.workers.begin(),owner.workers.end(),[](const auto& job){return job.expired();});}),"늦은 답은 아무도 받지 않는다");
    frame();
    check(ask(*owner.script,"return save.get().late")=="nil" && !owner.script->errors,"이전 처리기는 불리지 않는다");
    lua::webTransport=transport;
}

static void moreInterfaces() {
    Bench w(true);
    w.place.home=kRoot/"interfaces";
    Desktop d(w);
    w.feed.hud.guests=addons::chat(w.place);
    addons::Link link(w.bridge());
    link.event(addons::Join);
    auto& s=w.script("kit");
    textSettings(w,s);
    chatLines(d,s);
    chatRequests(d,s,w.script("probe"),link);
    chatScrolling(d,s);
    titleScreens(d,s,link);
    serverOrder(d,s,w.script("probe"));
    shots(s,link);
    wholeItems(w,s,link);
    check(ask(s,"screen.server_preview(true) return not pcall(screen.server_preview,1)")=="true" && addons::Controls::serverPreview,"서버 미리 보기 켜기");
    webFiles(d,w.script("kit"),link);
    webRequests(d, link);
    auto& k=w.script("kit");
    ask(k,R"lua(
        picks,opened={},screen.open{title="Keys",background=false,keys=true,layout=function(p) bar=p:slider{x=10,y=10,w=100,text="Speed",options={"0.5x","1x","2x"},value=2,on=function(v) picks[#picks+1]=v end} end}
    )lua");
    w.view("kit").frame(2,true);
    check(d.now && d.now->hearsKeys() && ask(k,"return bar:get().value==2 and not pcall(bar.set,bar,{value=4})")=="true","제 화면에서도 키를 듣고, 막대에 글을 단다");
    const int h=KeyBinds::parse("key.keyboard.h");
    ask(k,"heardKey='' client.on('key',function(id,down) heardKey=heardKey..id..tostring(down)..tostring(key.down(id)) end)");
    w.host.playerDown=[](int) { return true; };
    check(ask(k,"return key.down('key.forward')")=="true","제 화면이 떠 있어도 걷는 키를 읽는다");
    w.host.playerDown={};
    check(!lua::mine(&w.script("probe"),d.now.get()) && lua::mine(&k,d.now.get()),"화면을 연 애드온만 그 키를 듣는다");
    w.view("kit").spare(h,true), w.view("kit").spare(h,false);
    check(ask(k,"return heardKey")=="hottruetruehotfalsefalse","제 화면이 떠 있어도 애드온의 키가 온다: "+ask(k,"return heardKey"));
    d.draw(), d.click(107,20);
    check(ask(k,"return #picks==1 and picks[1]==3 and bar:get().value==3")=="true","막대의 끝 = 마지막 글");
    ask(k,"screen.open{layout=function(p) mixed=p:slider{x=2,y=2,min=0,max=100,value=50,options={'a','b'}} end}"), w.view("kit").frame(2,true);
    check(ask(k,"return mixed:get().value==50")=="true","수로 적은 막대는 options 가 섞여도 수다");
    w.host.open(nullptr);
    w.host.open(menus::pause(w.host));
    check(!d.now->hearsKeys() && ask(k,"return screen.open{}==nil")=="true","누르지 않았으면 일시정지를 덮지 못한다");
    k.gesture=true;
    check(ask(k,"return screen.open{}==nil")=="true","다른 곳을 누른 것으로도 덮지 못한다");
    k.gesture=false;
    w.host.open(nullptr);
    check(ask(k,"hud.show('crosshair',false) hud.show('crosshair',nil) return pcall(hud.show,'crosshair',1)")=="false","HUD 를 되돌린다");
    check(!addons::Controls::serverPreview && !addons::Controls::screenshot && !addons::Controls::screenshotSaved,"다시 읽으면 미리 보기와 스크린샷 연결이 풀린다");
    link.event(addons::Leave);
    addons::reload();
}

static void resourcePacks() {
    const auto at=kRoot/"assets-test";
    const std::string file="assets/example/lang/en_us.json";
    put(at/"a/addon.json",R"({"api":1,"name":"A","id":"lowz"})");
    put(at/"a/resources"/file,"Z");
    put(at/"a/resources/assets/example/shaders/core/x.vsh","code");
    put(at/"z/addon.json",manifest("lowa",R"(,"needs":["lowz"])"));
    put(at/"z/resources"/file,"A");
    put(at/"z/resources/pack.mcmeta",R"({"filter":{"block":[{"namespace":"example","path":"hidden"}]}})");
    put(at/"z/main.lua","return");
    put(at/"priority.eqa",zip({{"addon.json",R"({"api":1,"id":"high","name":"H","resources":"top"})"},
        {"resources/"+file,"H"},{"resources/assets/example/models/item/x.json","{}"},{"resources/assets/example/items/x.json","{}"},
        {"resources/assets/example/sounds.json","{}"},{"resources/assets/example/font/x.json","{}"},{"resources/assets/example/post_effect/x.json","{}"}}));
    for (auto id:{"disabledpack","badmeta","badpriority","badpath","emptytop"}) {
        put(at/id/"addon.json",manifest(id,std::string(id)=="badpriority" ? R"(,"resources":42)" : R"(,"resources":"top")"));
        if (std::string(id)!="emptytop") put(at/id/"resources"/file,"off");
    }
    put(at/"badmeta/resources/pack.mcmeta","{");
    put(at/"badpath/resources/assets/Bad/lang/x.json","{}");
    std::map<std::string,std::string> errors;
    for (auto& p:addons::packages(at,MC_NAME,{})) errors[p->file]=p->problem;
    check(errors.size()==8 && errors["a"].empty() && errors["z"].empty() && errors["priority.eqa"].empty() && !errors["badmeta"].empty()
        && !errors["badpath"].empty() && !errors["emptytop"].empty() && !errors["badpriority"].empty(),"팩만 있는 꾸러미와 런처 오류 표시");
    addons::load(at,{"disabledpack"});
    std::vector<std::shared_ptr<Pack>> stack;
    addons::appendResources(stack,false);
    check(stack.size()==2 && stack[0]->read(file)=="A" && stack[1]->read(file)=="Z" && !stack[0]->has("main.lua")
        && stack[0]->filters("example","hidden") && Resources(stack).read("example:shaders/core/x.vsh")=="code","폴더 팩 순서, 코드 분리와 필터");
    auto pack=[&](std::string name) {
        auto dir=kRoot/"chosen"/name;
        put(dir/file,name);
        stack.push_back(Pack::open(dir));
        return Resources(stack).read("example:lang/en_us.json")==name;
    };
    check(pack("player"),"기본은 고른 팩 아래");
    addons::appendResources(stack,true);
    check(stack.size()==4 && Resources(stack).read("example:lang/en_us.json")=="H" && !fs::exists(at/"priority")
         && Resources(stack).read("example:post_effect/x.json")=="{}" && Resources(stack).read("example:font/x.json")=="{}"
         && Resources(stack).read("example:sounds.json")=="{}" && Resources(stack).read("example:items/x.json")=="{}"
         && Resources(stack).read("example:models/item/x.json")=="{}","압축을 풀지 않고 맨 위에 자원을 올림");
    check(pack("server"),"서버 팩이 맨 위");
    put(at/"a/resources/assets/example/next.txt","new");
    put(at/"priority.eqa",zip({{"addon.json",manifest("high")},{"resources/"+file,"new archive"}}));
    stack.clear();
    addons::appendResources(stack,false),addons::appendResources(stack,true);
    check(Resources(stack).read("example:next.txt")=="new" && Resources(stack).read("example:lang/en_us.json")=="new archive",
          "폴더와 압축 팩 모두 다시 읽음");
}

static void exampleEvents(Bench& w) {
    using C=addons::Controls;
    std::vector<std::shared_ptr<Pack>> packs;
    addons::appendResources(packs,false);
    auto png=Resources(packs).read("minecraft:textures/gui/sprites/hud/crosshair.png");
    bool icon=false;
    if (png) {
        auto im=Image::decode(png->data(),png->size());
        icon=im && im->width==15 && im->height==15 && !im->rgba[4*(7*15+7)+3] && im->rgba[4*(4*15+7)+3];
    }
    check(icon,"조준점 예제의 빈 가운데와 네 점");
    if (!C::tooltip || !C::attack || !C::item) return check(false,"예제 사건 등록");
    auto tip=[&](const ItemStack& item) {
        ItemLines t;
        t.rows.resize(1);
        C::tooltip(w.g,item,t);
        return t.rows.size();
    };
    auto box=newItemStack("minecraft:shulker_box"), bag=newItemStack("minecraft:bundle");
    box.components["minecraft:container"]=parseSnbt(R"([{slot:2,item:{id:"minecraft:apple",count:3}}])");
    bag.components["minecraft:bundle_contents"]=parseSnbt(R"([{id:"minecraft:stone",count:2}])");
    auto sword=w.play.inventory.item(0);
    w.options.keys.shiftDown=true;
    check(tip(newItemStack("minecraft:apple"))==3 && tip(sword)==3 && tip(box)==3 && tip(bag)==3 && !w.script("tooltips").errors,
          "예제 설명의 음식·내구도·상자·꾸러미·ID");
    w.options.keys.shiftDown=false;
    auto n=w.g.elements().size();
    C::item(w.g,sword,10,10,"slot");
    bool high=n==w.g.elements().size();
    sword.components["minecraft:damage"]=parseSnbt("1560");
    C::item(w.g,sword,10,10,"hotbar");
    check(high && n<w.g.elements().size() && !w.script("durability").errors,"내구도가 낮을 때만 표시");
    HitResult hit;
    hit.type=HitResult::Entity,hit.entity=7;
    BlockPhysics physics;
    PlayerPhysics me(physics);
    auto cat=w.game.entities.find(7);
    bool wild=C::attack(hit,sword);
    cat->data[entityField("Entity.DATA_CUSTOM_NAME")]=parseSnbt(R"({text:"Cat"})");
    bool safe=!C::attack(hit,sword);
    me.crouching=true,w.game.playerPhysics=&me;
    bool sneak=C::attack(hit,sword);
    w.game.playerPhysics=nullptr;
    for (auto id:{"villager","painting","item_frame","glow_item_frame","armor_stand"}) {
        w.game.entities.add(315,w.game.registries.id("minecraft:entity_type",id));
        hit.entity=315;
        safe &= !C::attack(hit,sword);
    }
    check(wild && safe && sneak && !w.script("gentle").errors,"이름 있는 고양이와 보호 대상, 웅크리면 허용");
}

static void deathMark(Bench& w, addons::Link& link, ParticleEngine& engine) {
    auto& s=w.script("death_mark");
    auto& me=*w.game.entities.find(1);
    const auto home=me.pos;
    const auto live=[&](float health,const Double3& at) { w.game.health=health, me.pos=at, w.feed.tick(), w.audio.tick(), link.tick(); };
    engine.camera={100,70,100}, w.options.extras["death_mark.volume"]=40;
    live(20,home), w.audio.takeStarts();
    live(0,{100,70,100}), live(0,{100,70,100});
    live(20,{100,70,100}), live(20,home);
    const auto hum=w.audio.takeStarts();
    if (hum.empty()) return check(false,"death_mark 소리");
    check(!s.errors && hum.size()==1 && hum[0].id=="minecraft:block.beacon.ambient" && hum[0].loop && hum[0].maxDistance==48 && hum[0].gain==.4f && hum[0].position==std::array<float,3>{100,71,100},"death_mark 죽은 자리에서 나는 소리");
    engine.tick(), engine.clear();
    for (int i=0;i<10;i++) live(20,{100,70,90});
    engine.tick();
    check(engine.count()==96,"death_mark 다섯 틱마다 고리: "+std::to_string(engine.count()));
    live(20,{100,70,101});
    std::this_thread::sleep_for(std::chrono::milliseconds(1050));
    live(20,home);
    check(!s.errors && !w.audio.playing(hum[0].handle) && w.audio.takeStarts().empty(),"death_mark 돌아가면 사라짐");
}

static void newExamples() {
    addons::load(project/"examples/addons", {"armor","coords","minimap"});
    Bench w;
    terrain(w);
    w.place.home=kRoot/"examples";
    Desktop d(w);
    std::set<std::string> expected{"chat_log","mount_hud","zoom","reconnect","tooltips","durability","gentle","crosshair","sessions","sidebar","friends","vitals","death_mark","blueprint","aim"};
    for (const auto* a:addons::active()) if (expected.erase(a->id))
        for (auto& o:a->settings) if (o.id) w.options.extras[o.id]=o.initial;
    check(expected.empty(),"버전별 예제 읽기");
    if (!expected.empty()) return;
    w.feed.hud.guests=addons::chat(w.place);
    ParticleEngine engine(7);
    auto bridge=w.bridge();
    bridge.particles=[&] { return &engine; };
    addons::Link link(std::move(bridge));
    link.event(addons::Join);
    exampleEvents(w);
    thirdExamples(d,link);
    w.draw(), link.tick();
    check(!w.script("sessions").errors,"세션 예제: 세션을 쓸 수 없는 곳에서도 오류가 없다");
    for (const auto* id : {"probe","zoom"}) check(ask(w.script(id),R"lua(
      share.offer("older",function() return true end)
      client.command("older",{run=function() end})
      particles.scale("cloud",2)
      particles.scale("cloud",nil)
      share.offer("older",nil)
      client.command("older",nil)
      return type(screen.position)=="function" and type(screen.hovered)=="function"
    )lua")=="true","이전 버전에서도 새 함수 사용");
    auto& log=w.script("chat_log");
    auto& zoom=w.script("zoom");
    auto& rider=w.script("mount_hud");
    auto& hud=w.feed.hud;
    const auto key=[](lua::Script& s,const char* id,bool down) {
        s.fire(lua::Script::Key,[&](lua_State* l){return lua_pushstring(l,id),lua_pushboolean(l,down),2;});
    };
    mount(w);
    link.tick();
    w.in.mountHealth=19, w.in.mountMaxHealth=32, w.in.jumpable=true, w.in.jump=.5f;
    hud.draw(w.g,w.in,Hud::Health|Hud::Bars);
    const auto shown=[&](int id) { return hud.custom && hud.custom->entries[id].drawn; };
    check(!rider.errors && shown(HudParts::Mount) && shown(HudParts::Food) && shown(HudParts::Jump) && shown(HudParts::Experience),
          "mount_hud 체력, 음식, 점프와 경험치");
    w.options.extras["mount_hud.style"]=2;
    w.game.entities.find(3)->jumpScale=0, w.in.jump=0;
    link.tick();
    hud.draw(w.g,w.in,Hud::Health|Hud::Bars);
    check(!rider.errors && shown(HudParts::Mount) && !shown(HudParts::Jump) && shown(HudParts::Experience),"mount_hud 하트와 점프 숨김");
    w.game.entities.find(1)->vehicle=Entity::kNobody;
    key(zoom,"zoom",true);
    check(zoom.owner.changes.camera.zoom.to==4 && addons::Controls::wheel && addons::Controls::wheel(1) && zoom.owner.changes.camera.zoom.to==5,"zoom 누르기와 휠");
    key(zoom,"zoom",false);
    check(zoom.owner.changes.camera.zoom.to==1 && !addons::Controls::wheel(1),"zoom 놓기");
    spyglass(w);
    key(zoom,"zoom",true);
    check(!zoom.errors && zoom.owner.changes.camera.zoom.to==1 && !addons::Controls::wheel(1),"zoom 망원경 양보");
    deathMark(w,link,engine);
    const auto dir=w.place.home/"addons-data/chat_log";
    auto day=dir/(ask(log,"return client.date('%Y-%m-%d')")+".tsv");
    std::string lines;
    for (int i=0;i<6000;i++) lines+="11:23:45\tplayer\tTester\tline "+std::to_string(i)+"\n";
    put(day,lines);
    int countFaces=0;
    w.feed.head=[&](GuiGraphics&,const HudInput::Player&,int,int,int,std::uint32_t) { ++countFaces; };
    key(log,"log",true);
    for (int i=0;i<18;i++) link.tick();
    d.draw();
    check(!log.errors && d.now && countFaces>6 && countFaces<16,"chat_log 6천 줄 읽기와 보이는 얼굴만 그리기");
    d.click(180,38);
    if (d.now) for (auto c:std::string("line 5123")) d.now->typed(c);
    countFaces=0;
    d.draw();
    check(d.now && countFaces==1 && !log.errors,"chat_log 검색 결과");
    d.click(570,38);
    check(d.folders==std::vector<fs::path>{fs::absolute(dir)},"chat_log 폴더 버튼");
    hud.addChat(Component::literal("saved on exit"),{},0,Hud::ChatSource::Server);
    link.event(addons::Leave);
    check(!d.now && !log.errors && slurp(day).find("\tsystem\t\tsaved on exit\n")!=std::string::npos,"chat_log 떠날 때 남은 기록 저장");
    w.feed.head={};
    addons::reload();
}

// ---- replay: 접속을 파일로 남기기 (src/recording.h) ----
namespace replays {

namespace config = packets::configuration_in;
namespace in_ = packets::play_in;
using P = RecordingProgress;

struct Line {  // 이 프로그램 안의 작은 서버와 진짜 Connection, Session. 로그인은 이미 됐다
    WSADATA wsa{};
    int started = WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET door = socket(AF_INET, SOCK_STREAM, 0), far_ = INVALID_SOCKET;
    std::unique_ptr<Connection> net;
    std::unique_ptr<Session> session;
    int seen = 0;
    Line(Bench& w) {
        sockaddr_in at{};
        at.sin_family = AF_INET, at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int n = sizeof at;
        if (started || bind(door, reinterpret_cast<sockaddr*>(&at), n) || listen(door, 1) || getsockname(door, reinterpret_cast<sockaddr*>(&at), &n)) throw std::runtime_error("loopback");
        net = std::make_unique<Connection>("127.0.0.1", ntohs(at.sin_port));
        far_ = accept(door, nullptr, nullptr);
        session = std::make_unique<Session>(*net, "planted-host.example", ntohs(at.sin_port), Account{"Tester", w.game.myUuid, "planted-account"});
        session->onPacket = [this, &w](State state, const Packet& p) {  // Play::packet 의 첫 줄
            seen++;
            if (state == State::Login) w.game.handle(state, p);
            if (w.host.recording) w.host.recording->packet(state, p);
        };
        say(packets::login_in::LOGIN_FINISHED, Writer().uuid(w.game.myUuid).utf("Tester").varint(0).u8(0).data);
    }
    ~Line() { closesocket(far_), session.reset(), net.reset(), closesocket(door), WSACleanup(); }
    void frame(int id, const Bytes& body) {
        const Bytes inner = Writer().varint(id).raw(body.data(), body.size()).data, all = Writer().varint(int(inner.size())).raw(inner.data(), inner.size()).data;
        for (std::size_t at = 0; at < all.size();) {
            const int n = ::send(far_, reinterpret_cast<const char*>(all.data() + at), int(all.size() - at), 0);
            if (n <= 0) throw std::runtime_error("loopback");
            at += std::size_t(n);
        }
    }
    void say(int id, const Bytes& body, int packets = 1) {
        frame(id, body);
        for (const int want = seen + packets; seen < want;) if (!session->poll(5000)) throw std::runtime_error("loopback: 오지 않음");
    }
};

static Bytes text(const std::string& s) { return Bytes(s.begin(), s.end()); }
static Bytes noise(std::size_t n, std::uint32_t seed) {
    Bytes out(n);
    for (auto& b : out) seed = seed * 1664525 + 1013904223, b = std::uint8_t(seed >> 24) & 15;  // 조금은 눌리게
    return out;
}
static bool settled(const std::shared_ptr<P>& p, int ms = 10000) {
    for (; ms > 0 && p->stage < P::Saved; ms -= 5) Sleep(5);
    return p->stage >= P::Saved;
}
static bool emptied(const fs::path& folder, const char* kind) {  // 적는 스레드가 지울 때까지
    for (int i = 0; i < 1000; i++, Sleep(5)) {
        int left = 0;
        std::error_code none;
        for (const auto& e : fs::directory_iterator(folder, none)) left += e.path().extension() == kind;
        if (!left) return true;
    }
    return false;
}
struct Read { std::vector<Captured> all; std::string raw; };  // raw: 푼 것
static Read everything(const fs::path& file) {
    RecordingFile in(file);
    Read out;
    for (std::size_t i = 0; i < in.chunks.size(); i++) for (Captured& c : in.read(i)) out.raw.append(c.packet.body.begin(), c.packet.body.end()), out.all.push_back(std::move(c));
    return out;
}

static void session(Bench& w, lua::Script& s) {  // 진짜 길로 한 판: 소켓 -> Connection -> Session -> 녹화 -> 파일 -> 되읽기
    struct Sent { State state; int id; Bytes body; bool kept = true; };
    const std::string hash = "0123456789ABCDEF0123456789abcdef01234567", lower = "0123456789abcdef0123456789abcdef01234567";
    Uuid pack{};
    pack[0] = 9;
    const auto push = [&](const char* url, const std::string& sum) { return Writer().uuid(pack).utf(url).utf(sum).boolean(true).boolean(true).u8(Nbt::String).u16(14).raw("planted-prompt", 14).data; };
    const auto payload = [](const char* channel, const std::string& data) { return Writer().utf(channel).raw(data.data(), data.size()).data; };
    const Bytes brand = Writer().utf("minecraft:brand").utf("Paper").data, hidden = text("planted-opaque");
    Writer away;
    away.utf("planted-transfer.example").varint(25565);
    if constexpr (MC >= 260400) away.varint(1).utf("planted-key").utf("planted-value");
    const Bytes cookie = Writer().utf("a:b").varint(14).raw("planted-cookie", 14).data, ask1 = Writer().utf("a:planted-ask").data;
    using S = State;
    const std::vector<Sent> before{
        {S::Configuration, config::CUSTOM_PAYLOAD, brand}, {S::Configuration, config::CUSTOM_PAYLOAD, payload("some:plugin", "planted-channel"), false},
        {S::Configuration, config::STORE_COOKIE, cookie, false}, {S::Configuration, config::COOKIE_REQUEST, ask1, false}, {S::Configuration, config::TRANSFER, away.data, false},
        {S::Configuration, config::RESOURCE_PACK_PUSH, push("https://planted-url.example/p.zip?token=planted-token", hash)},
        {S::Configuration, config::CUSTOM_REPORT_DETAILS, Writer().varint(1).utf("planted-detail").utf("planted-more").data, false}, {S::Configuration, config::SERVER_LINKS, hidden, false},
        {S::Configuration, config::SHOW_DIALOG, hidden, false}, {S::Configuration, config::CODE_OF_CONDUCT, Writer().utf("planted-conduct").data, false}, {S::Configuration, config::PING, Writer().i32(5).data, false},
        {S::Configuration, config::REGISTRY_DATA, noise(200000, 1)}, {S::Configuration, config::UPDATE_TAGS, text("tags")}, {S::Configuration, config::RESET_CHAT, {}},
#if MC >= 260400
        {S::Configuration, config::COMMANDS, text("tree")},
#endif
        {S::Configuration, config::FINISH_CONFIGURATION, {}},
        {S::Play, in_::LOGIN, text("login")}, {S::Play, in_::CUSTOM_PAYLOAD, payload("other:plugin", "planted-channel"), false}, {S::Play, in_::LEVEL_CHUNK_WITH_LIGHT, noise(1500000, 2)},
        {S::Play, in_::SYSTEM_CHAT, text("planted-before"), false}, {S::Play, in_::PLAYER_CHAT, text("planted-before"), false}, {S::Play, in_::SOUND, text("planted-before"), false}, {S::Play, in_::SET_TITLE_TEXT, text("planted-before"), false}};
    const std::vector<Sent> after{
        {S::Play, in_::SYSTEM_CHAT, text("hello after")}, {S::Play, in_::PLAYER_CHAT, text("signed")}, {S::Play, in_::SOUND, text("ding")}, {S::Play, in_::MOVE_ENTITY_POS, text("move")}, {S::Play, in_::STORE_COOKIE, cookie, false}, {S::Play, in_::COOKIE_REQUEST, ask1, false},
        {S::Play, in_::TRANSFER, away.data, false}, {S::Play, in_::COMMAND_SUGGESTIONS, hidden, false}, {S::Play, in_::SERVER_DATA, hidden, false}, {S::Play, in_::SERVER_LINKS, hidden, false}, {S::Play, in_::SHOW_DIALOG, hidden, false},
        {S::Play, in_::CUSTOM_REPORT_DETAILS, Writer().varint(1).utf("planted-detail").utf("x").data, false}, {S::Play, in_::KEEP_ALIVE, Writer().i64(1).data, false}, {S::Play, in_::CUSTOM_PAYLOAD, brand},
        {S::Play, in_::RESOURCE_PACK_PUSH, push("https://planted-url.example/other.zip", "planted-hash")}, {S::Play, in_::START_CONFIGURATION, {}}, {S::Configuration, config::REGISTRY_DATA, text("again")},
        {S::Configuration, config::STORE_COOKIE, cookie, false}, {S::Configuration, config::FINISH_CONFIGURATION, {}}, {S::Play, in_::LOGIN, text("login 2")}};
    std::vector<Sent> want;
    const auto expect = [&](const Sent& one) {
        if (!one.kept) return;
        want.push_back(one);
        const bool config = one.state == S::Configuration;
        if (one.id != (config ? int(config::RESOURCE_PACK_PUSH) : int(in_::RESOURCE_PACK_PUSH))) return;
        want.back().body = Writer().uuid(pack).utf("").utf(config ? lower : std::string()).boolean(true).boolean(false).data;
    };
    const fs::path folder = w.place.home / Recording::kFolder;
    check(ask(s, "local r,why=replay.record('early') return r==nil and why") == "not armed" && !addons::Controls::record && !fs::exists(folder), "replay: 켜지 않으면 아무것도 없다");
    {
        Line line(w);
        for (const Sent& one : before) line.say(one.id, one.body);
        check(!w.host.recording && !fs::exists(folder), "replay: 켜지 않은 접속은 파일을 만들지 않는다");
    }
    check(ask(s, "return not pcall(replay.arm) and not pcall(replay.arm,1) and not pcall(replay.arm,'x') and not pcall(replay.record) and not pcall(replay.info) and not pcall(replay.info,{})") == "true", "replay: 인자 검사");
    ask(s, "replay.arm(true)");
    check(addons::Controls::record, "replay.arm");
    ask(s, "replay.arm(false)");
    check(!addons::Controls::record, "replay.arm(false)");
    ask(s, "replay.arm(true)");

    BlockPhysics table;
    PlayerPhysics body(table);
    body.pose = PlayerPhysics::Crouching, body.crouching = true;
    RecordedBody rested;  // 느린 무기는 다 차는 데 127틱이 넘게 걸린다
    rested.attack = 600, rested.swap = 300, w.play.mirror(rested);
    auto& bag = w.play.inventory;
    ItemStack named = newItemStack("minecraft:diamond_sword");
    named.components["minecraft:damage"] = parseSnbt("5"), named.components["minecraft:custom_name"] = parseSnbt(R"({text:"한글 \"검\"",color:"red"})");
    bag.item(0) = named, bag.item(9) = newItemStack("minecraft:apple", 7);
    Entity& me = *w.game.entities.find(1);
    const auto tick = [&] { w.host.recording->tick(), w.host.recording->body(w.play, body); };
    InteractionEvent swing{InteractionEvent::Swing};
    swing.animation = "planted-swing";
    std::shared_ptr<P> progress;
    int ticks = 0;
    {
        Line line(w);
        w.host.recording = std::make_shared<Recording>(w.game, folder, "Test server");  // Play::receive
        progress = w.host.recording->progress;
        for (const Sent& one : before) line.say(one.id, one.body), expect(one);
        line.frame(in_::BUNDLE_DELIMITER, {}), line.frame(in_::ADD_ENTITY, text("spawn")), line.frame(in_::SET_ENTITY_DATA, text("data")), line.say(in_::BUNDLE_DELIMITER, {}, 2);
        expect({S::Play, in_::ADD_ENTITY, text("spawn")}), expect({S::Play, in_::SET_ENTITY_DATA, text("data")});
        addons::enable({"gcb"});  // 켜기 전에 지나간 도형은 남지 않고, 그때의 모습을 만드는 것은 남는다
        const auto gcb = [&](const std::string& text) { const Bytes line_ = Writer().utf(text).data; return payload("minecraft:gcb", {line_.begin(), line_.end()}); };
        line.say(in_::CUSTOM_PAYLOAD, gcb("PARTICLE:planted-early")), line.say(in_::CUSTOM_PAYLOAD, gcb("PERSPECTIVE:THIRD_PERSON_BACK")), expect({S::Play, in_::CUSTOM_PAYLOAD, gcb("PERSPECTIVE:THIRD_PERSON_BACK")});
        addons::enable({});
        for (int i = 0; i < 3; i++) tick(), ticks++;
        w.host.recording->event(swing);
        check(ask(s, R"lua(
            for _,n in ipairs{"","..",".","../a","a/b","a\\b","/a","c:/x","c:x","con","nul","lpt1","a.","a ","a*","a?","a|b","a\0b","a\nb","\xff","a~1","x.{20D04FE0-3AEA-1069-A2D8-08002B30309D}",("a"):rep(252),("a"):rep(300)} do
              local ok,why=pcall(function() replay.record(n) end)
              if ok or not why:find("record") then return n..tostring(why) end
              if pcall(replay.info,n) then return "info "..n end
            end
            return true
        )lua") == "true" && progress->stage == P::Armed, "replay: 폴더 밖이나 다른 것을 가리키는 이름은 거절하고 녹화는 시작하지 않는다");
        check(ask(s, "rec,why=replay.record('다이아 1.2') return why==nil and rec:state()") == "recording", "replay.record");
        check(ask(s, "local r,n=replay.recording() return n..r:state()") == "다이아 1.2recording", "replay.recording: 도는 녹화를 이어 받는다");
        check(ask(s, "local r,why=replay.record('other') return r==nil and why") == "already recording", "replay.record 는 한 번에 하나");
        me.pos = {1.5, 64.25, -9.75}, me.motion = {0, -.5, 0};
        tick(), ticks++;
        swing.animation = "whack", swing.duration = 6;
        w.host.recording->event(swing);
        w.host.recording->event({InteractionEvent::EditBlock});
        bag.item(3) = std::exchange(bag.item(0), {}), bag.select(3);  // 서버가 다시 알려 주지 않는 것
        tick(), ticks++, tick(), ticks++;
        for (const Sent& one : after) line.say(one.id, one.body), expect(one);
        addons::enable({"gcb"});  // 켜 둔 애드온이 그림을 그리는 채널
        line.say(in_::CUSTOM_PAYLOAD, payload("gcb:bulk_data", "bones")), expect({S::Play, in_::CUSTOM_PAYLOAD, payload("gcb:bulk_data", "bones")});
        line.say(in_::CUSTOM_PAYLOAD, gcb("PARTICLE:later")), expect({S::Play, in_::CUSTOM_PAYLOAD, gcb("PARTICLE:later")});
        addons::enable({});
        line.say(in_::CUSTOM_PAYLOAD, payload("gcb:bulk_data", "planted-off"));
        for (int i = 0; i < 2; i++) w.host.recording->stored(pack, std::string(40, 'c'));  // 해시를 주지 않은 팩이 걸렸다. 다시 읽을 때마다 또 알려 온다
        Entity& boat = w.game.entities.add(70, w.game.registries.id("minecraft:entity_type", "oak_boat"));
        boat.pos = {1, 63, -9}, boat.yRot = 45, w.game.entities.find(1)->vehicle = 70, body.driver = true;
        tick(), ticks++;
        w.game.entities.find(1)->vehicle = Entity::kNobody;
        bool out = false;
        try { line.say(in_::DISCONNECT, Writer().u8(Nbt::String).u16(11).raw("planted-ban", 11).data); } catch (const Disconnected&) { out = true; }
        check(out, "replay: 내보냄");
        Sleep(30);
        check(ask(s, "return rec:time()>0.02 and rec:time()<60 and math.type(rec:size())=='integer' and not pcall(rec.time) and not pcall(rec.stop,{}) and getmetatable(rec)==false") == "true", "rec:time, rec:size");
        w.host.recording.reset();  // 접속이 끝났다. rec:stop 은 부르지 않았다
    }
    check(settled(progress) && ask(s, "return rec:state()..tostring(rec:stop())") == "savedfalse" && ask(s, "return rec:time()>0.02 and rec:size()>4096") == "true", "replay: 서버를 떠나면 저절로 마친다: " + ask(s, "return rec:state()"));
    check(ask(s, "local r,why=replay.record('late') return r==nil and why") == "not armed", "replay: 끝난 뒤에는 켤 것이 없다");

    const fs::path file = folder / fs::u8path("다이아 1.2.eqr");
    RecordingFile in(file);
    const Read read = everything(file);
    const std::string packed = slurp(file);
    check(in.head.index > 0 && in.chunks.size() >= 3 && in.head.startTick == 3 && in.head.ticks == ticks && in.head.server == "Test server" && in.head.game == MC_NAME && in.head.packs.size() == 2, "replay: 머리와 차례표");
    const bool aligned = std::any_of(in.chunks.begin(), in.chunks.end(), [&](const RecordingChunk& c) { return c.tick == 3 && c.ms >= in.head.startMs && c.at > RecordingHead::kSize; });
    check(aligned, "replay: 켠 때에서 덩어리가 끊긴다");
    std::size_t at = 0, marks = 0, bodies = 0, acts = 0, me_ = 0, starts = 0;
    bool same = true, order = true;
    int keyed = 0;
    std::array<ItemStack, 43> got;
    int items = 0;
    Bytes last;
    for (const Captured& c : read.all) {
        const Bytes& b = c.packet.body;
        if (c.state == S::Tick) order &= c.packet.id == int(++marks) && b.size() == 5 && b[4] == 1;
        else if (c.state == S::Own) {
            Reader r(b);
            if (c.packet.id == Own::Me) me_++, order &= &c == &read.all.front() && r.uuid() == w.game.myUuid && r.utf() == "Tester";
            else if (order &= marks >= 3; c.packet.id == Own::Body) bodies++, last = b;
            else if (c.packet.id == Own::Start) starts++, order &= marks == 3 && bodies == 1 && items == 43;  // 켠 바로 그때의 몸과 가방 전부가 앞에 있다
            else if (c.packet.id == Own::Pack) keyed += r.uuid() == pack && r.utf() == std::string(40, 'c') ? 1 : 10;
            else if (c.packet.id == Own::Act) acts++, order &= r.varint() == InteractionEvent::Swing && (r.take(12), r.varint(), r.varint(), r.varint(), r.varint(), r.utf()) == "whack";
            else if (c.packet.id == Own::Item) {
                const int slot = r.u8();
                const std::string snbt{b.begin() + 1, b.end()};
                items++, got.at(std::size_t(slot)) = snbt == "{}" ? ItemStack() : itemFromNbt(parseSnbt(snbt));
            } else order = false;
        } else if (same &= at < want.size() && c.state == want[at].state && c.packet.id == want[at].id && b == want[at].body; at++, !same) break;
    }
    check(same && at == want.size(), "replay: 되읽은 패킷이 차례와 내용까지 같다: " + std::to_string(at) + "/" + std::to_string(want.size()));
    check(order && int(marks) == ticks && me_ == 1 && acts == 1 && bodies >= 3 && starts == 1 && keyed == 1, "replay: 틱과 내 것 " + std::to_string(marks) + " " + std::to_string(me_) + " " + std::to_string(acts) + " " + std::to_string(bodies));
    bool carried = items == 45;
    for (int i = 0; i < 43; i++) carried &= Inventory::same(got[std::size_t(i)], bag.item(i));
    check(carried && got[3].component("minecraft:custom_name"), "replay: 내가 옮긴 가방도 끝까지 같다: " + std::to_string(items));
    Reader r(last);
    const double x = r.f64(), y = r.f64(), z = r.f64();
    r.f32();
    const float fall = r.f32();
    r.take(12);
    const int flags = r.u16(), pose = r.u8(), keys = r.u8(), slot = r.u8();
    r.u8(), r.varint(), r.varint(), r.varint();
    check(r.varint() == 600 && r.varint() == 300, "replay: 때리고 바꾼 뒤의 틱은 줄이지 않는다");
    const bool drives = r.boolean() && r.varint() == 70 && r.f64() == 1 && r.f64() == 63 && r.f64() == -9 && r.f32() == 45;
    check(drives, "replay: 내가 모는 탈것의 자리");
    check(Double3{x, y, z} == w.game.entities.find(1)->pos && fall == -.5f && (flags & 9) == 9 && pose == PlayerPhysics::Crouching && keys == 0 && slot == 3, "replay: 내 몸의 자리와 자세와 고른 칸");
    check(read.raw.find("planted") == std::string::npos && packed.find("planted") == std::string::npos && read.raw.find("hello after") != std::string::npos && read.raw.find("Paper") != std::string::npos,
          "replay: 쿠키, 팩의 주소, 옮겨 갈 서버, 모르는 채널, 대화 상자, 켜기 전의 말, 계정이 푼 내용에도 없다");

    // ---- 알아보기와 지우기 ----
    check(ask(s, "return replay.recording()==nil and replay.playing()==nil and select(2,replay.rename('none','x'))") == "no such recording", "replay: 도는 것도 보는 것도 없다");
    check(ask(s, "return table.concat(replay.list(),',')") == "다이아 1.2" && ask(s, "return replay.info('none')==nil and replay.info('다이아 1')==nil") == "true", "replay.list");
    put(w.place.home / "downloads/09000000-0000-0000-0000-000000000000" / lower, "pack");
    check(ask(s, R"lua(
        local i=replay.info('다이아 1.2')
        return i.length>0.02 and i.length<60 and i.version==select(2,client.version()) and i.protocol and i.playable and i.server=='Test server' and #i.date==19 and i.date:sub(1,2)=='20' and #i.packs==2
          and i.packs[1].hash=='0123456789abcdef0123456789abcdef01234567' and i.packs[1].present and i.packs[2].hash==('c'):rep(40) and not i.packs[2].present
    )lua") == "true", "replay.info");
    std::string other = packed;
    other[RecordingHead::kSize - 1] = 1, other[4] = 9;
    put(folder / "future.eqr", other), put(folder / "short.eqr", packed.substr(0, 100)), put(folder / "text.eqr", "not a recording"), put(folder / "note.json", "{}"), fs::create_directories(folder / "dir.eqr"), put(folder / "game..eqr", packed);
    check(ask(s, "return replay.info('future')==nil and replay.info('short')==nil and replay.info('text')==nil and replay.info('dir')==nil and #replay.list()==4 and pcall(function() for _,n in ipairs(replay.list()) do replay.info(n) end end)") == "true", "replay.info: 녹화가 아닌 것");
    std::string foreign = packed;
    const std::size_t number = 16 + 1 + std::string(MC_NAME).size();  // 프로토콜 번호의 첫 바이트
    foreign[number] = char(foreign[number] ^ 1);  // 778 과 779 가 바뀐다
    put(folder / "foreign.eqr", foreign);
    check(ask(s, "return replay.info('foreign').playable") == (MC >= 260400 ? "true" : "false"), "replay.info: 26.4 와 26.4.1 은 서로 연다");
    foreign[number] = char(foreign[number] ^ 5);
    put(folder / "foreign.eqr", foreign);
    check(ask(s, "local i=replay.info('foreign') return i and not i.playable") == "true", "replay.info: 다른 프로토콜은 열 수 없다고 알린다");
    s.owner.wroteAt = {};
    check(ask(s, "return pcall(file.write,'/replays/x.eqr','x')") == "false" && ask(s, "return pcall(file.append,'/replays/다이아 1.2.eqr','x')") == "false", "녹화는 애드온이 쓰지 못한다");
    check(ask(s, "return file.remove('/replays/future.eqr') and file.remove('/replays/SHORT.EQR') and file.remove('/replays/text.eqr') and file.remove('/replays/foreign.eqr') and file.remove('/replays/dir.eqr') and file.remove('/replays/note.json') and #replay.list()==1") == "true", "file.remove 는 녹화를 지운다");
    put(w.place.home / "archive/match.eqr", packed), put(folder / "old/match.eqr", packed);
    check(ask(s, "return pcall(file.remove,'/archive/match.eqr') or pcall(file.remove,'/replays/old/match.eqr')") == "false" && fs::exists(w.place.home / "archive/match.eqr") && fs::exists(folder / "old/match.eqr"), "file.remove: replays 폴더에 바로 있는 녹화만");
    fs::remove_all(folder / "old"), fs::remove(folder / "game..eqr");

    // 어디가 잘리거나 틀려도 읽는 쪽이 죽지 않고, 온전한 데까지 읽는다
    const std::size_t lastChunk = std::size_t(in.chunks.back().at);
    put(folder / "cut.eqr", packed.substr(0, lastChunk + 40));
    const std::size_t chunks = RecordingFile(folder / "cut.eqr").chunks.size();
    const Read left = everything(folder / "cut.eqr");
    bool prefix = chunks == in.chunks.size() - 1 && !left.all.empty() && left.all.size() < read.all.size();
    for (std::size_t i = 0; prefix && i < left.all.size(); i++) prefix = left.all[i].state == read.all[i].state && left.all[i].packet.id == read.all[i].packet.id && left.all[i].packet.body == read.all[i].packet.body;
    check(prefix, "replay: 잘린 파일은 차례표 없이 온전한 덩어리까지 읽는다");
    std::uint32_t dice = 7;
    const std::string small = packed.substr(0, 4096) + packed.substr(lastChunk);  // 작은 것으로 많이
    for (int i = 0; i < 400; i++) {
        std::string wrong = small;
        for (int k = 0; k < 3; k++) dice = dice * 1664525 + 1013904223, wrong[(i % 2 ? dice >> 8 : (dice >> 8) % 300) % wrong.size()] = char(dice >> 24);
        if (i % 5 == 0) wrong.resize((dice >> 4) % wrong.size());
        put(folder / "wrong.eqr", wrong);
        try { everything(folder / "wrong.eqr"); } catch (const ProtocolError&) {}
    }
    fs::remove(folder / "wrong.eqr"), fs::remove(folder / "cut.eqr");
}

static void limits(Bench& w, lua::Script& s) {
    const fs::path folder = w.place.home / Recording::kFolder;
    BlockPhysics table;
    PlayerPhysics body(table);
    const auto stand = [&](Recording& r) { r.tick(), r.body(w.play, body); };  // 월드에 서 있다
    const auto fresh = [&] { return w.host.recording = std::make_shared<Recording>(w.game, folder, ""), stand(*w.host.recording), w.host.recording->progress; };
    const auto feed = [&](int n, std::size_t size) {  // 가장 오래 걸린 한 번 (ms)
        double worst = 0;
        const Packet p{in_::LEVEL_CHUNK_WITH_LIGHT, noise(size, std::uint32_t(n))};
        for (int i = 0; i < n; i++) {
            const auto since = lua::Clock::now();
            w.host.recording->packet(State::Play, p), w.host.recording->tick();
            worst = std::max(worst, std::chrono::duration<double, std::milli>(lua::Clock::now() - since).count());
        }
        return worst;
    };
    // 켜지 않고 떠나면 남지 않는다. 남의 .part 는 지우지 않는다
    const char* const others[] = {"tournament.eqr.part", "equilient-highlights.eqr.part", "equilient-12-x.part", "equilient-1-2-3.part", "equilient--1.part", "equilient-1-.part"};
    for (const char* other : others) put(folder / other, "someone's");
    put(folder / "equilient-1-1.part", "ours, from a power cut");
    fresh(), feed(3, 1000);
    w.host.recording.reset();
    for (int i = 0; i < 1000 && fs::exists(folder / "equilient-1-1.part"); i++) Sleep(5);
    int left = 0;
    for (const char* other : others) left += fs::remove(folder / other);
    check(!fs::exists(folder / "equilient-1-1.part") && left == int(std::size(others)), "replay: 정전으로 남은 우리 파일만 지운다: " + std::to_string(left));
    check(emptied(folder, ".part") && ask(s, "return #replay.list()") == "1", "replay: 녹화하지 않은 접속은 파일을 남기지 않는다");
    // 이름이 이미 있다
    auto p = fresh();
    check(ask(s, "local r,why=replay.record('다이아 1.2') return r==nil and why") == "name taken" && p->stage == P::Armed, "replay: 있는 이름");
    check(ask(s, "small=replay.record('Small') return small:state()") == "recording" && ask(s, "return small:stop() and not small:stop()") == "true" && settled(p) && ask(s, "return small:state()") == "saved", "rec:stop");
    check(ask(s, "local r,why=replay.record('again') return r==nil and why") == "already recorded", "replay: 멈춘 접속은 다시 켤 수 없다");
    feed(3, 1000);
    const Read small = everything(folder / "Small.eqr");  // 켜자마자 멈췄다
    check(small.all.size() == 46 && small.all.back().state == State::Own && small.all.back().packet.id == Own::Start && RecordingHead::read(folder / "Small.eqr").length() < .5, "replay: 바로 멈춰도 시작 표시가 있고, 멈춘 뒤의 것은 적지 않는다: " + std::to_string(small.all.size()));
    fresh();
    check(ask(s, "local r,why=replay.record('small') return r==nil and why") == "name taken", "replay: 대소문자만 다른 이름도 있는 것이다");
    // 쓰는 동안에는 지우지 못하고 알아볼 수는 있다
    p = fresh();
    check(ask(s, "return replay.record('busy')~=nil") == "true", "replay: 하나 더");
    feed(2, 1100000);
    for (int i = 0; i < 1000 && p->bytes < 10000; i++) Sleep(5);
    s.owner.wroteAt = {};
    check(ask(s, "return not pcall(file.remove,'/replays/busy.eqr') and replay.info('busy').length>=0") == "true", "replay: 적는 중인 것은 지워지지 않는다");
    {
        const auto claim = Recording::reserve(folder / "soon.eqr");
        check(ask(s, "return select(2,replay.rename('다이아 1.2','Soon'))") == "name taken", "replay.rename: 막 시작한 이름도 있는 것이다");
    }
    check(ask(s, "local long=('가'):rep(86) return replay.info(long)==nil and select(2,replay.rename('다이아 1.2',long))~='x' and replay.rename(long,'다이아 1.2') or replay.info('다이아 1.2')~=nil") == "true", "replay: 긴 한글 이름");
    check(ask(s, "local ok,why=replay.rename('busy','x') local no,taken=replay.rename('다이아 1.2','BUSY') return tostring(ok)..why..tostring(no)..taken..tostring(replay.info('busy').recording)") == "falsebeing recordedfalsename takentrue", "replay: 적는 중인 것은 이름도 못 바꾼다");
    w.host.recording->stop(), settled(p);
    check(ask(s, "assert(replay.rename('busy','Busy')) assert(replay.rename('Busy','옮김')) local i=replay.info('옮김') return replay.rename('옮김','busy') and i.size>4096 and not i.recording and replay.info('옮김')==nil and not pcall(replay.rename,'busy','a/b')") == "true", "replay.rename 과 크기");
    check(ask(s, "return file.remove('/replays/busy.eqr')") == "true", "replay: 마친 것은 지운다");

    // 들어오는 중에 켜면 내 몸이 처음 선 틱부터다. 그 앞에 끝나면 아무것도 남지 않는다
    for (const bool lands : {true, false}) {
        w.host.recording = std::make_shared<Recording>(w.game, folder, ""), p = w.host.recording->progress;
        const std::string name = lands ? "joined" : "nowhere";
        check(ask(s, "early=replay.record('" + name + "') return early:state()..early:time()") == "recording0.0", "replay: 들어오는 중에 켠다");
        for (int i = 0; i < 4; i++) w.host.recording->tick(false);
        w.host.recording->packet(State::Play, {in_::SYSTEM_CHAT, text("welcome")});
        Sleep(60);
        check(!fs::exists(folder / (name + ".eqr")) && p->seconds() == 0, "replay: 서기 전에는 흐르지 않는다");
        if (lands) for (int i = 0; i < 3; i++) stand(*w.host.recording);
        w.host.recording->stop(), settled(p);
        if (!lands) { check(ask(s, "return early:state()..early:time()") == "nothing was recorded0.0" && !fs::exists(folder / "nowhere.eqr"), "replay: 서기 전에 끝났다"); continue; }
        const RecordingHead head = RecordingHead::read(folder / "joined.eqr");
        const Read all = everything(folder / "joined.eqr");
        const auto start = std::find_if(all.all.begin(), all.all.end(), [](const Captured& c) { return c.state == State::Own && c.packet.id == Own::Start; });
        const auto worn = std::find_if(all.all.begin(), start, [](const Captured& c) { return c.state == State::Own && c.packet.id == Own::Body; });
        check(ask(s, "return early:state()") == "saved" && head.startTick == 5 && head.startMs >= 60 && head.length() < .06 && start != all.all.end() && worn != start && RecordedBody::read(Reader(worn->packet.body)).position == w.game.entities.find(1)->pos && all.raw.find("welcome") != std::string::npos,
              "replay: 처음 선 틱이 0초다: " + std::to_string(head.startTick) + " " + std::to_string(head.startMs) + " " + std::to_string(head.length()));
        fs::remove(folder / "joined.eqr");
    }
    {  // 백신처럼 새 파일을 바로 열어 보는 것이 있어도 이어서 쓴다
        std::atomic<bool> on{true};
        int blocked = 0;
        std::thread nosy([&] {
            while (on) {
                const HANDLE h = CreateFileW((folder / "watched.eqr").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
                if (h != INVALID_HANDLE_VALUE) blocked++, Sleep(60), CloseHandle(h), Sleep(1);
            }
        });
        int fine = 0;
        for (int i = 0; i < 20; i++) {
            p = fresh(), w.host.recording->begin("watched"), feed(2, 100), w.host.recording->stop(), fine += settled(p) && p->stage == P::Saved;
            for (int k = 0; k < 200 && !DeleteFileW((folder / "watched.eqr").c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND; k++) Sleep(5);
            for (int k = 0; k < 200 && fs::exists(folder / "watched.eqr"); k++) Sleep(5);
        }
        on = false, nosy.join();
        check(fine == 20, "replay: 새 파일을 남이 열어 보아도 끝까지 쓴다: " + std::to_string(fine) + "/20, 막힌 적 " + std::to_string(blocked));
        std::printf("녹화: 남이 연 새 파일 %d\n", blocked);
    }
    // 버린 손잡이는 놓는다
    w.host.recording.reset();
    for (int i = 0; i < 3; i++) p = fresh(), ask(s, "replay.record('drop" + std::to_string(i) + "')"), w.host.recording.reset(), settled(p);
    ask(s, "for i=1,300000 do local t={i} end");
    const auto had = s.recordings.size();
    p = fresh(), ask(s, "last=replay.record('drop3')");
    check(had >= 3 && s.recordings.size() < had && ask(s, "return last:state()") == "recording", "replay: Lua 가 버린 손잡이를 쥐고 있지 않는다: " + std::to_string(had) + " -> " + std::to_string(s.recordings.size()));
    // 다른 탭으로 간 다음에도 그것을 멈춘다
    const auto elsewhere = std::exchange(w.host.recording, std::make_shared<Recording>(w.game, folder, ""));
    check(ask(s, "return last:stop()") == "true" && settled(p) && p->stage == P::Saved && w.host.recording->progress->stage == P::Armed, "rec:stop 은 켠 그 녹화를 멈춘다");
    // 월드 밖에서는 켜지 못한다
    s.owner.joined = false;
    check(ask(s, "local r,why=replay.record('outside') return r==nil and why") == "not in a world", "replay: 월드 밖");
    s.owner.joined = true;
    for (int i = 0; i < 4; i++) fs::remove(folder / ("drop" + std::to_string(i) + ".eqr"));

    static std::atomic<bool> hold{false}, full{false};
    const auto real = std::exchange(Recording::write, nullptr);
    static bool (*through)(void*, const void*, unsigned);
    through = real;
    Recording::write = [](void* file, const void* data, unsigned size) {
        while (hold) Sleep(1);
        if (full) return SetLastError(ERROR_DISK_FULL), false;
        return through(file, data, size);
    };
    const auto most = std::exchange(Recording::waiting, std::size_t(4) << 20);
    // 디스크가 멈췄다: 게임은 기다리지 않고, 밀린 만큼만 쥐고, 거기서 끝낸다
    p = fresh();
    ask(s, "slow=replay.record('slow')");
    for (int i = 0; i < 1000 && !fs::exists(folder / "slow.eqr"); i++) Sleep(5);
    hold = true;
    const double worst = feed(40, 600000);  // 디스크는 아직도 멈춰 있다. 기다렸다면 여기로 오지 못한다
    check(p->stage == P::Slow && ask(s, "return slow:state()") == "the disk is too slow", "replay: 멈춘 디스크를 기다리지 않는다: " + std::to_string(worst) + " ms");
    std::printf("녹화: 멈춘 디스크에서 가장 오래 걸린 패킷 %.2f ms\n", worst);
    hold = false;
    w.host.recording.reset();
    std::size_t kept = 0;
    for (int i = 0; i < 1000 && !kept; i++, Sleep(5)) try { if (RecordingFile(folder / "slow.eqr").head.index) kept = everything(folder / "slow.eqr").all.size(); } catch (const ProtocolError&) {}
    check(kept > 6 && kept < 80, "replay: 그때까지의 것은 읽힌다: " + std::to_string(kept));
    // 디스크가 느린 동안 두 탭이 같은 이름을 고른다
    p = fresh(), hold = true;
    {
        Recording second(w.game, folder, "");
        stand(second);
        const char *first = w.host.recording->begin("Match"), *other = second.begin("mATCH");
        check(!first && other && other == std::string("name taken") && !fs::exists(folder / "Match.eqr"), "replay: 다른 탭이 고른 이름은 파일이 생기기 전에도 있는 것이다");
        check(!second.begin("Other"), "replay: 다른 이름은 된다");
        hold = false, w.host.recording->stop(), second.stop();
        check(settled(p) && settled(second.progress) && fs::exists(folder / "Match.eqr") && fs::exists(folder / "Other.eqr"), "replay: 둘 다 남는다");
    }
    // 디스크가 답하지 않아도 켜는 일은 바로 끝난다
    Recording::patience = 0, p = fresh();
    check(!w.host.recording->begin("patient") && fs::exists(folder), "replay: 디스크의 답을 기다리지 않는다");
    Recording::patience = 30, w.host.recording->stop(), settled(p);
    // 디스크가 찼다
    p = fresh();
    ask(s, "packed=replay.record('packed')"), feed(4, 600000);
    for (int i = 0; i < 1000 && p->bytes < 100000; i++) Sleep(5);
    full = true;
    Sleep(300), feed(4, 600000), settled(p), feed(4, 600000);
    check(ask(s, "return packed:state()") == "no space", "replay: 디스크가 차면 끝낸다");
    const double told = p->seconds();
    full = false;
    w.host.recording.reset(), Sleep(50);
    check(!everything(folder / "packed.eqr").all.empty(), "replay: 차기 전의 것은 읽힌다");
    {
        const RecordingFile in(folder / "packed.eqr");
        check(std::abs(told - (in.chunks.back().lastMs - in.head.startMs) / 1000.) < .001, "replay: 끝난 녹화의 길이는 적은 데까지다: " + std::to_string(told));
    }
    full = true, p = fresh();
    feed(2, 1100000), settled(p);
    check(ask(s, "local r,why=replay.record('never') return r==nil and why") == "no space" && !fs::exists(folder / "never.eqr"), "replay: 켜기 전에 이미 찼다");
    full = false, w.host.recording.reset();
    Recording::write = real, Recording::waiting = most;
    // 너무 크다
    const auto largest = std::exchange(Recording::largest, std::uint64_t(1) << 20);
    p = fresh();
    ask(s, "big=replay.record('big')"), feed(8, 1100000), settled(p);
    check(ask(s, "return big:state()") == "too large" && fs::file_size(folder / "big.eqr") <= 1 << 20, "replay: 크기의 끝");
    Recording::largest = largest, w.host.recording.reset();
    // 폴더가 밖을 가리키면 쓰지 않는다
    const fs::path outside = w.place.home / "outside", linked = w.place.home / "linked";
    fs::create_directories(outside), fs::create_directories(linked);
    if (junction(linked / Recording::kFolder, outside)) {
        Recording away(w.game, linked / Recording::kFolder, "");
        settled(away.progress);
        check(away.begin("x") == std::string("the file could not be written") && fs::is_empty(outside), "replay: 밖을 가리키는 폴더에는 쓰지 않는다");
        put(outside / "seen.eqr", slurp(folder / "Small.eqr"));
        bool read = true;
        try { RecordingHead::read(linked / Recording::kFolder / "seen.eqr"); } catch (const ProtocolError&) { read = false; }
        check(!read, "replay: 링크 너머의 것은 읽지 않는다");
    } else check(false, "replay: 폴더 링크 만들기");
    // 주소를 감추기로 했으면 이름이 곧 주소인 것도 비운다
    check(Recording::shownName(ServerData("Home", "play.example.org"), "play.example.org", true) == "Home" && Recording::shownName(ServerData("Play.Example.org", "play.example.org"), "play.example.org", true).empty() &&
          Recording::shownName(ServerData("play.example.org:25", "play.example.org:25"), "play.example.org", true).empty() && Recording::shownName(ServerData("play.example.org", "play.example.org"), "play.example.org", false) == "play.example.org" &&
          Recording::shownName(ServerData("가" + std::string(300, 'x'), ""), "", true).size() == 256, "replay: 서버의 이름과 감춘 주소");
}

// 이슈 69: 멈춘 접속에서 또 켠다. 잣대는 하나다: 앞의 녹화를 아예 하지 않았을 때의 파일과 내용까지 같다
static std::string differ(const fs::path& a, const fs::path& b) {  // 시각(ms) 말고 다른 것. 없으면 빈 글
    const RecordingFile x(a), y(b);
    const Read p = everything(a), q = everything(b);
    const auto packs = [](const RecordingHead& h) { std::string all; for (const auto& one : h.packs) all += std::to_string(one.id[0]) + one.hash + " "; return all; };
    if (!x.head.index || !y.head.index) return "차례표";
    if (x.head.startTick != y.head.startTick || x.head.ticks != y.head.ticks || x.head.server != y.head.server || packs(x.head) != packs(y.head)) return "머리 " + std::to_string(x.head.startTick) + "/" + std::to_string(y.head.startTick) + " " + std::to_string(x.head.ticks) + "/" + std::to_string(y.head.ticks);
    for (std::size_t i = 1; i < x.chunks.size(); i++) if (x.chunks[i].at <= x.chunks[i - 1].at || x.chunks[i].tick < x.chunks[i - 1].lastTick || x.chunks[i].ms < x.chunks[i - 1].ms) return "덩어리의 차례 " + std::to_string(i);
    for (std::size_t i = 0; i < std::min(p.all.size(), q.all.size()); i++) {
        const Captured &m = p.all[i], &n = q.all[i];
        const std::size_t skip = m.state == State::Tick ? 4 : 0;  // 틱의 시각은 적는 쪽마다 다르다
        if (m.state != n.state || m.packet.id != n.packet.id || m.packet.body.size() != n.packet.body.size() || !std::equal(m.packet.body.begin() + std::ptrdiff_t(skip), m.packet.body.end(), n.packet.body.begin() + std::ptrdiff_t(skip)))
            return std::to_string(i) + "째: " + std::to_string(int(m.state)) + "/" + std::to_string(m.packet.id) + " 대 " + std::to_string(int(n.state)) + "/" + std::to_string(n.packet.id);
    }
    return p.all.size() == q.all.size() ? "" : "수 " + std::to_string(p.all.size()) + "/" + std::to_string(q.all.size());
}
static bool still() {  // 적는 스레드가 모두 끝날 때까지. 그래야 아래의 것을 바꿔도 된다
    for (int i = 0; i < 2000 && Recording::writers(); i++) Sleep(5);
    return !Recording::writers();
}
struct Slow {  // 디스크 흉내: 쓰기마다 묻는다. 거짓이면 자리가 없다
    static inline std::mutex gate;
    static inline std::function<bool(unsigned)> ask;
    static inline bool (*real)(void*, const void*, unsigned);
    static inline std::vector<unsigned> sizes;  // 쓴 차례대로
    static void now(std::function<bool(unsigned)> f) { const std::lock_guard guard(gate); ask = std::move(f), sizes.clear(); }
    static std::vector<unsigned> seen() { const std::lock_guard guard(gate); return sizes; }
    static constexpr unsigned kSlice = 1500000;  // 이보다 큰 쓰기는 앞부분을 베끼는 것뿐이다 (덩어리 하나는 1.1 MB 까지)
    static bool slice(unsigned n) { return n > kSlice; }
    static auto slices() { const std::lock_guard guard(gate); return std::count_if(sizes.begin(), sizes.end(), slice); }
    Slow() {
        real = Recording::write;
        Recording::write = [](void* file, const void* data, unsigned size) {
            std::function<bool(unsigned)> f;
            { const std::lock_guard guard(gate); f = ask, sizes.push_back(size); }
            return f && !f(size) ? SetLastError(ERROR_DISK_FULL), false : real(file, data, size);
        };
    }
    ~Slow() { now({}), check(still(), "replay: 흉내를 거두기 전에 모두 적었다"), Recording::write = real; }
};
template <class F> static std::string patient(F ask) {  // 앞부분을 다 베낄 때까지 다시 묻는다
    std::string why = ask();
    for (int i = 0; i < 2000 && why == "saving"; i++) Sleep(5), why = ask();
    return why;
}
static std::string follow(Recording& r, const std::string& name, bool on = true) {  // 또 켠다. 되면 빈 글
    return patient([&] { const char* why = r.begin(name, on, true); return std::string(why ? why : ""); });
}
static void again(Bench& w, lua::Script& s) {
    const fs::path folder = w.place.home / Recording::kFolder;
    BlockPhysics table;
    PlayerPhysics body(table);
    auto& bag = w.play.inventory;
    Entity& me = *w.game.entities.find(1);
    const auto at = [&](const std::string& name) { return folder / fs::u8path(name + ".eqr"); };
    const auto gcb = [](const std::string& line) { const Bytes b = Writer().utf(line).data; return Writer().utf("minecraft:gcb").raw(b.data(), b.size()).data; };
    addons::enable({"gcb"});
    {
        // two 는 세 번 켜고 멈춘다. once[i] 는 i 번째 것만, 지금까지처럼 한 번 켠다
        auto two = std::make_unique<Recording>(w.game, folder, "Again");
        std::unique_ptr<Recording> once[3];
        for (auto& r : once) r = std::make_unique<Recording>(w.game, folder, "Again");
        const auto everyone = [&](auto&& act) { act(*two); for (auto& r : once) act(*r); };
        int made = 0;
        const auto say = [&](int id, const Bytes& b, State state = State::Play) { everyone([&](Recording& r) { r.packet(state, {id, b}); }); };
        const auto step = [&](int times) { for (; times > 0; times--) me.pos[0] += .125, everyone([&](Recording& r) { r.tick(), r.body(w.play, body); }); };
        const auto live = [&](const std::string& mark) {  // 지나가는 것과 남는 것을 섞어 한동안. mark 는 지나가는 것에만 든다
            for (int i = 0; i < 4; i++) {
                say(in_::SYSTEM_CHAT, text(mark + "chat")), say(in_::PLAYER_CHAT, text(mark + "said")), say(in_::SET_TITLE_TEXT, text(mark + "title")), say(in_::SOUND, text(mark + "sound"));
                say(in_::LEVEL_CHUNK_WITH_LIGHT, noise(150000, std::uint32_t(++made))), say(in_::LEVEL_PARTICLES, text(mark + "particles")), say(in_::CUSTOM_PAYLOAD, gcb("PARTICLE:" + mark));
                say(in_::CUSTOM_PAYLOAD, gcb("PERSPECTIVE:" + std::to_string(made))), say(in_::BLOCK_UPDATE, Writer().i64(made).varint(made).data), say(in_::COOKIE_REQUEST, text("planted-never"));
                InteractionEvent swing{InteractionEvent::Swing};
                swing.animation = mark + "swing";
                everyone([&](Recording& r) { r.event(swing); });
                bag.item(5) = newItemStack("minecraft:apple", 1 + made % 60), bag.item(5).components["minecraft:custom_name"] = parseSnbt("\"" + mark + "item\"");
                step(2), bag.item(5) = newItemStack("minecraft:apple", 1 + made % 60), step(1);
            }
            Uuid pack{};
            pack[0] = std::uint8_t(++made);
            say(in_::RESOURCE_PACK_PUSH, Writer().uuid(pack).utf("https://planted-url.example/p.zip").utf(made % 2 ? std::string(40, 'a') : "").boolean(true).boolean(false).data), step(1);
            everyone([&](Recording& r) { r.stored(pack, std::string(40, 'b')); });
            say(in_::RESPAWN, text("respawn")), everyone([](Recording& r) { for (int i = 0; i < 2; i++) r.tick(false); }), step(2);
        };
        say(config::REGISTRY_DATA, text("registry"), State::Configuration), say(config::FINISH_CONFIGURATION, {}, State::Configuration), say(in_::LOGIN, text("login")), step(2);
        live("planted-0-");
        std::shared_ptr<P> done[3];
        bool begun = true, free = true;
        for (int i = 0; i < 3; i++) {
            const std::string name = std::to_string(i);
            begun &= (!i || two->begin("more", true) == std::string("already recorded")) && follow(*two, "again " + name).empty() && !once[i]->begin("once " + name);
            begun &= two->begin("more", true, true) == std::string("already recording") && two->begin("more", true) == std::string("already recording");
            done[i] = two->progress;
            if (i < 2) live("heard-" + name + "-");  // 셋째는 켜자마자 멈춘다
            two->stop(), two->stop(), once[i]->stop();  // 두 번 멈춰도 그만이다
            free &= two->progress->stage == P::Armed && two->last() == "again " + name && once[i]->begin("more", true, true) == std::string("already recorded");
            if (i < 1) live("planted-between-");
        }
        check(begun && free, "replay: 멈춘 접속에서 또 켠다. 하나가 도는 동안은 하나뿐이다");
        bool saved = true;
        for (int i = 0; i < 3; i++) saved &= settled(done[i]) && settled(once[i]->progress) && done[i]->stage == P::Saved && once[i]->progress->stage == P::Saved;
        check(saved, "replay: 접속을 떠나지 않아도 저장된다");
        for (int i = 0; i < 3; i++) {
            const std::string wrong = differ(at("again " + std::to_string(i)), at("once " + std::to_string(i)));
            check(wrong.empty(), "replay: " + std::to_string(i + 1) + "번째 녹화가 그것만 켰을 때와 같다: " + wrong);
        }
        const std::string heard[3] = {everything(at("again 0")).raw, everything(at("again 1")).raw, everything(at("again 2")).raw};
        const auto has = [&](int i, const char* what) { return heard[i].find(what) != std::string::npos; };
        check(has(0, "heard-0-chat") && has(0, "heard-0-swing") && has(0, "heard-0-item") && has(1, "heard-1-chat") && !has(0, "planted") && !has(1, "planted") && !has(1, "heard-0") && !has(2, "heard") && !has(2, "planted"),
              "replay: 앞의 녹화와 멈춘 동안의 채팅, 제목, 소리, 입자, 가방은 뒤의 녹화에 없다");
        two.reset();
        for (auto& r : once) r.reset();
        check(still() && emptied(folder, ".part"), "replay: 떠나면 따라가던 것은 남지 않는다");
        for (int i = 0; i < 3; i++) fs::remove(at("again " + std::to_string(i))), fs::remove(at("once " + std::to_string(i)));
    }
    {  // 채널의 이름 뒤가 글이 아니어도: 도는 녹화에는 남고, 따라가는 쪽에는 가지 않는다
        Recording r(w.game, folder, "");
        r.tick(), r.body(w.play, body), r.begin("odd", true), r.packet(State::Play, {in_::CUSTOM_PAYLOAD, Writer().utf("minecraft:gcb").u8(0xff).data}), r.stop();
        const auto p = r.progress;
        follow(r, "odd after", false), r.stop(), settled(r.progress), settled(p);
        const auto odd = [&](const char* name) { const Read all = everything(at(name)); return std::count_if(all.all.begin(), all.all.end(), [](const Captured& c) { return c.packet.id == in_::CUSTOM_PAYLOAD && c.state == State::Play; }); };
        check(odd("odd") == 1 && odd("odd after") == 0, "replay: 읽을 수 없는 신호도 도는 녹화에는 남는다");
        fs::remove(at("odd")), fs::remove(at("odd after"));
    }
    addons::enable({});

    // ---- 애드온에서 ----
    const auto stand = [&](Recording& r) { r.tick(), r.body(w.play, body); };
    const auto fresh = [&] { return w.host.recording = std::make_shared<Recording>(w.game, folder, ""), stand(*w.host.recording), w.host.recording->progress; };
    int sent = 0;
    const auto count = [&](int n, std::size_t size = 0) { for (; n > 0; n--) w.host.recording->packet(State::Play, {in_::SET_TIME, Writer().i32(sent++).raw(noise(size, std::uint32_t(sent)).data(), size).data}), stand(*w.host.recording); };
    const auto whole = [&](const std::string& name, int until) {  // 접속의 처음부터 빠짐없이, 차례대로 있다
        int next = 0;
        bool order = true, start = false;
        for (const Captured& c : everything(at(name)).all) {
            if (c.state == State::Play && c.packet.id == in_::SET_TIME) order &= Reader(c.packet.body).i32() == next++;
            start |= c.state == State::Own && c.packet.id == Own::Start;
        }
        return order && start && next == until;
    };
    const auto now = [&](const std::string& name) { return ask(s, "local r,why=replay.record('" + name + "') held=r or held return tostring(why or r:state())"); };
    const auto one = [&](const std::string& name) { return patient([&] { return now(name); }); };
    const auto stop = [&] { const auto p = w.host.recording->progress; ask(s, "held:stop()"); return p; };
    const auto wrote = [&](std::int64_t bytes) { for (int i = 0; i < 2000 && w.host.recording->progress->bytes < bytes; i++) Sleep(5); };
    check(ask(s, "return not pcall(replay.arm,true,1) and not pcall(replay.arm,true,'again')") == "true" && !addons::Controls::again, "replay.arm: 선택 값 검사");
    ask(s, "replay.arm(false,{again=true})"), check(!addons::Controls::record && !addons::Controls::again, "replay.arm(false,{again=true})");
    ask(s, "replay.arm(true,{again=false})"), check(addons::Controls::record && !addons::Controls::again, "replay.arm(true,{again=false})");
    ask(s, "replay.arm(true,{again=true})"), check(addons::Controls::record && addons::Controls::again, "replay.arm(true,{again=true})");
    fresh(), sent = 0, count(5);
    check(ask(s, "return select('#',replay.recording())") == "1" && one("A") == "recording" && one("B") == "already recording" && ask(s, "return select(2,replay.recording())") == "A", "replay.recording: 도는 것");
    count(5);
    auto p = w.host.recording->progress;
    check(ask(s, "local r,n=replay.recording() return tostring(r~=nil)..n..tostring(held:stop())..tostring(held:stop())") == "trueAtruefalse" && ask(s, "local r,n=replay.recording() return tostring(r)..n") == "nilA", "replay.recording: 끝난 것은 이름만");
    check(settled(p) && ask(s, "return held:state()..tostring(replay.info('A').recording)") == "savedfalse" && whole("A", 10), "replay: 떠나지 않고 첫 녹화를 읽는다");
    count(5);
    check(one("A") == "name taken" && ask(s, "return file.remove('/replays/A.eqr')") == "true" && !fs::exists(at("A")) && one("A") == "recording", "replay: 첫 녹화를 지우고 같은 이름으로 또 켠다");
    count(5), settled(stop());
    check(whole("A", 20) && RecordingHead::read(at("A")).startTick == 16, "replay: 지운 다음의 녹화에도 접속의 처음부터 있다");
    // 다시 켜겠다고 하지 않은 애드온에게는 한 접속에 한 번이고, 답도 전과 같다
    ask(s, "replay.arm(true)");
    check(!addons::Controls::again && one("C") == "already recorded" && !fs::exists(at("C")) && ask(s, "return select('#',replay.recording())") == "1", "replay: 다시 켜겠다고 하지 않았으면 지금까지대로 한 번뿐이다");
    addons::Controls::again = true, check(one("C") == "already recorded", "replay: 다른 애드온이 바랐어도 이 애드온에게는 한 번뿐이다"), addons::Controls::again = false;
    // 켤 때 바라지 않았으면 그 접속은 그것으로 끝이다
    fresh(), sent = 0, count(3);
    check(one("D") == "recording" && ask(s, "replay.arm(true,{again=true}) return held:stop()") == "true" && one("E") == "already recorded", "replay: 바란 것은 그 뒤에 켜는 녹화부터다");
    fresh(), sent = 0, count(3), one("F"), stop(), count(3);
    check(follow(*w.host.recording, "G", false).empty() && (count(3), w.host.recording->stop(), settled(w.host.recording->progress)) && whole("G", 9) && w.host.recording->begin("H", true, true) == std::string("already recorded"), "replay: 마지막 것 다음에는 켤 것이 없다");
    // 서기 전에 멈춰도 또 켤 수 있고, 들어오는 중에 켜도 첫 틱부터다
    w.host.recording = std::make_shared<Recording>(w.game, folder, ""), w.host.recording->tick(false);
    w.host.recording->packet(State::Play, {in_::SET_TIME, Writer().i32(0).data}), one("I"), w.host.recording->packet(State::Play, {in_::SYSTEM_CHAT, text("planted-early")}), p = stop();
    check(p->stage == P::Empty && settled(p) && !fs::exists(at("I")) && ask(s, "return select('#',replay.recording())") == "1" && one("I") == "recording", "replay: 서기 전에 멈춘 것은 세지 않는다");
    w.host.recording->packet(State::Play, {in_::SYSTEM_CHAT, text("welcome")});
    for (int i = 0; i < 3; i++) stand(*w.host.recording);
    settled(stop());
    check(whole("I", 1) && RecordingHead::read(at("I")).startTick == 2 && everything(at("I")).raw.find("planted") == std::string::npos && everything(at("I")).raw.find("welcome") != std::string::npos, "replay: 켠 다음의 인사는 있고 앞에 멈춘 동안의 것은 없다");
    // 켜자마자 서버를 떠나도 남는다
    fresh(), sent = 0, count(20, 50000), one("J"), p = w.host.recording->progress, w.host.recording.reset();
    check(settled(p) && p->stage == P::Saved && whole("J", 20) && still() && emptied(folder, ".part"), "replay: 켜자마자 떠나도 처음부터 있다");

    // ---- 디스크가 말썽일 때 ----
    {
        const Slow disk;
        // 적던 파일이 먼저 이름을 얻고, 그다음에 베낀다. 베끼는 사이사이에 녹화를 적는다
        static std::atomic<bool> early, hold;
        early = false, hold = false;
        fresh(), sent = 0, count(100, 130000), wrote(9000000);
        const fs::path first = at("K");
        Slow::now([first](unsigned size) { if (size > Slow::kSlice) early = early || !fs::exists(first), Sleep(120); return true; });
        check(one("K") == "recording", "replay: 앞부분이 큰 접속에서 켠다");
        for (int i = 0; i < 1000 && !Slow::slices(); i++) Sleep(1);
        count(20, 130000);
        for (int i = 0; i < 400 && Slow::slices() < 3; i++) Sleep(5);
        const auto order = Slow::seen();
        const auto head = std::find_if(order.begin(), order.end(), Slow::slice), tail = std::find_if(order.rbegin(), order.rend(), Slow::slice).base();
        const auto between = std::count_if(head, tail, [](unsigned n) { return n > 100000 && n <= Slow::kSlice; });
        check(!early && between > 0, "replay: 이름부터 얻고, 베끼는 사이에 녹화를 적는다: 조각 사이의 덩어리 " + std::to_string(between));
        p = stop(), count(2);
        check(settled(p) && whole("K", 120) && one("K2") == "recording", "replay: 베끼는 동안 적은 것도 모두 있다");
        count(3), check(settled(stop()) && whole("K2", 125), "replay: 느리게 베낀 것에도 처음부터 있다");
        // 베끼는 도중에 서버를 떠난다: 녹화는 남고, 베끼기는 그만둔다
        Slow::now([](unsigned size) { if (size > Slow::kSlice) Sleep(250); return true; });
        fresh(), sent = 0, count(200, 130000), wrote(20000000), one("M"), count(3);
        for (int i = 0; i < 1000 && !Slow::slices(); i++) Sleep(1);
        p = w.host.recording->progress;
        const auto since = lua::Clock::now();
        w.host.recording.reset();
        const bool ended = still();
        const double left = std::chrono::duration<double, std::milli>(lua::Clock::now() - since).count();
        check(ended && p->stage == P::Saved && whole("M", 203) && left < 1000 && emptied(folder, ".part"), "replay: 베끼는 도중에 떠나면 녹화만 남기고 바로 끝낸다: " + std::to_string(left) + " ms");
        // 멈춘 디스크에서: 기다리지 않고, 앞의 것을 지울 수 있고, 켜고 끄기를 되풀이해도 쌓이지 않는다
        Slow::now([](unsigned) { while (hold) Sleep(1); return true; });
        fresh(), sent = 0, count(5), one("N"), count(5), settled(stop()), count(5), hold = true;
        const auto then = lua::Clock::now();
        check(one("O") == "recording" && fs::remove(at("N")) && !fs::exists(at("N")) && !fs::exists(at("O")), "replay: 첫 녹화는 저장된 다음 아무도 쥐고 있지 않다");
        count(5);
        const std::string running = now("P");
        p = stop();
        std::string refused;
        for (int i = 0; i < 20; i++) count(1), refused += now("P") == "saving" ? "" : "!";
        const double waited = std::chrono::duration<double, std::milli>(lua::Clock::now() - then).count();
        check(running == "already recording" && refused.empty() && p->stage == P::Saving && waited < 2000, "replay: 멈춘 디스크를 기다리지 않고, 아직이라고 답한다: " + std::to_string(waited) + " ms");
        hold = false;
        check(one("P") == "recording" && settled(p) && whole("O", 20), "replay: 밀렸던 것이 적히면 또 켜진다");
        count(5), check(settled(stop()) && whole("P", 45), "replay: 밀린 다음의 것도 온전하다");
        // 이름을 얻을 덩어리를 못 적었다: 그 녹화만 잃고, 이름도 비고, 또 켤 수 있다
        static std::atomic<int> none;
        none = 3, Slow::now([](unsigned) { return --none != 0; });  // 앞부분과 그 머리 다음의 것
        one("Q"), p = w.host.recording->progress;
        check(settled(p) && p->stage == P::Full && !fs::exists(at("Q")) && one("Q") == "recording", "replay: 한 번 못 적은 것은 다음 녹화를 망치지 않는다: " + std::to_string(int(p->stage)));
        count(5), check(settled(stop()) && whole("Q", 50), "replay: 못 적은 다음의 것도 온전하다");
        // 서기 전에 디스크가 찼다: 그래도 켠 것이 먼저다. 따라가는 쪽을 버리고 계속한다
        Slow::now({}), w.host.recording = std::make_shared<Recording>(w.game, folder, ""), sent = 0, w.host.recording->tick(false);
        const auto chunks = [&](int n) { for (; n > 0; n--) w.host.recording->packet(State::Play, {in_::SET_TIME, Writer().i32(sent++).raw(noise(1100000, std::uint32_t(sent)).data(), 1100000).data}); };
        chunks(3), wrote(2000000), now("E"), chunks(2);
        for (int i = 0; i < 1000 && !Slow::slices(); i++) Sleep(5);
        none = 1, Slow::now([](unsigned size) { return size < 100000 || none-- <= 0; }), chunks(2);
        for (int i = 0; i < 1000 && none > 0; i++) Sleep(5);
        stand(*w.host.recording), p = w.host.recording->progress;
        check(p->stage == P::Running && emptied(folder, ".part"), "replay: 서기 전에도 켠 녹화가 먼저다");
        stop(), check(settled(p) && p->stage == P::Saved && whole("E", 7) && one("E2") == "no space", "replay: 서기 전에 자리가 모자랐던 것도 처음부터 있다: " + std::to_string(int(p->stage)));
        // 베낄 자리가 없다: 녹화는 그대로고 또 켤 수만 없다
        fresh(), sent = 0, count(60, 60000), wrote(1900000);
        Slow::now([](unsigned size) { return size <= Slow::kSlice; });
        one("R"), count(30, 60000), p = stop();
        check(settled(p) && p->stage == P::Saved && whole("R", 90) && one("S") == "no space" && ask(s, "return select(2,replay.recording())") == "R" && emptied(folder, ".part"), "replay: 베낄 자리가 없어도 녹화는 온전하다");
        // 녹화를 적을 자리가 없으면 따라가는 쪽을 버리고 그 자리에 적는다
        Slow::now({}), fresh(), sent = 0, count(60, 60000), wrote(1900000), one("T"), count(5);
        for (int i = 0; i < 1000 && !Slow::slices(); i++) Sleep(5);
        none = 1, Slow::now([](unsigned size) { return size < 100000 || none-- <= 0; });
        count(40, 60000), p = w.host.recording->progress;
        for (int i = 0; i < 1000 && none > 0; i++) Sleep(5);
        check(emptied(folder, ".part") && p->stage == P::Running, "replay: 자리가 모자라면 따라가는 쪽을 버린다");
        count(5), stop(), check(settled(p) && p->stage == P::Saved && whole("T", 110) && one("U") == "no space", "replay: 자리가 모자라도 녹화는 끝까지 적는다: " + std::to_string(int(p->stage)));
        w.host.recording.reset();
    }
    check(still(), "replay: 적는 스레드가 남지 않는다");
    // 첫 녹화만 너무 커졌다. 지나가는 것은 따라가는 쪽에 쌓이지 않으니 또 켤 수 있다
    const auto largest = std::exchange(Recording::largest, std::uint64_t(1) << 20);
    fresh(), sent = 0, count(5), one("V"), p = w.host.recording->progress;
    for (int i = 0; i < 8; i++) w.host.recording->packet(State::Play, {in_::SYSTEM_CHAT, noise(1100000, std::uint32_t(i))}), count(1);
    settled(p), count(5), ask(s, "replay.arm(true)"), addons::Controls::again = true;
    const std::string other = one("W");  // 저 혼자 끝난 다음에도 다시 켜겠다고 하지 않은 애드온에게는 한 번이다
    ask(s, "replay.arm(true,{again=true})");
    check(ask(s, "return held:state()") == "too large" && other == "already recorded" && one("W") == "recording", "replay: 너무 커서 끝난 다음에도 켠다: " + other);
    count(5), check(settled(stop()) && whole("W", 23), "replay: 큰 것의 다음 녹화");
    // 서기도 전에 끝난 것은 이름을 쥐고 있지 않는다
    w.host.recording = std::make_shared<Recording>(w.game, folder, ""), w.host.recording->tick(false), one("Y"), p = w.host.recording->progress;
    for (int i = 0; i < 3; i++) w.host.recording->packet(State::Play, {in_::SYSTEM_CHAT, noise(1100000, std::uint32_t(i))});
    const bool large = settled(p) && p->stage == P::Large;
    const std::string twice = one("Y");
    check(large && twice == "recording" && !fs::exists(at("Y")), "replay: 서기 전에 너무 커졌으면 그 이름으로 또 켠다: " + twice);
    w.host.recording.reset(), check(still(), "replay: 한도를 되돌리기 전에 모두 적었다"), Recording::largest = largest;
    check(emptied(folder, ".part"), "replay: 임시 파일이 남지 않는다");

    // ---- 드는 시간 ----
    fresh(), sent = 0;
    for (int i = 0; i < 12; i++) count(30, 150000), wrote(std::int64_t(i) * 1000000);
    auto size = std::int64_t(w.host.recording->progress->bytes);
    for (int quiet = 0; quiet < 20; quiet++, Sleep(10)) if (const std::int64_t now = w.host.recording->progress->bytes; now != size) size = now, quiet = 0;  // 밀린 것을 다 적을 때까지
    const auto passed = [](auto since) { return std::chrono::duration<double, std::milli>(lua::Clock::now() - since).count(); };
    auto then = lua::Clock::now();
    one("X");
    const double asked = passed(then);
    for (int i = 0; i < 5000 && !fs::exists(at("X")); i++) Sleep(1);
    const double named = passed(then);
    then = lua::Clock::now(), p = stop();
    const double stopped = passed(then);
    settled(p);
    const double saved = passed(then);
    check(whole("X", 360) && stopped < 50, "replay: 큰 것도 처음부터 있다");
    std::printf("녹화: 앞부분 %.1f MB. 켜기 %.1f ms, 이름을 얻기까지 %.0f ms, 멈추기 %.2f ms, 베끼기가 끝나 저장되기까지 %.0f ms\n", double(size) / 1e6, asked, named, stopped, saved);
    w.host.recording.reset(), ask(s, "held=nil replay.arm(true)"), still();
    for (const char* name : {"A", "D", "E", "F", "G", "I", "J", "K", "K2", "M", "O", "P", "Q", "R", "T", "V", "W", "X"}) fs::remove(at(name));
    check(emptied(folder, ".part") && ask(s, "return #replay.list()") == std::to_string(std::count_if(fs::directory_iterator(folder), fs::directory_iterator(), [](const auto& e) { return e.path().extension() == ".eqr"; })), "replay: 시험한 것을 치웠다");
}

static void crash(const fs::path& at) {  // 딸린 프로세스에서: 적다가 스스로 죽는다
    Game game("data", nullptr);
    Interaction play(game, "data");
    BlockPhysics table;
    PlayerPhysics body(table);
    Recording kept(game, at / Recording::kFolder, "Crash"), armed(game, at / Recording::kFolder, "Armed"), twice(game, at / Recording::kFolder, "Twice"), slow(game, at / Recording::kFolder, "Slow");
    static bool (*real)(void*, const void*, unsigned);
    real = Recording::write, Recording::write = [](void* file, const void* data, unsigned size) { if (size > 1500000) Sleep(900); return real(file, data, size); };  // slow 가 베끼는 조각. 죽을 때까지 끝나지 않는다
    slow.tick(), slow.body(play, body);
    for (int i = 0; i < 150; i++) slow.packet(State::Play, {in_::LEVEL_CHUNK_WITH_LIGHT, noise(130000, std::uint32_t(i))}), slow.tick(), slow.body(play, body);
    for (int i = 0; i < 2000 && slow.progress->bytes < 14000000; i++) Sleep(5);
    const auto since = lua::Clock::now();
    int n = 0;
    for (; lua::Clock::now() - since < std::chrono::milliseconds(3500); Sleep(10)) {
        const Packet p{in_::SET_TIME, Writer().i32(n).data};
        for (Recording* r : {&kept, &armed, &twice, &slow}) { r->packet(State::Play, p); if (n % 5 == 0) r->tick(), r->body(play, body); }
        if (++n == 20 && (kept.begin("crash") || twice.begin("one", true) || slow.begin("slow", true))) break;
        if (n == 60) twice.stop();
        if (n == 80 && !follow(twice, "two").empty()) break;
    }
    put(at / "count.txt", std::to_string(n) + " " + std::to_string(kept.progress->seconds()));
    TerminateProcess(GetCurrentProcess(), 7);
}
static void crashed() {
    const fs::path at = kRoot / "crash";
    fs::remove_all(at), fs::create_directories(at);
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring line = L"\"" + std::wstring(self) + L"\" --crash";
    STARTUPINFOW start{};
    start.cb = sizeof start;
    PROCESS_INFORMATION made{};
    if (!CreateProcessW(self, line.data(), nullptr, nullptr, FALSE, 0, nullptr, project.c_str(), &start, &made)) return check(false, "replay: 딸린 프로세스");
    WaitForSingleObject(made.hProcess, 60000);
    CloseHandle(made.hThread), CloseHandle(made.hProcess);
    int sent = 0;
    double seconds = 0;
    std::ifstream(at / "count.txt") >> sent >> seconds;
    std::vector<std::string> files;
    for (const auto& e : fs::directory_iterator(at / "replays")) files.push_back(e.path().filename().u8string());
    std::sort(files.begin(), files.end());
    check(files == std::vector<std::string>{"crash.eqr", "one.eqr", "slow.eqr", "two.eqr"}, "replay: 죽어도 녹화만 남고 켜지 않은 것과 따라가던 것은 사라진다: " + std::to_string(files.size()));
    if (files.size() != 4) return;
    for (const char* name : {"one.eqr", "slow.eqr", "two.eqr"}) {
        const RecordingFile in(at / "replays" / name);
        int next = 0;
        bool order = true;
        for (const Captured& c : everything(at / "replays" / name).all) if (c.state == State::Play && c.packet.id == in_::SET_TIME) order &= Reader(c.packet.body).i32() == next++;
        check(order && (name[0] == 'o' ? in.head.index && next == 60 : !in.head.index && next > 80 && in.head.length() > .5), std::string("replay: 죽어도 앞의 것은 온전하고 뒤의 것은 1초쯤 앞까지 읽힌다: ") + name + " " + std::to_string(next) + "/" + std::to_string(sent));
    }
    const RecordingFile in(at / "replays/crash.eqr");
    int next = 0;
    bool order = true;
    for (const Captured& c : everything(at / "replays/crash.eqr").all) if (c.state == State::Play) order &= Reader(c.packet.body).i32() == next++;
    check(!in.head.index && in.chunks.size() >= 3 && order && seconds > 2 && seconds - in.head.length() < 2, "replay: 죽기 1초쯤 앞까지 읽힌다: " + std::to_string(next) + "/" + std::to_string(sent) + ", " + std::to_string(in.head.length()) + "/" + std::to_string(seconds) + "초");
    std::printf("녹화: %.2f초에 죽었고 %.2f초까지 읽혔다. 패킷 %d/%d\n", seconds, in.head.length(), next, sent);
}

static void captured(Bench& w) {  // 진짜 서버에서 받아 둔 것을 통째로
    if (!fs::exists("build/capture.bin")) return;
    auto all = readCapture("build/capture.bin");
    Captured push;
    push.state = State::Play, push.packet.id = in_::RESOURCE_PACK_PUSH, push.packet.body = Writer().uuid(Uuid{3}).utf("https://planted-url.example/p.zip").utf(std::string(40, 'E')).boolean(true).boolean(false).data;
    all.insert(all.end() - std::ptrdiff_t(all.size() / 2), push);
    const auto kept = [](const Captured& a, const Captured& b) {  // 팩은 주소와 묻는 글을 빼고 적는다
        if (a.state != b.state || a.packet.id != b.packet.id) return false;
        if (a.packet.id != (a.state == State::Configuration ? int(config::RESOURCE_PACK_PUSH) : int(in_::RESOURCE_PACK_PUSH))) return a.packet.body == b.packet.body;
        Reader was(a.packet.body), is(b.packet.body);
        return was.uuid() == is.uuid() && (was.utf(), is.utf().empty()) && RecordingHead::hash(was.utf()) == is.utf() && was.boolean() == is.boolean() && !is.boolean();
    };
    const fs::path folder = w.place.home / "capture";
    std::size_t bytes = 0;
    const auto since = lua::Clock::now();
    auto r = std::make_unique<Recording>(w.game, folder, "capture");
    for (const Captured& c : all) r->packet(c.state, c.packet), bytes += c.packet.body.size();
    const double took = std::chrono::duration<double, std::milli>(lua::Clock::now() - since).count();
    const auto p = r->progress;
    BlockPhysics table;
    PlayerPhysics body(table);
    r->tick(), r->body(w.play, body);
    const char* why = r->begin("capture");
    r.reset();
    settled(p, 60000);
    const double wrote = std::chrono::duration<double, std::milli>(lua::Clock::now() - since).count();
    if (why || p->stage != P::Saved) return check(false, std::string("replay: 캡처 ") + (why ? why : P::kStages[p->stage]));
    const auto back = everything(folder / "capture.eqr").all;
    std::size_t at = 0;
    std::set<std::string> gone;
    for (const Captured& c : back) if (c.state != State::Own && c.state != State::Tick) {
        while (at < all.size() && !kept(all[at], c)) gone.insert(std::string(Session::packetName(all[at].state, all[at].packet.id))), at++;
        if (at++ >= all.size()) return check(false, "replay: 캡처와 다르다");
    }
    std::string names;
    for (; at < all.size(); at++) gone.insert(std::string(Session::packetName(all[at].state, all[at].packet.id)));
    for (const auto& n : gone) names += " " + n;
    std::printf("녹화: 패킷 %zu -> %zu, %.1f MB -> %.1f MB, 게임 스레드 %.0f ms, 다 쓰기까지 %.0f ms, 뺀 것:%s\n", all.size(), back.size(), double(bytes) / 1e6, double(p->bytes) / 1e6, took, wrote, names.c_str());
    for (const char* no : {"level_chunk_with_light", "registry_data", "add_entity", "set_entity_data", "player_info_update", "resource_pack_push"}) check(!gone.count(no), std::string("replay: 캡처에서 빠지면 안 되는 것 ") + no);
}

// ---- 다시 보기: 창과 그래픽 없이 진짜 Play 에 녹화를 넣어 돌린다 (src/play_replay.cpp) ----
struct Theatre {
    HDESK before = GetThreadDesktop(GetCurrentThreadId()), away = CreateDesktopW(L"equilient-loader", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    bool moved = away && SetThreadDesktop(away);  // 창은 보이지 않는 데스크톱에
    std::unique_ptr<Window> window = std::make_unique<Window>(project / "dev/natives", "check", 640, 360, true);
    std::vector<std::max_align_t> nothing = std::vector<std::max_align_t>(64);  // 장면을 짓지 않으니 아무도 보지 않는다
    Options options;
    std::int64_t clock = 1000;
    Language words;
    fs::path home;
    Shell shell;
    explicit Theatre(const fs::path& at) : home(at), shell{*window, reinterpret_cast<gpu::Device&>(nothing[0]), reinterpret_cast<const ShaderCompiler&>(nothing[0]), options, Pack::open(fs::u8path(first("dev/client.txt"))), {}, at,
        Account{"Watcher", Uuid{5}, "planted-token"}, [this] { return clock; }} { words.entries = {{"disconnect.genericReason", "%s"}, {"chat.type.text", "<%s> %s"}}; }
    ~Theatre() { window.reset(); if (moved) SetThreadDesktop(before); if (away) CloseDesktop(away); }
    static std::string first(const char* file) {
        std::ifstream in(file);
        std::string line;
        std::getline(in, line);
        while (!line.empty() && line.back() == '\r') line.pop_back();
        return line;
    }
    ScreenStack* stage = nullptr;  // 있으면 거기서 기다린다 (로비)
    std::unique_ptr<Play> open(const fs::path& file) {
        Play::Target to;
        to.server.name = "recording", to.replay = file;
        auto p = std::make_unique<Play>(shell, std::move(to));  // 장면이 할 일 가운데 말과 애드온만
        p->stage = stage ? stage : &p->view.ui;
        p->view.ui.host.language = &words, p->view.hud.setLanguage(&words);
        p->view.hud.hud.guests = addons::chat({p->view.ui.host, nullptr, home, [](const std::string&, const Image&) {}, &p->view.hud});
        return p;
    }
    void turn(Play& p, int ms = 50) {  // client.cpp 의 주 순환에서 그리기를 뺀 것
        clock += ms;
        int ticks = p.view.timing().advance(clock);
        p.receive(.01);
        if (stage) p.frame();
        for (; ticks > 0; ticks--) p.tick();
        p.view.frameTime();
    }
    double worst = 0;  // 옮기는 동안 가장 오래 걸린 프레임 (ms)
    int until(Play& p) {  // 다 옮길 때까지 몇 프레임인가. 한참 걸려도 안 되면 틀린 것이다
        const auto begun = lua::Clock::now();
        int n = 0;
        for (; !p.ending && (!p.arrived() || p.reel.goal); n++) {
            const auto since = lua::Clock::now();
            if (since - begun > std::chrono::seconds(60)) { check(false, "다시 보기: 끝나지 않는다"); break; }
            turn(p, 16);
            const double took = std::chrono::duration<double, std::milli>(lua::Clock::now() - since).count();
            worst = std::max(worst, took);
            if (took < 1) Sleep(1);  // 뒤에서 여는 중이다
        }
        return n;
    }
    void to(Play& p, double at) {  // 이어서 본다
        const auto begun = lua::Clock::now();
        while (p.reel.time < at - 1e-6 && !p.ending) {
            if (lua::Clock::now() - begun > std::chrono::seconds(60)) return check(false, "다시 보기: 나아가지 않는다 " + std::to_string(p.reel.time));
            turn(p, std::min(50, std::max(1, int(std::lround((at - p.reel.time) * 1000)))));
        }
    }
};

static void press(const fs::path& to, const std::vector<Captured>& all, int startTick, int protocol = packets::kProtocolVersion) {  // 시각을 정해 가며 녹화 파일을 만든다
    RecordingHead head;
    head.game = protocol == packets::kProtocolVersion ? MC_NAME : "1.0", head.server = "Pressed", head.protocol = protocol, head.date = 1700000000000;
    std::string body;
    Writer index, raw;
    RecordingChunk span;
    int chunks = 0, tick = 0, ms = 0;
    const auto flush = [&] {
        if (raw.data.empty()) return;
        const Bytes packed = compress(Packing::Gzip, raw.data.data(), raw.data.size());
        const Bytes top = Writer().raw("EQCH", 4).i32(int(packed.size())).i32(int(raw.data.size())).i32(span.tick).i32(span.ms).i32(tick).i32(ms).data;
        index.i64(RecordingHead::kSize + std::int64_t(body.size())).i32(span.tick).i32(span.ms).i32(tick).i32(ms), chunks++;
        body.append(top.begin(), top.end()), body.append(packed.begin(), packed.end());
        raw.data.clear(), span = {0, tick, ms, 0, 0};
    };
    for (const Captured& c : all) {
        if (c.state == State::Tick && c.packet.id % 20 == 0) flush();
        if (c.state == State::Tick) {
            tick = c.packet.id, ms = Reader(c.packet.body).i32();
            if (tick == startTick) head.startTick = tick, head.startMs = ms;
        }
        raw.u8(int(c.state)).i32(c.packet.id).i32(int(c.packet.body.size())).raw(c.packet.body.data(), c.packet.body.size());
    }
    flush();
    head.ticks = tick, head.ms = ms, head.index = RecordingHead::kSize + std::int64_t(body.size());
    const Bytes top = head.bytes(), tail = Writer().raw("EQIX", 4).i32(chunks).raw(index.data.data(), index.data.size()).data;
    put(to, std::string(top.begin(), top.end()) + body + std::string(tail.begin(), tail.end()));
}

struct Film { std::vector<Captured> all; int ticks = 0, away = 10000; };  // away: 서버를 옮기는 틱
static Film film(const std::vector<Captured>& from, bool timed) {  // 받아 둔 접속에 틱과 내 몸을 넣는다. timed: 서버의 시각(SET_TIME)이 20틱마다 하나씩 들었다. 아니면 600틱에 고르게. 서버를 옮기면 2초 동안 새 월드를 불러온다
    Film out;
    std::vector<std::size_t> marks;
    for (std::size_t i = 0; i < from.size(); i++) if (from[i].state == State::Play && from[i].packet.id == in_::SET_TIME) marks.push_back(i);
    const auto add = [&](State state, int id, const Bytes& body) { Captured c; c.state = state, c.packet.id = id, c.packet.body = body, out.all.push_back(std::move(c)); };
    Uuid me{};
    me[0] = 7;
    add(State::Own, Own::Me, Writer().uuid(me).utf("Tester").data);
    bool playing = false;
    double due = 0;
    std::uint32_t dice = 3;
    const auto tick = [&] {
        const int n = ++out.ticks;
        dice = dice * 1664525 + 1013904223;
        const bool loaded = n >= 10 && (n < out.away || n >= out.away + 40);
        add(State::Tick, n, Writer().i32(3000 + n * 50 + (n == 1 || n == 100 ? 15 : n == 700 ? 0 : int(dice >> 24) % 16)).u8(loaded).data);  // 프레임 사이의 들쭉날쭉. 고르게 편 마지막 틱은 끝보다 늦다
        if (n == 20) add(State::Play, in_::COOLDOWN, Writer().utf("minecraft:ender_pearl").varint(20).data);
        if (n < 100 || !loaded) return;
        Writer w;
        w.f64(8.5 + n * .05).f64(80).f64(8.5).f32(.05f).f32(0).f32(0).f32(float(n % 360)).f32(10).u16(n % 40 < 20 ? 257 : 1).u8(0).u8(1).u8(n / 50 % 9).u8(n % 40 < 20 ? 1 : 0).varint(n % 40 < 20 ? 20 - n % 40 : 0).varint(32).varint(25).varint(n - 100).varint(5).boolean(false);
        add(State::Own, Own::Body, w.data);
        const auto item = [&](int slot, const std::string& text) { add(State::Own, Own::Item, Writer().u8(slot).raw(text.data(), text.size()).data); };
        if (n == 100) for (int i = 0; i < 43; i++) item(i, "{}");
        if (n == 100) add(State::Own, Own::Start, {});
        if (n % 37 == 0) item(n / 37 % 43, "{id:\"minecraft:apple\",count:" + std::to_string(1 + n % 60) + "}");
        const auto health = [&](float v) { add(State::Play, in_::SET_HEALTH, Writer().f32(v).varint(20).f32(5).data); };
        const auto say = [&](const std::string& text) { add(State::Play, in_::SYSTEM_CHAT, Writer().u8(Nbt::String).u16(int(text.size())).raw(text.data(), text.size()).boolean(false).data); };
        if (n % 100 == 0) say("line " + std::to_string(n));  // 켠 바로 다음 것부터
        if (n == 260) health(0);
        if (n == 330) health(13);
        if (n == 199) add(State::Play, in_::PLAYER_INFO_UPDATE, Writer().u8(1).varint(1).uuid(me).utf("Tester").varint(0).data);
        if (n == 200 || n == 210) {  // 앞의 채팅이 빠진 기록: 57번째부터 오고, 없는 서명을 가리킨다
            Writer c;
            c.varint(n == 200 ? 57 : 58).uuid(me).varint(3).boolean(true).raw(Bytes(256, std::uint8_t(n)).data(), 256).utf("signed " + std::to_string(n)).i64(1700000000000).i64(1).varint(2).varint(5).varint(2).boolean(false).varint(0);
            c.varint(1).u8(Nbt::String).u16(6).raw("Tester", 6).boolean(false);
            add(State::Play, in_::PLAYER_CHAT, c.data);
        }
        if (n == 150) {
            InteractionEvent e{InteractionEvent::Crack};
            add(State::Own, Own::Act, Writer().varint(e.kind).i32(1).i32(70).i32(2).varint(1).varint(0).varint(0).varint(4).utf("").varint(0).varint(-1).varint(0).varint(-1).f32(0).data);
        }
    };
    for (std::size_t i = 0, mark = 0; i < from.size(); i++) {
        const Captured& c = from[i];
        if (c.state != State::Configuration && c.state != State::Play) continue;
        if (c.packet.id == (c.state == State::Play ? int(in_::RESOURCE_PACK_PUSH) : int(config::RESOURCE_PACK_PUSH))) continue;
        out.all.push_back(c);
        playing |= c.state == State::Play && c.packet.id == in_::LOGIN;
        if (c.state == State::Play && c.packet.id == in_::START_CONFIGURATION) out.away = out.ticks + 1;
        if (!playing) continue;
        while (mark < marks.size() && marks[mark] < i) mark++;
        const double span = timed && mark && mark < marks.size() ? double(marks[mark] - marks[mark - 1]) / 20 : timed ? 1e9 : double(from.size()) / 600;
        for (due += 1 / span; due >= 1; due--) tick();
    }
    while (out.ticks < 700) tick();
    return out;
}

static std::string digest(Play& p) {  // 세계의 지금: 블록, 엔티티, 가방, 체력
    const Game& g = p.view.game;
    std::uint64_t sum = 14695981039346656037ull;
    const auto eat = [&](std::uint64_t v) { sum = (sum ^ v) * 1099511628211ull; };
    int loaded = 0;
    for (int cx = -24; cx <= 40; cx++) for (int cz = -24; cz <= 40; cz++) if (g.world.loaded(cx, cz)) {
        loaded++;
        for (int y = -64; y < 160; y += 3) for (int i = 0; i < 6; i++) eat(std::uint64_t(g.world.block(cx * 16 + (i * 5 + y) % 16, y, cz * 16 + (i * 7) % 16)));
    }
    const std::uint64_t blocks = sum;
    std::map<int, const Entity*> all;
    g.entities.each([&](const Entity& e) { all[e.id] = &e; });
    for (const auto& [id, e] : all) {
        eat(std::uint64_t(id)), eat(std::uint64_t(e->type)), eat(std::uint64_t(e->age)), eat(e->data.size());
        for (const double v : e->pos) eat(std::uint64_t(std::llround(v * 4096)));
    }
    std::string bag;
    for (int i = 0; i < 43; i++) bag += snbt(Inventory::storedItem(p.view.play.inventory.item(i)));
    for (const char c : bag) eat(std::uint8_t(c));
    char text[256];
    std::snprintf(text, sizeof text, "%s chunks %d blocks %llx entities %zu all %llx health %.1f slot %d time %lld cracks %zu rain %.2f", g.world.dimension().name.c_str(), loaded, blocks, all.size(), sum, double(g.health), p.view.play.inventory.selected(),
                  static_cast<long long>(g.clocks.gameTime), g.cracks.size(), double(g.weather.rain));
    return text;
}
static std::map<std::string, std::string> folder(const fs::path& at) {
    std::map<std::string, std::string> out;
    for (const auto& e : fs::recursive_directory_iterator(at)) out[e.path().u8string()] = e.is_regular_file() ? std::to_string(e.last_write_time().time_since_epoch().count()) + slurp(e.path()) : "/";
    return out;
}

// 일꾼 (worker.start): 값, 오류, 멈추기, 그리고 녹화의 내용을 읽고 써서 자르기. 답: 자른 녹화가 잘 됐나
static void workers(lua::Script& s, const fs::path& reels) {
    const auto until = [&](const std::string& done) {  // 길어도 5초. 녹화를 쓰는 것은 더
        for (const auto begun = lua::Clock::now(); ask(s, "return not not (" + done + ")") != "true" && lua::Clock::now() - begun < std::chrono::seconds(reels.empty() ? 5 : 30);) Sleep(1), s.hear();
        if (ask(s, "return not not (" + done + ")") != "true") for (const auto& [id, h] : s.hires) std::printf("  일꾼 %d: 끝 %d, 나갈 것 %zu, 들어올 것 %zu, %s\n", id, h->ended, h->out.items.size(), h->in.items.size(), h->why.c_str());
        return ask(s, "return not not (" + done + ")") == "true";
    };
    ask(s, "got,over={},nil function hear(v,why) if v==nil then over=why else got[#got+1]=v end end");
    check(ask(s, "w=worker.start('echo.lua',{a={1,2.5,true},b='\\0\\255'},hear) return w:send(7) and w:send{x='y'} and w:send('end')") == "true" && until("over") && ask(s, "return over=='done' and #got==3 and got[1].n==1 and got[1].first.a[2]==2.5 and got[1].first.b=='\\0\\255' and math.type(got[2])=='integer' and got[3].x=='y' and not w:send(1) and not w:stop()") == "true", "일꾼과 값을 주고받는다: " + ask(s, "return over"));
    ask(s, "got,over={},nil worker.start('alone.lua',nil,hear)");
    { const bool ok = until("over") && ask(s, "return over=='done' and got[1]==true and got[2]=='by a worker' and got[3]==42 and got[4]==false and got[5]==true and got[6]:find('cannot be passed on')~=nil") == "true"; check(ok, "일꾼은 게임을 보지 못하고, 파일과 제 모듈은 쓴다: " + ask(s, "return json.encode(got)..tostring(over)")); }
    ask(s, "got,over={},nil worker.start('broken.lua',nil,hear)");
    { const bool ok = until("over") && ask(s, "return got[1]=='before' and over:find('broken.lua:3:',1,true)~=nil") == "true" && !s.off; check(ok, "일꾼의 오류는 어느 줄인지까지 알린다: " + ask(s, "return over")); }
    ask(s, "got,over={},nil w=worker.start('busy.lua',nil,hear)");
    check(until("got[1]") && ask(s, "return w:stop()") == "true" && until("over") && ask(s, "return over") == "stopped", "끝없이 도는 일꾼도 멈춘다");
    ask(s, "got,over={},nil worker.start('flood.lua',nil,function(v,why) if v then got[1]=(got[1] or 0)+#v else over=why end end)"), Sleep(300);
    const auto begun = lua::Clock::now();
    s.hear();
    const double once = std::chrono::duration<double, std::milli>(lua::Clock::now() - begun).count();
    check(once < 60 && until("over") && ask(s, "return got[1]==200<<20 and over=='done'") == "true", "쏟아 내도 게임은 기다리지 않고, 빠지는 것도 없다: " + std::to_string(once) + " ms");
    check(ask(s, "ends=0 got={} local function count(v) if v==nil then ends=ends+1 end end for i=1,4 do got[i]=worker.start('busy.lua',nil,count) end local a,why=worker.start('echo.lua',nil,count) for i=1,4 do got[i]:stop() end return why") == "too many workers" && until("ends==4"), "한꺼번에 넷까지");
    // 하나가 쉬지 않고 보내고 그것을 받는 데 오래 걸려도 다른 것의 답이 온다
    ask(s, "got,over={},nil w=worker.start('endless.lua',nil,function(v) if v then local t=client.time() while client.time()-t<25 do end end end) worker.start('echo.lua',5,function(v,why) if v==nil then over=why elseif v.first==5 then got[1]=v end end):send('end')");
    check(until("over") && ask(s, "return got[1]~=nil and over=='done' and w:stop() and not w:stop()") == "true", "바쁜 일꾼이 다른 일꾼을 막지 못한다");
    for (const auto begun = lua::Clock::now(); !s.hires.empty() && lua::Clock::now() - begun < std::chrono::seconds(5);) Sleep(1), s.hear();
    check(ask(s, "return pcall(worker.start,'none.lua',nil,hear) or pcall(worker.start,'../x.lua',nil,hear) or pcall(worker.start,'echo.lua',nil) or pcall(worker.start,'echo.lua',print,hear)") == "false", "worker.start 의 인자");
    if (reels.empty()) return;
    const auto cut = [&](const std::string& job) {
        ask(s, "got,over={},nil worker.start('cut.lua'," + job + ",hear)");
        return until("over") ? ask(s, "return tostring(got[#got])..' '..over") : "끝나지 않는다";
    };
    const std::string whole = cut("{from='Film',to='Same'}"), part = cut("{from='Film',to='Part',first=9.4,last=21.3}"), taken = cut("{from='Film',to='Part'}"), none = cut("{from='None',to='x'}");
    check(whole == "closed done" && part == "closed done" && taken == "name taken done" && none.find("no such recording") != none.npos, "녹화를 새로 쓴다: " + whole + " / " + part + " / " + taken + " / " + none);
    if (whole != "closed done" || part != "closed done") return;
    RecordingFile a(reels / "Film.eqr"), b(reels / "Same.eqr"), c(reels / "Part.eqr");
    const auto all = [](RecordingFile& f) { std::vector<Captured> out; for (std::size_t i = 0; i < f.chunks.size(); i++) for (auto& one : f.read(i)) out.push_back(std::move(one)); return out; };
    const auto x = all(a), y = all(b);
    bool same = x.size() == y.size();
    const int shift = same && !x.empty() ? a.chunks[0].ms : 0;
    for (std::size_t i = 0; same && i < x.size(); i++) same = x[i].state == y[i].state && x[i].packet.id == y[i].packet.id && (x[i].state == State::Tick ? std::abs(Reader(x[i].packet.body).i32() - shift - Reader(y[i].packet.body).i32()) <= 1 && x[i].packet.body[4] == y[i].packet.body[4] : x[i].packet.body == y[i].packet.body);
    check(same && a.head.game == b.head.game && a.head.server == b.head.server && a.head.date == b.head.date && std::abs(a.head.length() - b.head.length()) < .002 && a.head.packs.size() == b.head.packs.size(), "그대로 베끼면 같은 녹화다: " + std::to_string(x.size()) + " " + std::to_string(y.size()));
    check(std::abs(c.head.length() - 11.9) < .1 && fs::file_size(reels / "Part.eqr") < fs::file_size(reels / "Film.eqr"), "자른 녹화의 길이: " + std::to_string(c.head.length()));
    int parts = 0;
    for (const auto& e : fs::directory_iterator(reels)) parts += e.path().extension() == ".part";
    check(!parts, "쓰다 만 파일은 남지 않는다");
}

static void screening(Bench& pen) {  // pen: 채팅을 줄로 나눠 읽을 때 쓴다
    const fs::path home = kRoot / "screen", reels = home / "replays";
    Theatre t(home);
    const bool big = MC < 260400;
    std::vector<Captured> from = readCapture(big ? "build/capture.bin" : "build/world/synthetic.bin");
    const auto slip = [&](State state, int id, const Bytes& body) { Captured c; c.state = state, c.packet.id = id, c.packet.body = body, from.insert(from.begin() + (state == State::Play ? std::ptrdiff_t(from.size()) / 2 : 3), std::move(c)); };
    slip(State::Configuration, config::CODE_OF_CONDUCT, Writer().utf("rules").data), slip(State::Play, in_::DISCONNECT, Writer().u8(Nbt::String).u16(2).raw("no", 2).data);  // 남이 고친 파일: 우리가 적지 않는 것은 받지도 않는다
    slip(State::Play, in_::TRANSFER, Writer().utf("elsewhere.example").varint(1).varint(0).data), slip(State::Play, in_::SERVER_DATA, Writer().u8(Nbt::String).u16(2).raw("hi", 2).boolean(false).data);
    const Film f = film(from, big);
    press(reels / "Film.eqr", f.all, 100), press(reels / "Old.eqr", f.all, 100, 5);
    Film two, single;
    {  // 서버를 옮겨 다니고 (다시 설정하고 새로 들어간다) 받아 두지 않은 팩을 쓴 것
        std::vector<Captured> twice = readCapture("build/world/synthetic.bin");
        const std::vector<Captured> once = twice;
        Captured away;
        away.state = State::Play, away.packet.id = in_::START_CONFIGURATION;
        twice.push_back(away), twice.insert(twice.end(), once.begin(), once.end());
        two = film(twice, false), single = film(once, false);
        const auto stored = [&](std::uint8_t id, const std::string& mark) {
            const std::string body = zip({{"pack.mcmeta", R"({"pack":{"description":"x","min_format":97,"max_format":97}})"}, {"assets/a/mark.txt", mark}}), hash = sha1Hex({body.begin(), body.end()});
            put(ServerPacks::place(home, Uuid{id}, hash), body);
            return hash;
        };
        struct Got { std::uint8_t id; std::string hash; bool all; };  // all: 녹화한 사람이 다 받았다
        const auto pushed = [&](Film& to, int tick, const std::vector<Got>& packs) {  // 이 틱의 바로 앞에
            auto at = std::find_if(to.all.begin(), to.all.end(), [&](const Captured& c) { return c.state == State::Tick && c.packet.id == tick; });
            for (const Got& one : packs) {
                Captured c;
                c.state = State::Play, c.packet.id = in_::RESOURCE_PACK_PUSH, c.packet.body = Writer().uuid(Uuid{one.id}).utf("").utf(one.id == 7 ? "" : one.hash).boolean(true).boolean(false).data, at = to.all.insert(at, c) + 1;
                c.state = State::Own, c.packet.id = Own::Pack, c.packet.body = Writer().uuid(Uuid{one.id}).utf(one.hash).data;
                if (one.all) at = to.all.insert(at, c) + 1;
            }
        };
        const std::string a = stored(6, "A"), b = stored(7, "B");  // B 의 해시는 서버가 주지 않았다
        put(ServerPacks::place(home, Uuid{8}, std::string(40, 'b')), "broken");
        pushed(two, 640, {{9, std::string(40, 'a'), true}});
        pushed(single, 300, {{9, std::string(40, 'a'), true}, {5, std::string(40, 'd'), false}, {6, a, true}, {7, b, true}, {8, std::string(40, 'b'), true}});
        pushed(single, 500, {{6, a, true}});  // A 를 다시 보내 맨 위로 올린다
        press(reels / "Packs.eqr", single.all, 100);
        press(reels / "Two.eqr", two.all, 100);
        const auto leaving = std::find_if(two.all.begin(), two.all.end(), [](const Captured& c) { return c.state == State::Play && c.packet.id == in_::START_CONFIGURATION; });
        press(reels / "Left.eqr", {two.all.begin(), leaving + 30}, 100);  // 옮기는 도중에 끝났다
    }
    const std::string whole = slurp(reels / "Film.eqr");
    put(reels / "Cut.eqr", whole.substr(0, whole.size() * 3 / 5));
    for (const char* name : {"Bad.eqr", "Start.eqr", "Hurt.eqr"}) {  // 차례표는 멀쩡한데 첫 덩어리, 시작 표시가 든 덩어리, 가운데 덩어리가 깨졌다
        std::string bad = whole;
        RecordingFile in(reels / "Film.eqr");
        std::size_t which = name[0] == 'H' ? in.chunks.size() * 2 / 3 : 0;
        const auto begins = [&] { for (const Captured& c : in.read(which)) if (c.state == State::Own && c.packet.id == Own::Start) return true; return false; };
        if (name[0] == 'S') while (!begins()) which++;
        check(name[0] != 'S' || which > 0, "시작 표시는 첫 덩어리에 있지 않다");
        const auto at = std::size_t(in.chunks[which].at) + 28 + 40;
        for (int i = 0; i < 16; i++) bad[at + std::size_t(i)] ^= 0x55;
        put(reels / name, bad);
    }
    put(home / "servers.dat", "not really a list"), put(home / "command_history.txt", "/one\n"), put(home / "options.txt", "lang:en_us\n");
    const auto files = folder(home);
    const auto says = [&](Play& on, char32_t letter) {  // 이 글자가 마흔 개 이어진 줄이 채팅에 몇인가
        Hud& hud = on.view.hud.hud;
        hud.prepareChat(pen.g, pen.in);
        int n = 0;
        for (int row = 0; const StyledText* line = hud.visibleChatLine(row); row++) for (const StyledRun& part : *line) n += part.text.find(std::u32string(40, letter)) != part.text.npos;
        return n;
    };
    const int calls = httpRequests, lines = Connection::opened;

    {  // 다른 버전과 없는 것
        auto old = t.open(reels / "Old.eqr"), none = t.open(reels / "None.eqr");
        t.until(*old), t.until(*none);
        const auto why = [&](const Play& p) { return p.ending ? plainText(p.ending->reason, t.words) : std::string("-"); };
        check(why(*old).find("made with Minecraft 1.0") != std::string::npos && why(*none).find("could not be read") != std::string::npos && !old->joined(), "다시 보기: 다른 버전과 없는 녹화는 까닭을 말하고 끝난다: " + why(*old) + " / " + why(*none));
    }
    auto p = t.open(reels / "Film.eqr");
    const auto since = lua::Clock::now();
    const auto ms = [](const auto& from) { return std::chrono::duration<double, std::milli>(lua::Clock::now() - from).count(); };
    const int frames = t.until(*p);
    const double opening = ms(since);
    if (p->ending) return check(false, "다시 보기: 열지 못함: " + plainText(p->ending->reason, t.words));
    const Entity* self = p->view.game.entities.find(p->view.game.playerId);
    check(self && self->pos == Double3{13.5, 80, 8.5} && self->old == self->pos && self->yRot == 100 && std::abs(p->view.game.camera(.3f).position[1] - 81.62) < 1e-4, "다시 보기: 켠 때에 그 자리에 서 있다");
    check(p->view.play.inventory.cooldownTicks(newItemStack("minecraft:ender_pearl")).first == 0 && p->view.play.destroying() == false, "다시 보기: 켜기 전에 끝난 쿨다운은 없다");
    check(p->arrived() && !p->reel.goal && p->reel.time == 0 && std::abs(p->reel.length - (f.ticks - 100) * .05) < .1, "다시 보기: 켠 때에서 시작한다. 길이 " + std::to_string(p->reel.length));

    const auto kitOf = [](Play& on) {
        lua::Script* found = nullptr;
        for (const auto& g : on.view.hud.hud.guests) if (auto* v = dynamic_cast<lua::View*>(g.get()); v && v->on.package.addon.id == std::string("kit")) found = v->on.script.get();
        return found;
    };
    lua::Script* kit = kitOf(*p);
    struct Stage final : addons::TabHost {
        std::vector<addons::Tab> all;
        addons::Reel* on = nullptr;
        std::string watched;
        std::vector<addons::Tab> list() override { return all; }
        int open(const std::string&, Own) override { return 0; }
        bool show(int) override { return false; }
        bool close(int) override { return false; }
        bool say(int, const std::string&) override { return false; }
        bool volume(int, double) override { return false; }
        bool rename(int, const std::string&) override { return false; }
        bool move(int, int) override { return false; }
        bool reconnect(int, bool, bool) override { return false; }
        std::string picture(int, const addons::TabPicture&) override { return {}; }
        void bar(bool) override {}
        int watch(const std::string& name) override { return watched = name, 4; }
        addons::Reel* reel(int id) override { return id == 4 ? on : nullptr; }
    } stage;
    auto* const had = std::exchange(addons::TabHost::now, &stage);
    stage.all = {{1, 0, true, "playing", "live", "one:1", {}}};
    t.turn(*p);
    check(ask(*kit, "ticks,rejoined,moved=0,0,0 client.on('tick',function() ticks=ticks+1 end) client.on('join',function() rejoined=rejoined+1 end) client.on('dimension',function() moved=moved+1 end) return pcall(replay.open,'Film')") == "false", "replay.open 은 키나 클릭에서만");
    kit->inKey = true;
    check(ask(*kit, "local a,b=replay.open('Old') local c,d=replay.open('None') return tostring(a)..b..tostring(c)..d..tostring(pcall(replay.open,'../x'))") == "nilmade with Minecraft 1.0nilno such recordingfalse" && stage.watched.empty(), "replay.open: 거절과 까닭");
    addons::Reel waiting;
    stage.on = &waiting;
    check(ask(*kit, "s=replay.open('Film') s:speed(0) s:time(10) return s.id==4 and s.replay and s.name=='Film'") == "true" && stage.watched == "Film" && waiting.speed == 0 && waiting.goal == 10. && waiting.length > 20, "replay.open: 바로 이어서 시킨 것도 받는다");
    stage.all.push_back({4, 0, true, "playing", "Film", "", {}, 0, true}), stage.on = &p->reel;
    check(ask(*kit, "local a,b=replay.open('Film') return a==nil and b") == "a recording is open already" && ask(*kit, "return sessions.get(4).replay and sessions.get(1).replay==nil and s:length()>20 and s:speed()==1 and sessions.time(1)==nil and sessions.speed(1,2)==nil and sessions.length(1)==nil") == "true", "다시 보는 세션은 하나이고 목록에서 가려진다");
    kit->inKey = false;
    // 켠 바로 다음에 온 말은 흐르기 시작해야 들린다. 처음으로 돌아가면 다시 켠 때다
    ask(*kit, "s:speed(1) first='' client.on('chat',function(text) if text=='line 100' then first=first..'!' end end)");
    const auto back = [&] { ask(*kit, "s:time(0)"), t.until(*p), ask(*kit, "first=first..'0'"); return digest(*p); };
    const std::string opened = back();
    t.turn(*p, 20);
    const bool same = back() == opened && p->reel.time == 0;
    t.turn(*p, 20);
    check(same && ask(*kit, "return first") == "0!0!", "다시 보기: 켠 때는 켜기 전의 것까지만이다: " + ask(*kit, "return first"));
    check(ask(*kit, "return pcall(s.speed,s,17) or pcall(s.speed,s,-1) or pcall(s.time,s,-1) or pcall(s.time,s,'x')") == "false", "시계의 인자 검사");

    // 영상으로: 인자, 장마다의 시각. 본체의 주 순환(film.cpp) 대신 여기서 한 장씩 부른다
    {
        const auto film = [&] { return p->reel.film; };
        check(ask(*kit, "return pcall(s.export,s,{file='x',frames=1})") == "false", "키를 누른 동안에만 찍는다");
        kit->inKey = true;
        check(ask(*kit, "local function no(t) return not pcall(s.export,s,t) end return no{} and no{file='x'} and no{file='../x',frames=1} and no{file='a/b',frames=1} and no{file='x',frames=0} and no{file='x',frames=1,width=101} and no{file='x',frames=1,fps=0} and no{file='x',frames=1,frame=3}") == "true" && !film(), "영상의 인자 검사");
        check(ask(*kit, "local a,b=sessions.get(1):export{file='x',frames=1} return a==nil and b") == "not playing a recording", "서버와 이어진 세션은 찍지 못한다");
        ask(*kit, "s:speed(0) s:time(2) seen={} job=s:export{file='clip',frames=3,fps=50,width=640,height=360,hud=true,frame=function(i) seen[#seen+1]=i camera.place(i,90,0,10*i,0) return ({2.5,2.52,4.9})[i] end}");
        const auto order = film();
        check(order && order->frames == 3 && order->fps == 50 && order->width == 640 && order->hud && order->bitrate == 2 && order->file == home / "replays/video/clip.mp4" && ask(*kit, "local a,b=s:export{file='y',frames=1} return b..job:state()") == "already exportingexporting", "영상을 시킨다");
        t.until(*p);
        bool right = order != nullptr;
        for (int i = 0; order && i < 3; i++) {
            right &= order->frame(i + 1, order->at), order->there = false;
            for (int n = 0; n < 2000 && (n == 0 || p->reel.goal || !order->there); n++) t.turn(*p, 0);
            right &= std::abs(p->reel.time - std::array{2.5, 2.52, 4.9}[std::size_t(i)]) < 1e-6;
            order->done++;
        }
        check(right && ask(*kit, "return #seen==3 and seen[3]==3 and job:progress()==3 and (camera.pos())==3") == "true", "장마다 정한 시각과 카메라: " + std::to_string(p->reel.time) + " " + ask(*kit, "return #seen,job:progress()") + " " + ask(*kit, "return camera.pos()"));
        check(ask(*kit, "return job:cancel() and job:state()=='cancelled' and not job:cancel()") == "true" && order && order->cancel, "영상을 그만둔다");
        t.turn(*p, 0);
        check(!film(), "그만둔 것은 놓는다");
        ask(*kit, "job=s:export{file='clip',frames=9,frame=function() error('x') end}");
        std::optional<double> none;
        check(film() && !film()->frame(1, none) && !none, "frame 이 잘못되면 그만두게 한다"), kit->errors = 0;
        if (film()) film()->cancel = true;
        t.turn(*p, 0), put(reels / "video/there.mp4", "x");
        check(ask(*kit, "local a,b=s:export{file='there',frames=1} return a==nil and b") == "name taken", "있는 영상은 덮지 않는다");
        ask(*kit, "camera.place(nil) s:speed(1) s:time(0)"), t.until(*p);
        kit->inKey = false, fs::remove_all(reels / "video");
    }

    // 멈춤: 세계는 서고 애드온은 돈다. 기록된 내가 죽어 있어도 카메라를 놓을 수 있다
    const auto run = [&](int frames_, int step) { for (int i = 0; i < frames_; i++) t.turn(*p, step); };
    ask(*kit, "s:speed(0) ticks=0"), t.turn(*p, 1);
    const std::string still = digest(*p);
    const double stopped = p->reel.time;
    ask(*kit, "ticks=0"), run(40, 50);
    check(digest(*p) == still && p->reel.time == stopped && std::abs(std::atoi(ask(*kit, "return ticks").c_str()) - 40) <= 1, "멈춤: 세계는 그대로이고 애드온의 틱은 초당 20번: " + ask(*kit, "return ticks"));
    ask(*kit, "s:speed(.25)"), run(80, 50);
    const double slow = p->reel.time - stopped;
    ask(*kit, "ticks=0 s:speed(8)"), run(60, 16);
    const double fast = p->reel.time - stopped - slow;
    check(std::abs(slow - 1) < .02 && std::abs(fast - 7.68) < .02 && std::abs(std::atoi(ask(*kit, "return ticks").c_str()) - 19) <= 1, "0.25배와 8배: " + std::to_string(slow) + " " + std::to_string(fast) + ", 애드온의 틱 " + ask(*kit, "return ticks"));
    ask(*kit, "s:speed(1)");
    // 이어서 본 것
    const double marks[] = {9.4, 14, 21.3, 28};  // 두 번째는 죽어 있는 때 근처
    std::vector<std::string> straight;
    ask(*kit, "heard='' client.on('chat',function(text,info) heard=heard..text..(info.trust or '')..';' end) s:time(0)"), t.until(*p);
    for (const double at : marks) {
        t.to(*p, at);
        straight.push_back(digest(*p));
        if (at == marks[0]) {
            const bool mining = p->view.play.destroying(), using_ = p->view.play.usingItem();
            p->view.play.stopDestroy(p->view.ui.host.send);
#if MC >= 260400
            p->view.play.cancelUse(p->view.ui.host.send);
#endif
            check(mining && using_ && p->view.play.destroying() && p->view.play.usingItem(), "보는 사람이 일시 정지하거나 탭을 바꿔도 녹화한 사람의 손은 그대로다");
            check(p->view.game.health == 0 && ask(*kit, "camera.place(100,90,100,10,20) return camera.placed()") == "true", "죽은 때에도 카메라를 놓는다: " + std::to_string(p->view.game.health));
            run(10, 50);
            const auto& place = p->view.game.tweaks.place;
            check(ask(*kit, "return camera.placed()") == "true" && place && place->to.position[0] == 100, "카메라가 돌아오지 않는다");
            // 세계가 멈춰 있어도 놓아 둔 카메라는 실제 틱 사이를 잇는다
            p->view.reel->steady = Sight::Timing(t.clock);
            ask(*kit, "s:speed(0)"), t.turn(*p, 50), t.turn(*p, 50), p->view.hud.firstPerson = true, t.turn(*p, 50), ask(*kit, "camera.place(110,90,100)");
            const double held = p->reel.time;
            std::vector<double> path;
            for (int i = 0; i < 3; i++) t.clock += 5, p->view.timing().advance(t.clock), p->view.frameTime(), path.push_back(place ? place->to.position[0] : 0);
            check(std::abs(path[1] - path[0] - 1) < .01 && std::abs(path[2] - path[1] - 1) < .01 && path[0] > 100 && path[2] < 110 && p->reel.time == held && !p->view.hud.firstPerson, "멈춘 동안의 카메라: " + std::to_string(path[0]) + " " + std::to_string(path[1]) + " " + std::to_string(path[2]));
            ask(*kit, "s:time(9.4) s:speed(1) camera.place(nil)"), t.until(*p);
            check(digest(*p) == straight[0], "조금 뒤로 와도 그때와 같다");
        }
    }
    check(!p->ending && ask(*kit, "return rejoined") == "0" && std::set<std::string>(straight.begin(), straight.end()).size() == straight.size(), "이어서 보기: 견줄 때마다 세계가 다르다\n   " + straight[0] + "\n   " + straight[1]);
    check(ask(*kit, "local a,b=heard:find('<Tester> signed 200not_secure',1,true),heard:find('<Tester> signed 210not_secure',1,true) return a and b and heard:find('line 600',1,true) and true") == "true", "채팅: 앞이 빠진 번호부터 받고, 가리키는 서명이 없는 말은 확인하지 못한 것으로 보인다: " + ask(*kit, "return heard"));
    ask(*kit, "heard=''");
    // 건너뛴 것과 뒤로 간 것
    struct Trip { double from, to; double cost; int frames; };
    std::vector<Trip> trips;
    const auto seek = [&](int i) {
        const double from = p->reel.time;
        const auto begun = lua::Clock::now();
        ask(*kit, "s:time(" + std::to_string(marks[i]) + ")");
        const std::string there = ask(*kit, "local now,to=s:time() return to");
        const int n = t.until(*p);
        trips.push_back({from, marks[i], ms(begun), n});
        const std::string now = digest(*p);
        check(there != "nil" && std::abs(p->reel.time - marks[i]) < 1e-6 && ask(*kit, "local now,to=s:time() return to") == "nil" && now == straight[std::size_t(i)], "옮긴 곳이 이어서 본 것과 같다 " + std::to_string(from) + " -> " + std::to_string(marks[i]) + "\n   " + now + "\n   " + straight[std::size_t(i)]);
    };
    for (const int i : {0, 2, 1, 3, 0, 3, 2}) seek(i);
    check(ask(*kit, "return heard") == "", "건너뛰는 동안 지나간 말은 애드온에 들리지 않는다: " + ask(*kit, "return heard"));
    ask(*kit, "s:speed(0)");
    seek(1), run(5, 50);
    check(digest(*p) == straight[1], "멈춘 채로 옮겨도 멈춰 있다");
    const auto begun = lua::Clock::now();
    ask(*kit, "s:speed(1) s:time(s:length())"), t.until(*p);
    const double rush = ms(begun);
    self = p->view.game.entities.find(p->view.game.playerId);
    check(self && std::abs(self->pos[0] - (8.5 + f.ticks * .05)) < 1e-9 && p->view.play.attackTicks() == f.ticks - 100, "끝으로 가면 마지막 틱까지 돈다: " + std::to_string(self ? self->pos[0] : 0));
    run(10, 50);
    check(p->reel.time == p->reel.length && !p->ending, "끝에서 멈춰 기다린다");
    // 창을 내려 그리지 않는 동안 쌓인 것은 한꺼번에 흐르지 않는다
    ask(*kit, "s:time(0)"), t.until(*p), ask(*kit, "s:speed(1)");
    for (int i = 0; i < 100; i++) t.clock += 100, p->receive(.01);
    check(p->reel.time > 9.9 && p->view.frameTime().delta <= 10, "최소화했다 돌아올 때");
    std::printf("다시 보기: %.1f초, %d틱, %.1f MB. 여는 데 %.0f ms (%d프레임), 끝까지 몰아가기 %.0f ms, 가장 오래 걸린 프레임 %.0f ms\n", p->reel.length, f.ticks, double(whole.size()) / 1e6, opening, frames, rush, t.worst);
    for (const Trip& one : trips) std::printf("   %.1f -> %.1f초: %.0f ms, %d프레임\n", one.from, one.to, one.cost, one.frames);
    workers(*kit, reels);
    // 애드온이 시켜도 나가지 않는다. 디스크도 그대로다
    check(ask(*kit, "chat.send('hello') net.send('a:b','x') return rejoined==0 and moved") != "false" && ask(*kit, "player.look(0,0) input.press('attack') return true") == "true", "다시 보는 동안 시킨 것");
    run(5, 50);
    // 옮기는 도중에 닫는다
    const double slice = std::exchange(Replay::slice, 0);  // 한 프레임에 하나씩만
    ask(*kit, "s:time(s:length()*.8)"), t.turn(*p, 16);
    check(p->reel.goal.has_value(), "옮기는 중이다");
    Replay::slice = slice;
    stage.on = nullptr;
    ask(*kit, "left='' client.on('leave',function(i) left=left..i.kind return {reconnect=5} end)");
    p->leave(), t.turn(*p, 16);
    check(p->ending && p->ending->asked && !p->finish().delay() && ask(*kit, "return left") == "left", "옮기는 도중에 나간다. 다시 이으려 하지 않는다: " + ask(*kit, "return left"));
    p.reset();
    if (fs::exists(reels / "Part.eqr")) {
        auto part = t.open(reels / "Part.eqr");
        t.until(*part);
        const std::string opened = digest(*part);
        t.to(*part, part->reel.length);  // 21.3초 앞의 마지막 틱까지다
        check(!part->ending && opened == straight[0] && digest(*part) == straight[2], "자른 녹화의 처음과 끝은 원본의 그때와 같다\n   " + opened + "\n   " + straight[0]);
        part.reset();
        for (const char* name : {"Part.eqr", "Same.eqr"}) fs::remove(reels / name);
        fs::remove_all(home / "addons-data");
    }
    for (int i = 0; i < 3; i++) { auto q = t.open(reels / "Film.eqr"); for (int k = 0; k < i; k++) t.turn(*q, 16); }  // 여는 도중에도
    {  // 잘린 것
        auto cut = t.open(reels / "Cut.eqr");
        t.until(*cut);
        const double length = cut->reel.length;
        cut->reel.goal = length * .9, t.until(*cut), cut->reel.speed = 16;
        for (int i = 0; i < 200 && cut->reel.time < length; i++) t.turn(*cut, 50);
        check(!cut->ending && length > 5 && length < (f.ticks - 100) * .05 && std::abs(cut->reel.time - length) < 1e-6, "잘린 녹화는 온전한 데까지 본다: " + std::to_string(length));
    }
    {  // 옮겨 간 서버를 넘나든다. 처음부터 다시 설정해야 하는 길이다
        auto p2 = t.open(reels / "Two.eqr");
        t.until(*p2);
        lua::Script* on = kitOf(*p2);
        ask(*on, "rejoined=0");
        std::vector<std::string> plain;
        const double at[] = {3, 12, 24, 29};
        for (const double to : at) {
            t.to(*p2, to), plain.push_back(digest(*p2));
        }
        const int told = says(*p2, U'a');
        for (const int i : {0, 2, 1, 3, 0, 3}) {
            p2->reel.goal = at[i], t.until(*p2), t.turn(*p2, 0);
            check(digest(*p2) == plain[std::size_t(i)] && p2->arrived() && !p2->view.reel->veiled, "서버를 옮긴 녹화에서 옮긴 곳 " + std::to_string(at[i]) + "\n   " + digest(*p2) + "\n   " + plain[std::size_t(i)]);
        }
        check(!p2->ending && told == 1 && ask(*on, "return rejoined") == "0", "없는 팩은 채팅에 한 번 알린다: " + std::to_string(told));
        // 서버를 옮기는 동안에도 한 프레임의 몫만 한다. 월드가 없는 채로 프레임이 지나가도 끝은 같다
        for (const bool seeking : {true, false}) {
            p2->reel.goal = (two.away - 100) * .05 - .2, t.until(*p2);
            if (seeking) p2->reel.goal = at[3];
            else p2->reel.speed = 1;
            const double most = std::exchange(Replay::slice, 0);
            int without = 0;
            for (int i = 0; i < 20000 && without < 5 && !p2->ending; i++) t.turn(*p2, 20), without += !p2->joined();
            Replay::slice = most;
            seeking ? void(t.until(*p2)) : t.to(*p2, at[3]);
            check(without == 5 && digest(*p2) == plain[3], std::string("서버를 옮기는 동안의 프레임 ") + (seeking ? "(옮겨 가기) " : "(이어서 보기) ") + std::to_string(without) + "\n   " + digest(*p2) + "\n   " + plain[3]);
        }
        // 새 월드를 불러오는 동안에는 옛 몸의 자리에 있지 않다
        const auto place = [&](int tick) { p2->reel.goal = (tick - 100) * .05 + .02, t.until(*p2); const Entity* me = p2->view.game.entities.find(p2->view.game.playerId); return me ? me->pos : Double3{}; };
        const Double3 before = place(two.away - 2), loading = place(two.away + 30), after = place(two.away + 45);
        check(before[1] == 80 && loading != before && loading[1] != 80 && std::abs(after[0] - (8.5 + (two.away + 45) * .05)) < .11, "불러오는 동안의 자리: " + std::to_string(before[0]) + " " + std::to_string(loading[0]) + "," + std::to_string(loading[1]) + " " + std::to_string(after[0]));
    }
    {  // 옮기는 도중에 끝난 녹화는 옮기기 앞까지, 가운데가 깨진 것은 거기까지 본다. 처음부터 깨졌으면 말하고 끝난다
        auto left = t.open(reels / "Left.eqr"), hurt = t.open(reels / "Hurt.eqr"), broken = t.open(reels / "Bad.eqr"), headless = t.open(reels / "Start.eqr");
        t.until(*left), t.until(*hurt), t.until(*broken), t.until(*headless);
        const double whole_ = left->reel.length, most = hurt->reel.length;
        left->reel.goal = whole_, t.until(*left), hurt->reel.speed = 16, t.to(*hurt, most * .5);
        hurt->reel.goal = most, t.until(*hurt);
        check(!left->ending && left->joined() && left->reel.time == left->reel.length && left->reel.length < whole_ && left->reel.length > whole_ - 2, "서버를 옮기는 도중에 끝난 녹화: " + std::to_string(left->reel.time) + "/" + std::to_string(left->reel.length) + "/" + std::to_string(whole_) + (left->ending ? " " + plainText(left->ending->reason, t.words) : left->joined() ? "" : " 세계가 없다"));
        check(!hurt->ending && hurt->joined() && hurt->reel.time == hurt->reel.length && hurt->reel.length < most * .8 && hurt->reel.length > 5, "가운데가 깨진 녹화의 길이는 거기까지다: " + std::to_string(hurt->reel.length) + "/" + std::to_string(most));
        check(broken->ending && plainText(broken->ending->reason, t.words).find("could not be read") != std::string::npos, "처음부터 깨진 녹화는 접속 화면에 남지 않는다");
        check(headless->ending && plainText(headless->ending->reason, t.words).find("could not be read") != std::string::npos, "시작 표시까지 읽히지 않는 녹화도 거절한다");
    }
    {  // 세계가 생기기 전에도 한 프레임의 몫만 한다
        const double most = std::exchange(Replay::slice, 0);
        auto bit = t.open(reels / "Film.eqr");
        t.turn(*bit), Sleep(300);
        for (int i = 0; i < 10; i++) t.turn(*bit), Sleep(1);
        check(bit->session && !bit->joined() && !bit->ending, "여는 동안에도 프레임을 붙잡지 않는다");
        Replay::slice = most, t.until(*bit);
        check(bit->arrived(), "나눠 열어도 열린다");
    }
    {  // 받아 둔 팩: 로비에서 읽는 동안 시계는 켠 때에 서 있다. 하나가 깨져도 나머지는 쓰고, 차례도 서버가 보낸 대로다
        auto host = t.open(reels / "None.eqr");
        std::string worn;
        host->view.ui.applyPacks = [&](const ServerPacks::List& all) { worn.clear(); for (const auto& one : all) worn += one ? one->read("assets/a/mark.txt").value_or("?") : "-"; };
        t.options.pauseOnLostFocus = false, t.stage = &host->view.ui;
        auto q = t.open(reels / "Packs.eqr");
        t.until(*q);
        for (int i = 0; i < 20; i++) t.turn(*q);
        check(q->arrived() && q->reel.time == 0 && worn.empty(), "로비에 있는 동안 시계가 가지 않는다: " + std::to_string(q->reel.time));
        std::string seen;
        for (const double at : {15., 25., 15.}) q->reel.goal = at, t.until(*q), seen += worn + " " + std::to_string(says(*q, U'a')) + std::to_string(says(*q, U'b')) + std::to_string(says(*q, U'd')) + " ";
        check(seen == "AB 110 BA 110 AB 000 ", "받아 둔 팩의 차례와 못 쓰는 팩: " + seen);  // 뒤로 가면 채팅은 비고 두 번 알리지 않는다
        t.stage = nullptr, q->stage = &q->view.ui;
        const double stood = q->reel.time;
        t.turn(*q, 50);
        check(std::abs(q->reel.time - stood - .05) < 1e-6, "들어오면 거기서부터 흐른다");
    }
    check(httpRequests == calls && Connection::opened == lines, "다시 보는 동안 나간 연결이 없다");
    check(folder(home) == files, "다시 보는 동안 디스크의 것이 바이트까지 그대로다 (servers.dat, 기록, 녹화)");
    addons::TabHost::now = had;
}

static void all(bool quick = false) {
    Bench w(true);
    w.place.home = kRoot / "record";
    fs::create_directories(w.place.home);
    w.feed.hud.guests = addons::chat(w.place);
    addons::Link link(w.bridge());
    link.event(addons::Join), link.tick();
    session(w, w.script("kit")), limits(w, w.script("kit")), again(w, w.script("kit")), captured(w), crashed();
    link.event(addons::Leave);
    addons::reload();
    check(!addons::Controls::record && !addons::Controls::again, "replay: 다시 읽거나 끄면 다음 접속은 적지 않는다");
    w.feed.hud.guests.clear();
    if (quick) return;
    screening(w);
    addons::reload();
}

}  // namespace replays

// 스크립트에 보이는 모든 이름을 적는다. 안내서와 견주는 데 쓴다 (dev/tools/lua_defs.py)
static void names(const fs::path& to) {
    fs::remove_all(kRoot), game();
    put(kRoot / "names/all/addon.json", manifest("all")), put(kRoot / "names/all/main.lua", "");
    addons::load(kRoot / "names", {});
    Bench w;
    w.feed.hud.guests = addons::chat(w.place);
    lua::Script& s = w.script("all");
    std::string out = ask(s, R"lua(
        local skip, all = {string = 1, table = 1, math = 1, utf8 = 1, coroutine = 1, _G = 1}, {}
        for lib, t in pairs(_G) do
          if type(t) == "table" and not skip[lib] then for name in pairs(t) do all[#all + 1] = lib .. "." .. name end end
        end
        all[#all + 1] = "setting"
        return table.concat(all, "\n")
    )lua");
    static const std::pair<const char*, const char*> kinds[] = {{"equilient.g", "Canvas"}, {"equilient.w", "WorldCanvas"}, {"equilient.screen", "ScreenPage"}, {"equilient.widget", "Widget"}, {"equilient.piece", "Widget"},
                                                                {"equilient.line", "ChatLine"}, {"equilient.row", "ChatRow"}, {"equilient.film", "VideoJob"}, {"equilient.shot", "Screenshot"},
                                                                {"equilient.picture", "Picture"}, {"equilient.video", "Video"}, {"equilient.bar", "Bar"}, {"equilient.sound", "Sound"}, {"equilient.blocks", "BlockGroup"}, {"equilient.recording", "Recording"}, {"equilient.worker", "Worker"}};
    for (const auto& [type, shown] : kinds) check(s.call([&, type = type, shown = shown](lua_State* l) {
        if (luaL_getmetatable(l, type) != LUA_TTABLE) luaL_error(l, "%s", type);
        lua_getfield(l, -1, "__index");
        for (lua_pushnil(l); lua_next(l, -2); lua_pop(l, 1)) out += std::string("\n") + shown + ":" + lua_tostring(l, -2);
    }), std::string("물건의 함수: ") + type);
    {  // 일꾼에게만 있는 것
        lua::Hire hire;
        lua::Running own(s.owner.package, true);
        lua::Script inside(own, s.owner.package.open(), hire);
        out += "\n" + ask(inside, "local all={} for _,lib in ipairs{'worker','replay','file','json','bytes','crypto'} do for name in pairs(_G[lib]) do all[#all+1]=lib..'.'..name end end return table.concat(all,'\\n')");
        for (const auto& [type, shown] : {std::pair{"equilient.recording_reader", "RecordingReader"}, {"equilient.recording_writer", "RecordingWriter"}}) check(inside.call([&, type = type, shown = shown](lua_State* l) {
            if (luaL_getmetatable(l, type) != LUA_TTABLE) luaL_error(l, "%s", type);
            lua_getfield(l, -1, "__index");
            for (lua_pushnil(l); lua_next(l, -2); lua_pop(l, 1)) out += std::string("\n") + shown + ":" + lua_tostring(l, -2);
        }), std::string("물건의 함수: ") + type);
    }
    for (const char* e : lua::kEvents) if (e) out += std::string("\non ") + e;
    std::ofstream file(to, std::ios::binary);
    file << out;
    check(bool(file.flush()), "이름을 적은 파일");
}

int main(int argc, char** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    SetDllDirectoryW((project/"dev/natives").c_str());
    kRoot = project / kRoot;
    if constexpr (MC >= 260400) if (fs::exists(project/"versions/26.4/data")) fs::current_path(project/"versions/26.4");
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    kRoot += L"_" + fs::path(self).parent_path().filename().wstring();
    if (argc > 1 && std::string(argv[1]) == "--workers") {  // 일꾼만 빨리
        fs::remove_all(kRoot);
        put(kRoot / "names/all/addon.json", manifest("all")), put(kRoot / "names/all/main.lua", ""), hired(kRoot / "names/all");
        addons::load(kRoot / "names", {});
        Bench w;
        w.feed.hud.guests = addons::chat(w.place);
        fs::create_directories(w.place.home), replays::workers(w.script("all"), {});
        return std::printf("%d/%d\n", count - bad, count), bad ? 1 : 0;
    }
    if (argc > 1 && !std::strcmp(argv[1], "--skin")) return skinSwap(), std::printf("%d/%d\n", count - bad, count), bad != 0;
    if (argc > 1 && std::string(argv[1]) == "--widgets") {  // 게임 화면의 위젯만 빨리
        fs::remove_all(kRoot);
        put(kRoot / "names/kit/addon.json", manifest("kit")), put(kRoot / "names/kit/main.lua", "");
        addons::load(kRoot / "names", {});
        Bench w;
        Desktop d(w);
        w.feed.hud.guests = addons::chat(w.place);
        addons::Link link(w.bridge());
        link.event(addons::Join), link.tick(), gameWidgets(d, w.script("kit"));
        return std::printf("%d/%d\n", count - bad, count), bad ? 1 : 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--recordings") {  // 녹화만 빨리
        fs::remove_all(kRoot);
        put(kRoot / "names/kit/addon.json", manifest("kit")), put(kRoot / "names/kit/main.lua", "");
        addons::load(kRoot / "names", {}), replays::all(true);
        return std::printf("%d/%d\n", count - bad, count), bad ? 1 : 0;
    }
    if (argc > 2 && std::string(argv[1]) == "--names") return names(argv[2]), bad ? 1 : 0;
    if (argc > 1 && std::string(argv[1]) == "--crash") return replays::crash(kRoot / "crash"), 1;
    if (argc > 1) {  // 딸린 프로세스: 덫 하나
        only = std::atoi(argv[1]), kRoot /= "trap";
        fs::remove_all(kRoot), game();
        return bad ? 1 : 0;
    }
    fs::remove_all(kRoot);
    empty(), packages(), launcher(), game(), expanded(), roundTwo(), original(), roundThree(), skinSwap(), port(), roundFour(), moreInterfaces(), replays::all(), resourcePacks(), newExamples(), traps();
    std::printf("%d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("verify_loader: %s\n", e.what());
    return 1;
}
