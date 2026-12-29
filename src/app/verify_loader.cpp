// 빌드 없이 넣는 애드온 (src/addons/lua): 꾸러미와 addon.json, 켜고 끄기, 키와 설정, 가두기, 시간과 메모리의 한도, Lua 에 내준 것 모두
// 창 없이 build/loader_check 안에서 해 본다. 예제(examples/addons)도 읽어 돌려 본다
#include "../addons/addons.h"
#include "../addons/lua/script.h"
#include "../block_models.h"
#include "../chat_screen.h"
#include "../container_screen.h"
#include "../gen/packet_ids.h"
#include "../game.h"
#include "../hud_feed.h"
#include "../instances.h"
#include "../interaction.h"
#include "../item_codec.h"
#include "../mesher.h"
#include "../options.h"
#include "../pack.h"
#include "../player.h"
#include "../screen.h"
#include "../version.h"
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
    folder("c_newapi", R"({"api": 2, "id": "newapi", "name": "x"})");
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
    const std::pair<const char*, const char*> kWant[] = {
        {"a_notjson", "addon.json: not valid JSON"}, {"b_noapi", "addon.json: \"api\" is missing"}, {"c_newapi", "addon.json: needs a newer Equilient (api 2)"},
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

struct Bench {  // 작은 가짜 세계와 화면
    std::vector<NamedResources> packs = loadPackList("dev/packs.txt");
    Resources resources = packs.at(0).resources;
    Atlas atlas{resources, "minecraft:gui"};
    FontManager fonts{resources, "dev/natives/freetype.dll"};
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

    Bench() {
        in.chat.focused = true;
        g.resolveItem = [](const ItemStack&, const ItemContext&, ItemRender&) {};  // 아이템의 모델 없이
        host.language = &language, host.address = "example.org";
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

// ---- 악의를 품은 애드온이 해 볼 만한 것 (dev/loader/SECURITY.md) ----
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
        if (!CreateProcessW(self, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &start, &made)) return check(false, "딸린 프로세스를 띄우지 못함");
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
    for (const char* example : {"coords", "armor", "minimap"}) fs::copy(fs::path("examples/addons") / example, at / example, fs::copy_options::recursive);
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
          marks[1].fill==0x40102030 && marks[1].color==0xff00ff00 && marks[2].top && marks[2].text=="hello" && marks[2].size==2 && !marks[3].top, "도형과 글, 카메라 보간, through는 다음 함수에 남지 않음");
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

int main(int argc, char** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    SetDllDirectoryW(L"dev\\natives");
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    kRoot += L"_" + fs::path(self).parent_path().filename().wstring();
    if (argc > 1) {  // 딸린 프로세스: 덫 하나
        only = std::atoi(argv[1]), kRoot /= "trap";
        fs::remove_all(kRoot), game();
        return bad ? 1 : 0;
    }
    fs::remove_all(kRoot);
    empty(), packages(), launcher(), game(), expanded(), traps();
    std::printf("%d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("verify_loader: %s\n", e.what());
    return 1;
}
