// 빌드 없이 넣는 애드온 (src/addons/lua): 꾸러미와 addon.json, 켜고 끄기, 키와 설정, 가두기, 시간과 메모리의 한도, Lua 에 내준 것 모두
// 창 없이 build/loader_check 안에서 해 본다. 예제(examples/addons)도 읽어 돌려 본다
#include "../skins.h"
#include "../third_person.h"
#include "../addons/addons.h"
#include "../menu_screens.h"
#include "../sound.h"
#include "../particles.h"
#include "../addons/lua/script.h"
#include "../block_models.h"
#include "../chat_screen.h"
#include "../container_screen.h"
#include "../dialog_screen.h"
#include "../widgets.h"
#include "../gen/packet_ids.h"
#include "../game.h"
#include "../hud_feed.h"
#include "../instances.h"
#include "../interaction.h"
#include "../item_codec.h"
#include "../item_tooltip.h"
#include "../physics.h"
#include "../mesher.h"
#include "../options.h"
#include "../pack.h"
#include "../player.h"
#include "../screen.h"
#include "../session.h"
#include "../version.h"
#include "../option_screens.h"
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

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
    put(at / ".hidden/addon.json", "{");
    put(at / "notes.txt", "x");
    put(at / "plain/readme.txt", "x");
    const std::string tooNew = "addon.json: needs a newer Equilient (api " + std::to_string(lua::kApi + 1) + ")";
    const std::pair<const char*, const char*> kWant[] = {
        {"a_notjson", "addon.json: not valid JSON"}, {"b_noapi", "addon.json: \"api\" is missing"}, {"c_newapi", tooNew.c_str()},
        {"d_badid", "addon.json: \"id\" must be 1 to 32"}, {"e_device", "addon.json: \"id\" must be"}, {"f_noname", "addon.json: \"name\" is missing"},
        {"g_wrongmc", "addon.json: made for Minecraft 1.8, this is " MC_NAME}, {"h_badkey", "there is no key key.keyboard.nosuchkey"},
        {"i_badset", "\"type\" must be toggle, slider or choice"}, {"j_nomain", "main.lua: the file is missing"}, {"k_biglua", "main.lua: larger than 1 MB"},
        {"l_notzip.eqa", "not a zip file"}, {"m_nojson.eqa", "addon.json: the file is missing"}, {"n_huge.eqa", "larger than 64 MB unpacked"}, {"o_twin1", ""},
        {"p_twin2", "addon.json: another add-on already uses the id twin"}, {"q_builtin", "addon.json: another add-on already uses the id previews"}, {"r_fine", ""},
        {"s_slider", "settings: s: "}, {"t_bytes", "\"name\" is empty"}, {"t_deep", "addon.json: not valid JSON"}, {"t_num", "\"api\" must be a whole number"}, {"t_set", "settings: s: "}, {"u_far.eqa", "not a zip file"}};
    const auto found = addons::packages(at);
    check(found.size() == std::size(kWant), "점으로 시작하는 것, 꾸러미가 아닌 폴더와 파일은 보지 않는다: " + std::to_string(found.size()));
    for (std::size_t i = 0; i < found.size() && i < std::size(kWant); i++) {
        const auto& [file, why] = kWant[i];
        check(found[i]->file == file && (*why ? found[i]->problem.find(why) != std::string::npos : found[i]->problem.empty()), std::string(file) + " -> " + found[i]->file + ": " + found[i]->problem);
    }
    if (found.size() == std::size(kWant)) {
        const addons::Package& fine = *found[17];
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
    check(hangul.size() > 15 && hangul[2]->problem.find("더 새로운 Equilient") != std::string::npos && hangul[15]->problem.find("이미 쓰는 id") != std::string::npos, "까닭은 한국어로도");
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
  try("message", client.message, "§ahello")
  try("actionbar", client.actionbar, "bar")
  try("title", client.title, "Title", "Sub", 1, 2, 3)
  try("sound", client.sound, "minecraft:block.note_block.pling", 1, 1)
  try("sound of the package", client.sound, "sounds/ding.ogg")
  seen.escape = pcall(client.sound, "sounds/../addon.json")
  seen.screen = client.screen()
  seen.time = math.type(client.time())
  seen.date = client.date("%H:%M"):match("^%d%d:%d%d$") ~= nil and pcall(client.date, "%Q") == false and pcall(client.date, "%") == false
  seen.fps = math.type(client.fps())
  seen.language = client.language()
  seen.app, seen.minecraft = client.version()
  seen.copy = pcall(client.copy, "x")
  client.log("log line", 1)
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
  seen.moves = tostring(player.sneaking()) .. tostring(player.sprinting()) .. tostring(player.grounded())
  seen.selected = player.selected()
  local item = player.item("mainhand")
  seen.item = item and (item.id .. " " .. item.count .. " " .. tostring(item.damage) .. " " .. tostring(item.maxDamage) .. " " .. item.name)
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
  try("particle", particle, "minecraft:flame", 1, 2, 3, 0, 0.1, 0)
  seen.settings = tostring(setting("shadow")) .. " " .. setting("size") .. " " .. setting("corner")
  seen.nosetting = pcall(setting, "nope")
end)

client.on("hud", function(g)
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
    std::vector<Bytes> sent;
    int camera = 0;
    HitResult hit;
    ChatPlace place{host, nullptr, kRoot / "home", [this](const std::string& id, const Image&) { textures.push_back(id); }, &feed};

    explicit Bench(bool fixture=false) : resources(testResources(fixture)) {
        in.chat.focused = true;
        g.resolveItem = [](const ItemStack&, const ItemContext&, ItemRender&) {};  // 아이템의 모델 없이
        host.language = &language, host.address = "example.org", host.font = &font, host.resources = &resources;
        host.sound = [this](const std::string& id, float, float) { sounds.push_back(id); };
        host.copy = [this](const std::string& text) { copied.push_back(text); };
        game.playerId = 1, game.gameMode = 1, game.myUuid[0] = 7;
        Entity& me = game.entities.add(1, game.registries.id("minecraft:entity_type", "player"));
        me.pos = {10.5, 64, -3.5}, me.old = {10.5, 64, -4}, me.yRot = 270, me.xRot = 12, me.onGround = true;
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
    check(ask(*s, R"lua(client.message('\xff\xfe\xf0') client.actionbar('\xc3') client.title('\xe3\x81', '\xf0\x9f\x98')
      pcall(client.sound, 'minecraft:x', 0/0, 1/0) pcall(particle, 'minecraft:flame', 1e308, -1e308, 0, 1e308) pcall(particle, 'x', 0/0, 0, 0) pcall(camera.view, 0/0)
      pcall(player.item, 2^53) pcall(client.title, 'x', 'y', 1/0) pcall(client.date, '%') pcall(client.date, '%Z') pcall(client.date, ('%A'):rep(32))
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
    put(at / "probe/main.lua", "client.on('hud', function(g) pen = g if paint then painted = paint(g) end end)\nfunction boom()\n  error('kaboom')\nend");
    put(at / "evil.eqa", zip({{"addon.json", manifest("evil")}, {"main.lua", "got = tostring(pcall(require, '..up')) .. tostring(pcall(require, 'sub\\\\back')) .. tostring(pcall(require, 'C:/abs')) .. tostring(pcall(require, 'lie'))"},
                              {"../up.lua", "return 1"}, {"sub\\back.lua", "return 1"}, {"C:/abs.lua", "return 1"}, {"lie.lua", "return 1"}}, 1000));  // 이상한 이름들, 그리고 크기를 속인 파일
    put(at / "kit/addon.json", manifest("kit", R"(,"keys":[{"id":"hot","name":"Hot","default":"h"}])"));
    put(at / "kit/main.lua", "return");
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

client.on("world", function(w)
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
        check(w.sounds.size() == 2 && w.sounds[0] == "minecraft:block.note_block.pling" && w.sounds[1] == "equilient:addon/hello/1/sounds/ding.ogg", "소리: 게임의 것과 꾸러미의 것");
        w.hit.type = HitResult::Entity, w.hit.entity = 2;
        w.game.entities.add(2, w.game.registries.id("minecraft:entity_type", "cat"));
        check(ask(s, "local t = player.target() return t.type .. ' ' .. t.id .. ' ' .. t.name .. tostring(t.x)") == "entity minecraft:cat Catnil", "겨눈 엔티티는 종류와 이름만");
        w.hit.type = HitResult::Miss;
        check(ask(s, "return tostring(player.target())") == "nil", "겨눈 것이 없으면 nil");

        check(w.frame() && !w.frame(), "틱이 지나면 HUD 를 한 번 다시 그리게 한다");
        check(w.line(0) == U"hello" && ask(s, "return tostring(seen.chat)") == "nil", "client.message 는 채팅에 보이고, 자기 말은 chat 으로 오지 않는다");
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
        check(w.textures.back() == "equilient:addon/hello/2/textures/dot.png" && w.sounds.back() == "equilient:addon/hello/2/sounds/ding.ogg", "그림과 소리도 다시 읽는다");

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
        client.on("world",function(w)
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
        client.on("world",function(w) w:line(0,0,0,1,1,1) end)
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
        client.on("world",function(w)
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
        client.on("world",function(w)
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
    check(ask(script, "local a,b=client.now(),client.now() return math.type(a)=='float' and a>1.7e9 and b>=a and b-a<1 and client.focused()")=="true", "client.now 와 창이 없을 때의 client.focused");
    }
    timing(s, "picture:set 256x256", "for y=0,255 do for x=0,255 do p:set(x,y,0x300000+x+y*256) end end return p:get(255,255)==0xff30ffff", "true");
    check(ask(s, R"lua(
        for i=2,8 do client.picture(512,512) end
        client.on("hud", function(g) g:smooth() g:image(p,0,0,128,128,0,0,0.5,0.5) g:image(p,0,0,16,16) end)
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
            lua_getglobal(l,"client"), lua_getfield(l,-1,"chat"), lua_pushlstring(l,text.data(),text.size()), lua_call(l,1,1);
            if (!lua_toboolean(l,-1)) luaL_error(l,"chat");
        });
        link.tick();
        check(queued && manual.size()==1 && sent==manual && history==chat.history, text.front()=='/' ? "채팅창과 같은 명령 패킷" : "채팅창과 같은 글자 제한, 정리와 패킷");
    }
    sent.clear();
    w.game.chatAllowed=false;
    ask(s,"client.chat('hidden')"), link.tick();
    w.game.chatAllowed=true, w.options.chatVisibility=2;
    ask(s,"client.chat('/hidden')"), link.tick();
    w.options.chatVisibility=0;
    check(sent.empty(), "채팅과 명령의 계정 및 화면 설정");
    std::string signedText;
    chat.sender = [&](std::string_view t, bool command) { signedText += command ? "/" : ""; signedText += t; };
    ask(s,"client.chat('one  two') client.chat('/say hi')"), link.tick();
    check(signedText=="one two/say hi" && sent.empty(), "서명하는 쪽이 있으면 채팅과 명령을 그쪽으로 보냄");
    v.on.saidAt={};
    check(ask(s,"local n=0 for i=1,100 do if client.chat('hi') then n=n+1 end end return n")=="20", "채팅 전송 한도");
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
    check(!keys.isDown(forward) && v.on.holds.empty() && ask(s,"return client.screen() and not input.hold('forward',true) and not player.select(1)")=="true", "화면을 열면 키를 뗀다");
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
    check(ask(s,"return not key.down('hot') and events=='hottruehotfalse' and screen.title():lower()=='chat screen' and not screen.slots() and not screen.click(1)")=="true", "채팅 입력과 칸은 보이지 않는다");
    now=nullptr, keys.releaseAll(), link.tick();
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
        for _,p in ipairs{"../a","a/..","./a","/a","a:stream","a\\b","a//b","c:/x","d/./n","a\0b","d/...","a.","a ",
            "aux","com1.json","lpt0","prn","nul","CON","con.foo.bar","d/con","d/lpt9.x","a~1","한글",("a/"):rep(9).."b"} do
          if pcall(file.read,p) or pcall(file.write,p,"x") or pcall(file.append,p,"x") or pcall(file.list,p) or pcall(file.remove,p) then return p end
        end
        return not pcall(file.write,"","x")
    )lua")=="true" && slurp(dir/"a")=="x", "file: 상위, 절대, 장치, 스트림, 빈 이름과 너무 깊은 폴더 거절");
    put(dir/"shared.lnk","kept");
    check(ask(s,R"lua(
        for _,p in ipairs{"a.lnk","b.url","desktop.ini","c.exe","d.txt.bat","e.library-ms","f.html","g.js","shared.lnk"} do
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
          and not player.look(0,0) and not client.chat("no world") and not screen.title()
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
        "client.open(0)", "client.open{title=false}", "client.open{draw=4}", "client.open{background=1}",
        "hud.move('food',1/0,1)", "hud.move('mount',0,1e30)", "hud.move('chat',0/0,1)", "hud.show('health',0)",
        "hud.scale('attack',0/0)", "hud.scale('jump',17)", "hud.box('other')", "hud.replace('food',{})",
        "player.vehicle(1)", "player.using(1)", "world.entity(0/0)", "key.name('key.nope')", "key.name('key.addon.other.test')",
        "client.text('',false)", "client.text('x',{})", "client.text('x',1/0)", "chat.limit(99)", "chat.limit(16385)",
        "chat.sent_limit(1001)", "chat.sign()", "chat.sign('no')", "chat.sign(0)", "chat.sent_limit(0/0)", "client.on('stop',0)", "client.on('wheel',nil)", "file.open()", "file.open('x')",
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
    w.options.moreChatHistory = true;
    ask(s,"chat.limit(nil) chat.sent_limit(nil)");
    check(hud.chatLimit==16384 && addons::Controls::sentLimit==120, "플레이어가 더 크게 정한 한도");
    w.options.moreChatHistory = false;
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
    check(ask(s,"return client.text('chat.type.text','Steve',42)")=="<Steve> 42","번역의 자리 채우기");
    check(ask(s,"return player.vehicle()==nil and player.using()==nil")=="true","걷고 있고 손이 비었음");
    mount(w);
    check(ask(s,R"(local a=player.vehicle() return a.number==3 and a.id=="minecraft:horse" and a.name=="Horse" and a.health==19 and a.maxHealth==32
        and a.canJump and a.jump==.5 and world.entity(3).maxHealth==32)")=="true", "타고 있는 말, 체력과 점프");
    w.game.entities.find(1)->vehicle=-1;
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
    ask(s,"client.on('key',function(id,down) if id=='hot' and down then opened=file.open() and not file.open() end end)");
    w.options.keys.click(KeyBinds::parse("key.keyboard.h"));
    w.view("kit").keys(w.options,w.feed.hud);
    check(ask(s,"return opened")=="true" && d.folders==std::vector<fs::path>{fs::absolute(w.place.home/"addons-data/kit")},"키에서만 자기 폴더, 1초에 한 번");
    s.owner.opened={};
    const int forward=w.options.keys.find("key.forward");
    const auto opened=ask(s,R"lua(
        rows,layouts,last,draws,closes=0,0,0,0,0
        input.hold("forward",true)
        page=client.open{
          title="Test",
          layout=function(p,w,h)
            layouts=layouts+1 width=w
            b=p:button{x=5,y=5,text="Go",tooltip="ok",on=function() clicked=file.open() end}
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
          close=function() closes=closes+1 refused=client.open{}==nil end
        }
        return page~=nil
    )lua");
    check(opened=="true" && d.now && !w.options.keys.isDown(forward) && ask(s,"return layouts==1 and width==640")=="true","화면을 열어 이동을 멈추고 배치");
    if (!d.now) return;
    check(ask(other,"return client.open{}")== "nil" && !addons::Controls::wheel(1),"다른 화면을 빼앗지 않음, 게임 휠 중지");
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
    ask(s,"p=client.open{background=false,click=function() next=client.open{} end,close=function() closes=closes+1 end}");
    d.click(20,20);
    check(d.now && ask(s,"return closes==2 and not pcall(p.layout,p)")=="true","자기 화면 교체");
    ask(s,"next:close()");
    check(!d.now,"직접 닫기");
    ask(s,R"lua(p=client.open{layout=function(p)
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
    check(!s.page && ask(s,"return client.open{}")== "nil","게임 화면으로 넘어가면 닫힘");
    w.host.open(nullptr);
    ask(s,"p=client.open{}");
    w.game.health=0;
    if (d.now) d.now->tick();
    check(!d.now && ask(s,"return client.open{}")== "nil","죽으면 닫힘");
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
        const auto body=child ? "layout=function(p) p:"+(name=="row"?"list":name)+"{w=150,h=40,count=10,options={'a','b'},"+(name=="row"?"draw":"on")+"=fail} end" : name+"=fail";
        ask(*s,"function fail() error('"+name+"') end page=client.open{"+body+"}");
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
        client.on("stop",function() file.write("stopped","ok") end)
        server.brand("Kit") camera.zoom(5) chat.limit(200) hud.scale("chat",2)
        p=client.open{close=function() error("close") end}
    )lua");
    s->errors=lua::kErrors-1;
    w.host.open(nullptr);
    check(s->off && !s->page && slurp(w.place.home/"addons-data/kit/stopped")=="ok" && !addons::Controls::brand &&
          !addons::Controls::lens && w.feed.hud.chatLimit==100, "닫는 중 오류로 꺼져도 stop과 설정 정리");
    s=&fresh();
    ask(*s,R"lua(
        client.on("stop",function() file.write("disabled","ok") end)
        camera.zoom(8) server.language("ko_kr") hud.move("crosshair",16,1)
        p=client.open{click=function() error("last") end}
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
        camera.zoom(4) p=client.open{}
    )lua");
    link.event(addons::Leave);
    check(!d.now && !addons::Controls::lens && ask(*r.script,"return stops==1 and camera.zoom()==1")=="true","월드를 나갈 때 종료하고 줌을 놓음");
    link.event(addons::Join);
    ask(*r.script,R"lua(
        server.brand("Mod") chat.limit(16000) server.language("fr_fr") hud.move("chat",2,3)
        client.on("wheel",function() return true end)
        p=client.open{close=function() assert(client.open{}==nil) end}
    )lua");
    addons::reload();
    check(!d.now && slurp(w.place.home/"addons-data/kit/leave")=="2" && !addons::Controls::wheel &&
          !addons::Controls::language && !addons::Controls::brand && !w.feed.hud.custom && w.feed.hud.chatLimit==100,
          "다시 들어온 뒤 다시 읽을 때 종료와 원상 복구");
    w.feed.hud.guests=addons::chat(w.place);
    check(ask(w.script("kit"),"return stops==nil and client.open{}~=nil")=="true" && d.now,"다시 읽은 뒤 새 상태");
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
    check(ask(s,"return client.open{}==nil and not player.using() and not player.vehicle()")=="true" && !d.now,"월드 밖 화면과 플레이어 정보");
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
    put(at/"assets/minecraft/sounds.json", R"({"tone":{"subtitle":"caption","sounds":["a"]},"chime":{"subtitle":"new","sounds":["b"]}})");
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
        put(dir/id/"addon.json", "{\"api\":3,\"name\":\"" + std::string(id) + "\",\"id\":\"" + id + "\",\"needs\":" + list + "}");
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
      client.on("send",function(t,cmd) last=t if t=="changed" then return "finished" end end)
    )lua");
    check(ask(a,R"lua(
      local run=function(words,text) ran=text first=words[1] end
      client.command("builtin",{run=run})
      client.command("arrange",{run=run})
      client.command("tools",{help="some tools",usage="<item>",run=run,complete=function(words,i)
        calls=(calls or 0)+1 at=i
        return {"name","count","type"}
      end})
      client.on("send",function(t,cmd)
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
    session.runCommand("/tools server");
    check(ask(a,"return ran")=="long","서버가 보낸 클릭은 애드온 명령을 실행하지 않음");
    const auto n=session.history.size();
    ask(a,"sends=0 assert(client.chat('/tools local'))");
    link.tick();
    check(ask(a,"return ran=='local' and sends==0")=="true" && session.history.size()==n && sent.empty(), "client.chat으로 명령, 기록과 send는 건드리지 않음");
    check(session.submit("replace") && sent.back()=="finished" && !session.submit("cancel") &&
          sent.size()==1 && ask(z,"return last")=="cancel", "id 순서대로 바꾸고 거절 후에도 모두 부름");
    check(session.submit("/new") && sent.back().size()==256 && ask(a,"return command")=="true","명령 교체 후 글자 제한");
    check(session.submit("oops") && sent.back()=="oops", "send 오류는 원문 전송");
    ask(a,"client.command('once',{run=function() end}) client.on('send',function(t) if t=='once' then client.command('once',nil) end end)");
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
      return not pcall(p.hide,"",true) and not pcall(p.hide,"*",0) and not pcall(p.hide,"x:..",true)
        and not pcall(p.scale,"*",0/0) and not pcall(p.scale,"*",1e300) and not pcall(p.scale,"*",0.09)
        and not pcall(p.scale,1,1) and not pcall(p.scale,"*",4.1) and not pcall(p.scale,"*")
        and not pcall(screen.hovered,1) and not pcall(screen.position,0/0) and not pcall(screen.position,1e100)
        and not pcall(screen.cursor,1) and not screen.cursor() and not screen.position(1) and not screen.hovered()
    )lua")=="true","입자 규칙과 화면 조회의 잘못된 인자");
    ask(a,R"lua(
      pressed=0
      client.on("press",function(id,down)
        pressed=pressed+1
        if id=="key.drop" then return false end
        if id=="key.attack" and down then error("press") end
      end)
      particles.scale("*",1.5)
      particles.hide("minecraft:smoke",true)
    )lua");
    ask(z,R"lua(
      presses=0
      client.on("press",function() presses=presses+1 end)
      particles.scale("flame",2)
      particles.hide("smoke",false)
    )lua");
    using C=addons::Controls;
    const int drop=keys[keys.find("key.drop")].key;
    check(keys.intercept(drop,true,false,true) && keys.intercept(drop,true,true,true) && keys.intercept(drop,false,false,true) &&
          !keys.intercept(41,true,false,true) && !keys.intercept(5000,true,false,true) && !keys.intercept(drop,true,false,false) &&
          ask(a,"return pressed")=="1" && ask(z,"return presses")=="1", "거절한 키의 반복과 해제, 미지정 키, 화면과 Escape");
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
    ask(a,"particles.scale('*',nil) particles.hide('smoke',nil)");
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
    const auto saved=w.host.sound;
    w.host.sound=[&](const auto& id, float, float) { SoundRequest q; q.id=id; engine.play(q); };
    ask(a,"client.sound('minecraft:tone')");
    w.host.sound=saved;
    check(ask(z,"return sounds")=="4","직접 낸 소리는 들려주지 않음");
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
        old,button=button,s:button{x=2,y=2,w=70,text="Button",on=function() clicked=clicked+1 end}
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
      client.on("closed",function(info) closed=closed+1 lastClosed=info.name end)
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
      client.on("closed",function() if fault then error("closed") end end)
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
            and not pcall(key.reset,0/0) and not pcall(player.attack,1) and not pcall(screen.close,{})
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
    check(ask(a,"local f,t=player.attack() return t==8 and f==math.min(1,"+std::to_string(w.play.attackTicks())+"/8)")=="true",
        "공격 속성에 따른 조준점 게이지");
    w.game.gameMode=3;
    check(ask(a,"return player.attack()==nil")=="true","관전자의 공격");
    w.game.gameMode=1;
    me.attributes["minecraft:attack_speed"]=0;
    check(ask(a,"return player.attack()==nil")=="true","공격 속도가 0");
    me.attributes.erase("minecraft:attack_speed");
    int saves=0;
    const auto path=(w.place.home/"options.txt").u8string();
    w.host.saveControls=[&] { if (w.options.save(path)) ++saves; };
    check(ask(a,R"lua(
        page=client.open{
            layout=function(s)
                bad=not pcall(s.key,s,{key="key.forward"}) and not pcall(s.key,s,{key="toggle"})
                    and not pcall(s.key,s,{key="key.addon.hello.toggle"}) and not pcall(s.key,s,{})
                    and not pcall(s.text,s,{max=0/0}) and not pcall(s.text,s,{lines=0})
                    and not pcall(s.text,s,{w=1e100}) and not pcall(s.text,s,{text=false})
                field=s:text{x=10,y=10,w=180,h=40,max=64,lines=6,hint="Words",on=function(t) value=t end}
                small=s:text{x=240,y=10,w=120,h=40,max=3,lines=1,on=function(t) short=t end}
                pick=s:key{x=10,y=60,w=100,key="hot",on=function(k) picked=k client.copy(k) end}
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
            s:text{x=2,y=2,w=100,h=35,on=function(t)
                if broken then error("text") end
                written=t
            end}
            s:key{x=2,y=42,key="hot",on=function(k)
                if broken then error("binding") end
                client.copy(k)
            end}
            s:button{x=2,y=70,on=function() client.copy("close") done=screen.close() end}
        end)
        client.on("closed",function(info)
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
    ask(a,"order='' wait=3.5"),ask(b,"wait=5");
    auto plan=depart(D::Lost,lost);
    link.reset();
    w.feed.hud.guests.clear();
    w.feed.hud.guests=addons::chat(w.place);
    check(plan.delay()==5 && ask(a,"return order=='LS' and seen.kind=='lost' and not key.down('key.forward') and player.attack()==nil")=="true",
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

// 한 창에서 서버 여럿: 본체(src/tabs.cpp) 대신 가짜를 두고, 애드온이 시키는 것과 듣는 것을 본다. 진짜 접속은 dev/tools/live/tabs_live.py
static void tabHost(Desktop& d, lua::Script& a) {
    struct Fake final : addons::TabHost {
        std::vector<addons::Tab> all{{1,0,true,"playing","one","one:1",{}},{2,3,false,"lost","two","two:2","Kicked"}};
        std::string told;
        std::vector<addons::Tab> list() override { return all; }
        int open(const std::string& to) override { told+="open "+to+";"; return to=="full" ? 0 : 3; }
        bool show(int id) override { told+="show "+std::to_string(id)+";"; return id==2; }
        bool close(int id) override { told+="close "+std::to_string(id)+";"; return id==1; }
    } fake;
    auto* before=std::exchange(addons::TabHost::now,nullptr);
    a.inKey=true;
    check(ask(a,"return #tabs.list()==0 and tabs.open('x')==nil and not tabs.show(1) and not tabs.close(1)")=="true","탭을 열 수 없는 곳에서는 빈 목록과 거절");
    addons::TabHost::now=&fake;
    check(ask(a,"return tabs.open('three:3')==3 and tabs.open()==3 and tabs.open('full')==nil")=="true" && fake.told=="open three:3;open ;open full;","키를 누른 동안에는 연다: "+fake.told);
    check(ask(a,"return pcall(tabs.open,'  ')")=="false" && ask(a,"return pcall(tabs.open,('x'):rep(300))")=="false","빈 주소와 너무 긴 주소");
    a.inKey=false;
    check(ask(a,"local ok,why=pcall(tabs.open,'x') return not ok and why:find('key or click')~=nil")=="true","키나 클릭 없이는 열 수 없다");
    check(ask(a,"local t=tabs.list() return #t==2 and t[1].id==1 and t[1].front and t[1].state=='playing' and t[1].name=='one' and t[1].address=='one:1' and t[1].reason==nil and "
        "not t[2].front and t[2].unread==3 and t[2].state=='lost' and t[2].reason=='Kicked'")=="true","목록의 칸");
    fake.told.clear();
    check(ask(a,"return tabs.show(2) and not tabs.show(1) and tabs.close(1) and not tabs.close(9)")=="true" && fake.told=="show 2;show 1;close 1;close 9;","보이기와 닫기는 번호 그대로: "+fake.told);
    check(ask(a,"return pcall(tabs.show,'a')")=="false" && ask(a,"return pcall(tabs.close)")=="false","번호가 아닌 것");
    ask(a,"heard={} client.on('tab',function(t) heard[#heard+1]=t.kind..t.id..t.state end) client.on('tab_chat',function(id,text) heard[#heard+1]=id..text end)");
    check(addons::TabHost::event && addons::TabHost::chat,"듣는 자리가 이어져 있다");
    if (addons::TabHost::event) addons::TabHost::event("lost",fake.all[1]);
    if (addons::TabHost::chat) addons::TabHost::chat(2,Component::literal("hello"),{},"",d.w.host.language);
    check(ask(a,"return table.concat(heard,' ')")=="lost2lost 2hello","사건과 뒤에 있는 탭의 채팅");
    addons::TabHost::now=before;
}

// ---- "api": 10 ----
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

static void gameWindow(Desktop& d, lua::Script& a, lua::Script& b) {
    struct Fake final : addons::WindowHost {
        std::string told, chosen;
        Mode now_ = Windowed;
        Habits habit;
        Mode mode() const override { return now_; }
        void mode(Mode m) override { now_ = m, told += std::string("mode ") + kModes[m] + ";"; }
        void start(const std::string& addon, std::optional<Mode> m) override { told += "start " + addon + " " + (m ? kModes[*m] : "nil") + ";"; }
        std::vector<Monitor> monitors() const override { return {{"One", "One", 2560, 1440, 143.9f, true}, {"One #2", "One", 1920, 1080, 60, false}}; }
        std::string monitor() const override { return chosen; }
        bool monitor(const std::string& id) override { return id.empty() || id == "One #2" ? chosen = id, true : false; }
        void habits(const Habits& h) override { habit = h; }
        std::pair<int, int> size() const override { return {1280, 720}; }
        void flash() override { told += "flash;"; }
        void option(const std::string& name, const std::string& value) override { told += name + "=" + value + ";"; }
    } fake;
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
    check(ask(a, "local m=window.monitors() return #m==2 and m[1].current and not m[2].current and m[2].id=='One #2' and m[2].name=='One' and m[2].width==1920 and m[2].height==1080 and m[2].rate==60") == "true", "모니터의 칸");
    ask(a, "window.start('windowed') window.start(nil) window.flash()");
    check(fake.told == "start kit windowed;start kit nil;flash;" && ask(a, "local w,h=window.size() return w==1280 and h==720") == "true", "켤 때의 모양, 깜박임, 크기: " + fake.told);
    ask(a, "window.grab(true) window.minimize(false) window.title('Mine')"), ask(b, "window.minimize(true)");
    check(fake.habit.grab && fake.habit.minimize == true && fake.habit.title == "Mine", "버릇은 여럿을 모은다");
    ask(b, "window.minimize(nil)"), ask(a, "window.grab(false) window.title(nil)");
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
    check(close(v.fog, 8) && v.fogColor && close((*v.fogColor)[0], 1) && close((*v.fogColor)[1], 128 / 255.) && v.hidden == std::array<bool, 5>{true, false, true, false, true} && v.outline && v.outlineWidth == 2 && !v.light, "안개, 감춘 것, 윤곽선을 모은다");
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
    check(ask(a, "local t,x,y,z=world.ray(-.5,70,-.5,0,-1,0,20) return t.type=='block' and t.id=='minecraft:oak_log' and t.side=='up' and t.x==-1 and t.y==64 and math.abs(y-65)<1e-6") == "true", "아래로 쏘면 통나무의 윗면");
    check(ask(a, "local t,x,y,z=world.ray(.5,70,.5,0,-2,0,5.5) return t==nil and y==64.5") == "true" && ask(a, "local t=world.ray(.5,70,.5,0,-1,0,20,{fluids=true}) return t.id") == "minecraft:water" && ask(a, "local t=world.ray(.5,70,.5,0,-1,0,20) return t.id") == "minecraft:stone", "거리의 끝, 물에 닿기와 지나기");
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
    tabHost(d,a);
    encoding(a);
    gameWindow(d,a,b);
    cameraWork(d,a,b);
    channels(w,a);
    link->event(addons::Join);
    departures(d,a,b,link);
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
    check(ask(a,"return not client.open{} and not input.press('inventory')")=="true" && !d.now, "Escape 직후 다시 가두지 못함");
    w.host.escaped=false;
    ask(a,"particles.hide('*',true)");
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
        client.on("item",function(g,v,where)
          paints=(paints or 0)+1
          last=where
          g:fill(-40,-40,100,100,0xffffff)
        end)
    )lua");
    ask(b,"client.on('item',function(g) g:fill(0,0,1,1,0xff0000) error('bad item') end)");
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
    ask(fresh,"client.on('item',function(g) for i=1,65 do g:fill(i,0,1,1,1) end end)");
    n=w.g.elements().size(),draw();
    check(fresh.errors==1 && w.g.elements().size()==n+1,"한 아이템의 그리기 한도");
    w.view("probe").on.start();
    auto& paint=w.script("probe");
    ask(paint,"client.on('item',function(g) count=(count or 0)+1 item.redraw() g:smooth() end)");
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
        client.on("item",function(g,s,place)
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
        ask(a,"client.message({"+part+",' hi'})");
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
    check(ask(a,"for _,bad in ipairs{{player=''},{player=1},{player=('x'):rep(37)},{player='Robin',hat=1}} do if pcall(client.message,{bad}) then return false end end return true")=="true","틀린 얼굴 조각");
    check(ask(a,"return client.text('options.generic_value',{{player='Robin'}},'B')~=nil")=="true","번역의 인자로도");
    ask(a,"client.on('chat',function(t,i) returned=i.parts return {text=i.parts,before={{player='"+text+"'},' '}} end)");
    hud.addChat(Component::head(id),{},0,Hud::ChatSource::Server);
    w.line(0);
    int count=0;
    if (const StyledText* line=hud.visibleChatLine(0)) for (const StyledRun& run:*line) count+=run.style.font && run.style.font->kind==FontDescription::PlayerSprite;
    check(count==2 && ask(a,"return returned[1].player")==text,"받은 얼굴 조각을 그대로 되돌려 준다: "+std::to_string(count));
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
        if pcall(client.message,{many}) then return false end
        if client.text("options.generic_value",{{text="A",bold=true}},"B")~="A: B" then return false end
        for _,bad in ipairs({{},true,{false},cyclic,{{text="x",bold=1}},{{text="x",color=0/0}},{{text="x",color=1e80}},
             {{text="x",url="file:///x"}},{{text="x",run="cmd"}},{{text="x",copy="a",suggest="b"}},
             {{key=true}},{{key=""}},{{text="x",font="../bad"}},{{key="x",with=9}},{{text="x",hover={item="invalid_id"}}}}) do
          for _,f in ipairs({client.title,client.message,client.actionbar}) do
            if pcall(f,bad) then return false end
          end
        end
        local parts={}
        for i=1,129 do parts[i]="a" end
        return not pcall(client.message,parts)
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
          C::title("times",nullptr,durations) && durations[1]==55 && ask(b,"return info.fadeIn==10 and info.stay==55 and info.fadeOut==20")=="true",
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
    ask(a,"client.on('title',function(k) if k=='times' then return {fadeIn=4,stay=0/0} end end)");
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
        client.message(parts) client.actionbar(parts) client.title(parts,parts)
        page=client.open{title=parts,layout=function(s)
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
        client.on("world",function(w)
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
        client.on("item",function() painted=(painted or 0)+1 end)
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

static void resourcePacks() {
    const auto at=kRoot/"assets-test";
    const std::string file="assets/example/lang/en_us.json";
    put(at/"a/addon.json",R"({"api":4,"name":"A","id":"lowz"})");
    put(at/"a/resources"/file,"Z");
    put(at/"a/resources/assets/example/shaders/core/x.vsh","code");
    put(at/"z/addon.json",manifest("lowa",R"(,"needs":["lowz"])"));
    put(at/"z/resources"/file,"A");
    put(at/"z/resources/pack.mcmeta",R"({"filter":{"block":[{"namespace":"example","path":"hidden"}]}})");
    put(at/"z/main.lua","return");
    put(at/"priority.eqa",zip({{"addon.json",R"({"api":4,"id":"high","name":"H","resources":"top"})"},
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

static void newExamples() {
    addons::load(project/"examples/addons", {"armor","coords","minimap"});
    Bench w;
    terrain(w);
    w.place.home=kRoot/"examples";
    Desktop d(w);
    std::set<std::string> expected{"chat_log","mount_hud","zoom","reconnect","tooltips","durability","gentle","crosshair"};
    for (const auto* a:addons::active()) if (expected.erase(a->id))
        for (auto& o:a->settings) if (o.id) w.options.extras[o.id]=o.initial;
    check(expected.empty(),"버전별 예제 읽기");
    if (!expected.empty()) return;
    w.feed.hud.guests=addons::chat(w.place);
    addons::Link link(w.bridge());
    link.event(addons::Join);
    exampleEvents(w);
    thirdExamples(d,link);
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
    w.game.entities.find(1)->vehicle=-1;
    key(zoom,"zoom",true);
    check(zoom.owner.changes.camera.zoom.to==4 && addons::Controls::wheel && addons::Controls::wheel(1) && zoom.owner.changes.camera.zoom.to==5,"zoom 누르기와 휠");
    key(zoom,"zoom",false);
    check(zoom.owner.changes.camera.zoom.to==1 && !addons::Controls::wheel(1),"zoom 놓기");
    spyglass(w);
    key(zoom,"zoom",true);
    check(!zoom.errors && zoom.owner.changes.camera.zoom.to==1 && !addons::Controls::wheel(1),"zoom 망원경 양보");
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

int main(int argc, char** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    SetDllDirectoryW((project/"dev/natives").c_str());
    kRoot = project / kRoot;
    if constexpr (MC >= 260400) if (fs::exists(project/"versions/26.4/data")) fs::current_path(project/"versions/26.4");
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    kRoot += L"_" + fs::path(self).parent_path().filename().wstring();
    if (argc > 1) {  // 딸린 프로세스: 덫 하나
        only = std::atoi(argv[1]), kRoot /= "trap";
        fs::remove_all(kRoot), game();
        return bad ? 1 : 0;
    }
    fs::remove_all(kRoot);
    empty(), packages(), launcher(), game(), expanded(), roundTwo(), original(), roundThree(), port(), roundFour(), resourcePacks(), newExamples(), traps();
    std::printf("%d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("verify_loader: %s\n", e.what());
    return 1;
}
