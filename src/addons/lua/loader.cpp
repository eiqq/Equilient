#include "loader.h"
#include "../../log.h"

#include "../../json.h"
#include "../../key_binds.h"
#include "../../options.h"
#include "../../http.h"
#include "../../version.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>

namespace mc::addons::lua {
namespace fs = std::filesystem;
namespace {

using Type = Json::Type;
constexpr const char *kId = "abcdefghijklmnopqrstuvwxyz0123456789_-", *kName = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";

struct Bad : std::runtime_error { using std::runtime_error::runtime_error; };  // 쓸 수 없는 까닭. 런처의 목록에 그대로 보인다
[[noreturn]] void bad(const std::string& where, const std::string& english, const std::string& hangul) { throw Bad(where + ": " + phrase(english, hangul)); }
[[noreturn]] void bad(const std::string& english, const std::string& hangul) { bad("addon.json", english, hangul); }

bool named(const std::string& s, const char* allowed) { return !s.empty() && s.size() <= 32 && s.find_first_not_of(allowed) == s.npos; }
bool device(const std::string& id) {  // 윈도우가 파일 이름으로 받지 않는 것 (저장 파일의 이름이 된다)
    static const std::set<std::string> names{"con", "prn", "aux", "nul"};
    return names.count(id) || (id.size() == 4 && (id.compare(0, 3, "com") == 0 || id.compare(0, 3, "lpt") == 0) && id[3] >= '0' && id[3] <= '9');
}

std::string clean(const std::string& s, std::size_t most) {  // 화면에 그대로 나갈 글. 제어 글자와 § 는 뺀다
    std::string out;
    for (std::size_t i = 0; i < s.size(); i++) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == 0xc2 && i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xa7) i++;
        else if (c >= 32 && c != 127) out += s[i];
    }
    while (most && out.size() > most && (static_cast<unsigned char>(out[most]) & 0xc0) == 0x80) most--;  // 글자의 중간에서 자르지 않는다
    if (out.size() > most) out.resize(most);
    return out;
}

const char* keep(Loaded& p, std::string s) { return p.words.emplace_back(std::move(s)).c_str(); }

const Json& need(const Json& j, const char* field, const std::string& in = {}) {
    const Json* v = j.find(field);
    if (!v) bad(in + "\"" + field + "\" is missing", in + "\"" + field + "\" 이(가) 없습니다");
    return *v;
}
std::string text(const Json& j, const std::string& what, std::size_t most = 64) {
    if (!j.is(Type::String)) bad(what + " must be a text", what + " 은(는) 글이어야 합니다");
    return clean(j.string(), most);
}
int whole(const Json& j, const std::string& what, int least, int most) {
    const double v = j.is(Type::Number) ? j.number() : std::nan("");
    if (!(v >= least && v <= most) || v != std::floor(v)) bad(what + " must be a whole number from " + std::to_string(least) + " to " + std::to_string(most), what + " 은(는) " + std::to_string(least) + "부터 " + std::to_string(most) + "까지의 정수여야 합니다");
    return int(v);
}
Words words(Loaded& p, const Json& j, const std::string& what, std::size_t most = 64, bool mayBeEmpty = false) {  // "글" 이나 {"en": "글", "ko": "글"}
    std::string en, ko;
    if (j.is(Type::String)) en = ko = j.string();
    else {
        const Json *e = j.find("en"), *k = j.find("ko");
        if ((!e && !k) || (e && !e->is(Type::String)) || (k && !k->is(Type::String))) bad(what + " must be a text or {\"en\": \"...\", \"ko\": \"...\"}", what + " 은(는) 글이나 {\"en\": \"...\", \"ko\": \"...\"} 여야 합니다");
        en = (e ? e : k)->string(), ko = (k ? k : e)->string();
    }
    en = clean(en, most), ko = clean(ko, most);
    if (!mayBeEmpty && (en.empty() || ko.empty())) bad(what + " is empty", what + " 이(가) 비었습니다");
    return {keep(p, en), keep(p, ko)};
}
const std::vector<Json>& rows(const Json& j, const std::string& what, std::size_t most) {
    if (!j.is(Type::Array) || j.items().size() > most) bad(what + " must be a list of at most " + std::to_string(most), what + " 은(는) " + std::to_string(most) + "개까지의 목록이어야 합니다");
    for (const Json& row : j.items()) if (!row.is(Type::Object)) bad(what + " must hold objects {...}", what + " 에는 {...} 가 들어야 합니다");
    return j.items();
}

void keys(Loaded& p, const Json& list) {
    const std::string id = p.addon.id;
    const char* category = keep(p, "key.category.addon." + id);
    std::set<std::string> seen;
    for (const Json& k : rows(list, "\"keys\"", 32)) {
        const std::string own = text(need(k, "id", "keys: "), "keys: \"id\""), in = "keys: " + own + ": ";
        if (!named(own, kName) || !seen.insert(own).second) bad("keys: \"id\" must be 1 to 32 letters, digits or _, and not used twice: " + own, "keys: \"id\" 는 영문자, 숫자, _ 로 1~32자이고 겹치지 않아야 합니다: " + own);
        const Words label = words(p, need(k, "name", in), in + "\"name\"");
        int code = 0;
        if (const Json* first = k.find("default")) {  // key.keyboard.<이름> 의 이름. 없으면 비워 둔다
            const std::string wanted = "key.keyboard." + text(*first, in + "\"default\"");
            code = KeyBinds::parse(wanted);
            if (code <= 0 || KeyBinds::name(code) != wanted) bad(in + "there is no key " + wanted, in + wanted + " 라는 키는 없습니다");
        }
        const char* name = keep(p, "key.addon." + id + "." + own);
        p.addon.keys.push_back({name, category, code});
        p.addon.texts.push_back({name, label.english, label.hangul});
        p.keys.emplace_back(own, name);
    }
    if (!p.addon.keys.empty()) p.addon.texts.push_back({p.addon.keys.front().category, p.addon.name.english, p.addon.name.hangul});  // 조작 설정에서 애드온의 이름 아래에 모인다
}

void settings(Loaded& p, const Json& list) {
    const std::string id = p.addon.id;
    std::set<std::string> seen;
    int titles = 0;
    if (!rows(list, "\"settings\"", 128).empty()) {  // 머리줄. 끝의 점 덕분에 본체나 다른 설정의 글과 겹치지 않는다
        p.addon.settings.push_back({Setting::Header, keep(p, id + ".")});
        p.addon.texts.push_back({keep(p, "options.equilient." + id + "."), p.addon.name.english, p.addon.name.hangul});
    }
    for (const Json& s : list.items()) {
        if (const Json* type = s.find("type"); type && type->is(Type::String) && type->string() == "header") {  // 묶음의 제목. 값도 id 도 없다. "-" 는 설정의 id 에 못 쓰는 글자다
            const std::string at = id + ".-" + std::to_string(++titles);
            p.addon.settings.push_back({Setting::Header, keep(p, at)});
            const Words w = words(p, need(s, "name", "settings: header: "), "settings: header: \"name\"");
            p.addon.texts.push_back({keep(p, "options.equilient." + at), w.english, w.hangul});
            continue;
        }
        if (seen.size() == 64) bad("\"settings\" must be a list of at most 64", "\"settings\" 은(는) 64개까지의 목록이어야 합니다");
        const std::string own = text(need(s, "id", "settings: "), "settings: \"id\""), in = "settings: " + own + ": ", kind = text(need(s, "type", in), in + "\"type\"");
        if (!named(own, kName) || !seen.insert(own).second) bad("settings: \"id\" must be 1 to 32 letters, digits or _, and not used twice: " + own, "settings: \"id\" 는 영문자, 숫자, _ 로 1~32자이고 겹치지 않아야 합니다: " + own);
        const char* saved = keep(p, id + "." + own);  // options.txt 에는 equilient.<애드온>.<설정>
        const std::string label = std::string("options.equilient.") + saved;
        const auto say = [&](const std::string& key, const Words& w) { p.addon.texts.push_back({keep(p, key), w.english, w.hangul}); };
        say(label, words(p, need(s, "name", in), in + "\"name\""));
        if (const Json* help = s.find("help")) say(label + ".tooltip", words(p, *help, in + "\"help\"", 300));
        const Json* first = s.find("default");
        Setting made{Setting::Toggle, saved};
        if (kind == "toggle") {
            if (first && !first->is(Type::Bool)) bad(in + "\"default\" must be true or false", in + "\"default\" 는 true 나 false 여야 합니다");
            made.initial = first && first->boolean();
        } else if (kind == "text") {
            made.kind = Setting::TextRow;
            made.most = s.find("max") ? whole(*s.find("max"), in + "max", 1, 1000) : 100;
            if (first) {
                if (!first->is(Type::String) || !Options::validText(first->string(), made.most))
                    bad(in + "invalid default text", in + "처음 글이 잘못되었습니다");
                made.initialText = keep(p, first->string());
            }
            if (const Json* hide = s.find("secret")) {
                if (!hide->is(Type::Bool)) bad(in + "secret must be true or false", in + "secret은 true나 false여야 합니다");
                if (hide->boolean()) made.secret = privateSettings;
            }
        } else if (kind == "slider") {
            made.kind = Setting::Slider;
            made.least = whole(need(s, "min", in), in + "\"min\"", -1000000, 1000000), made.most = whole(need(s, "max", in), in + "\"max\"", made.least + 1, 1000000);
            made.step = s.find("step") ? whole(*s.find("step"), in + "\"step\"", 1, made.most - made.least) : 1;
            if ((made.most - made.least) / made.step > 1000) bad(in + "more than 1000 steps", in + "단계가 1000개보다 많습니다");
            made.initial = first ? whole(*first, in + "\"default\"", made.least, made.most) : made.least;
            if (const Json* unit = s.find("unit")) made.unit = words(p, *unit, in + "\"unit\"", 8, true);
        } else if (kind == "choice") {
            const Json& options = need(s, "options", in);
            if (!options.is(Type::Array) || options.items().size() < 2 || options.items().size() > 16) bad(in + "\"options\" must be a list of 2 to 16 texts", in + "\"options\" 는 글 2~16개의 목록이어야 합니다");
            made.kind = Setting::Choice, made.least = 1, made.most = int(options.items().size());  // Lua 처럼 1 부터 센다
            for (int i = 1; i <= made.most; i++) say(label + "." + std::to_string(i), words(p, options.items()[std::size_t(i - 1)], in + "\"options\""));
            made.initial = first ? whole(*first, in + "\"default\"", 1, made.most) : 1;
        } else bad(in + "\"type\" must be toggle, slider, choice, text or header", in + "\"type\" 은 toggle, slider, choice, text, header 가운데 하나여야 합니다");
        p.addon.settings.push_back(made);
        p.options.push_back({own, saved, made.kind, made.secret != nullptr});
    }
}

void manifest(Loaded& p, const Pack& files, const std::string& version) {
    if (!files.has("addon.json")) bad("the file is missing", "파일이 없습니다");
    if (files.size("addon.json") > kManifestBytes) bad("larger than 256 KB", "256 KB보다 큽니다");
    Json j;
    try {
        j = Json::parse(*files.read("addon.json"));
    } catch (const std::exception& e) {
        bad(std::string("not valid JSON (") + e.what() + ")", std::string("JSON이 아닙니다 (") + e.what() + ")");
    }
    if (!j.is(Type::Object)) bad("must be an object {...}", "{...} 여야 합니다");
    if (const Json* given = j.find("id"); given && given->is(Type::String) && named(given->string(), kId) && !device(given->string())) p.addon.id = keep(p, given->string()), p.known = true;  // 아래에서 틀려도 누구인지는 안다
    if (const int api = whole(need(j, "api"), "\"api\"", 1, 1000000); api > kApi) bad("needs api " + std::to_string(api) + ", but this Equilient has api " + std::to_string(kApi) + ". Look for a newer version of the add-on", "api " + std::to_string(api) + "용인데 이 Equilient는 api " + std::to_string(kApi) + "입니다. 애드온의 새 판을 찾아 보세요");
    if (const Json* order = j.find("resources")) {
        if (!order->is(Type::String) || order->string() != "top") bad("resources", "expected top", "top 만 쓸 수 있습니다");
        p.top = true;
    }
    const std::string id = text(need(j, "id"), "\"id\"");
    if (!named(id, kId) || device(id)) bad("\"id\" must be 1 to 32 of a-z, 0-9, _ and -: " + id, "\"id\" 는 a-z, 0-9, _, - 로 1~32자여야 합니다: " + id);
    p.addon.id = keep(p, id), p.known = true;
    p.addon.name = words(p, need(j, "name"), "\"name\"");
    if (const Json* about = j.find("description")) p.addon.about = words(p, *about, "\"description\"", 200, true);
    if (const Json* v = j.find("version")) p.version = text(*v, "\"version\"", 24);
    if (const Json* v = j.find("author")) p.author = text(*v, "\"author\"", 40);
    if (const Json* versions = j.find("minecraft")) {  // 없으면 모든 버전
        std::string made;
        if (!versions->is(Type::Array)) bad("\"minecraft\" must be a list of versions", "\"minecraft\" 는 버전의 목록이어야 합니다");
        p.addon.without.insert(std::begin(kVersions), std::end(kVersions));
        for (const Json& v : versions->items()) made += (made.empty() ? "" : ", ") + text(v, "\"minecraft\"", 16), p.addon.without.erase(v.string());
        if (p.addon.without.count(version)) bad("made for Minecraft " + made + ", this is " + version, "Minecraft " + made + " 용입니다. 이것은 " + version + " 입니다");
    }
    if (const Json* list = j.find("needs")) {
        if (!list->is(Type::Array) || list->items().size() > 16) bad("needs must list up to 16 ids", "needs에는 id를 16개까지 적습니다");
        std::set<std::string> seen;
        for (const auto& v : list->items()) {
            if (!v.is(Type::String) || !named(v.string(), kId) || device(v.string()) || !seen.insert(v.string()).second)
                bad("invalid or repeated id in needs", "needs의 id가 잘못되었거나 겹칩니다");
            p.needs.push_back(v.string());
        }
    }
    if (const Json* list = j.find("keys")) keys(p, *list);
    if (const Json* list = j.find("web")) {
        if (!list->is(Type::Array) || list->items().size() > 16) bad("web must list up to 16 hosts", "web에는 호스트를 16개까지 적습니다");
        for (const auto& entry : list->items()) {
            auto name = entry.is(Type::String) ? entry.string() : std::string();
            for (char& c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (name.empty() || name != webHost("https://" + name) || !p.web.insert(name).second)
                bad("invalid or repeated host in web", "web의 호스트가 잘못되었거나 겹칩니다");
        }
    }
    if (const Json* list = j.find("settings")) settings(p, *list);
}

void measure(const Pack& files) {  // 펴기 전에 적힌 크기만 본다
    std::uint64_t total = 0;
    std::size_t count = 0;
    files.list("", [&](const std::string& name) {
        const std::uint64_t size = files.size(name);
        total += size, count++;
        if (size > kScriptBytes && name.size() > 4 && name.compare(name.size() - 4, 4, ".lua") == 0) bad(clean(name, 80), "larger than 1 MB", "1 MB보다 큽니다");
    });
    if (count > kFiles) bad(phrase("the add-on", "애드온"), "more than 4096 files", "파일이 4096개보다 많습니다");
    if (total > kPackageBytes) bad(phrase("the add-on", "애드온"), "larger than 64 MB unpacked", "풀면 64 MB보다 큽니다");
}

const Loader loader(read, again);

}  // namespace

std::shared_ptr<Pack> Loaded::open() const {
    std::error_code none;
    if (fs::is_directory(path, none)) return Pack::open(path, true);
    // 파일은 통째로 읽어 둔다. 게임이 도는 동안에도 사용자가 그 파일을 바꾸거나 지울 수 있게
    if (fs::file_size(path, none) > kPackageBytes) bad(phrase("the add-on", "애드온"), "larger than 64 MB", "64 MB보다 큽니다");
    std::ifstream in(path, std::ios::binary);
    return Pack::fromZip({std::istreambuf_iterator<char>(in), {}}, true);
}

bool hasResources(const Pack& files, bool required) {
    constexpr std::string_view root = "resources/assets/";
    bool assets = false;
    files.list(root, [&](const std::string& path) {
        if (path.back() == '/') return;
        auto name = path.substr(root.size());
        const auto slash = name.find('/');
        if (!slash || slash == name.npos || path.find("/../") != name.npos || name.find("//") != name.npos ||
            !validNamespace(name.substr(0, slash)) || !validPath(name.substr(slash + 1)))
            bad("resources", "invalid asset path", "잘못된 자원 경로입니다");
        assets = true;
    });
    if (required && !assets) bad("resources", "missing assets", "assets 가 없습니다");
    if (assets && files.has("resources/pack.mcmeta")) try {
        if (!Json::first(*files.read("resources/pack.mcmeta")).is(Type::Object)) throw std::runtime_error("metadata");
    } catch (const std::exception&) {
        bad("resources/pack.mcmeta", "invalid metadata", "팩 정보가 올바르지 않습니다");
    }
    return assets;
}

std::shared_ptr<Loaded> one(const fs::path& at, const std::string& version) {
    auto p = std::make_shared<Loaded>();
    p->path = at, p->file = at.filename().u8string();
    p->addon.id = keep(*p, clean(at.stem().u8string(), 64)), p->addon.name = {p->addon.id, p->addon.id};  // addon.json 을 읽기 전까지는 파일 이름으로 보인다
    try {
        const auto files = p->open();
        measure(*files), manifest(*p, *files, version);
        if (hasResources(*files, p->top)) {
            p->resources = [raw = p.get()] {
                auto opened = raw->open();
                measure(*opened);
                hasResources(*opened, true);
                return opened->subtree("resources/");
            };
        } else if (!files->has("main.lua")) bad("main.lua", "the file is missing", "파일이 없습니다");
        if (!files->has("main.lua")) return p;
    } catch (const Bad& e) {
        p->problem = e.what();
    } catch (const std::exception&) {
        p->problem = phrase("This is not a zip file, or it cannot be read.", "zip 파일이 아니거나 읽을 수 없습니다.");
    }
    Loaded* raw = p.get();  // 애드온은 프로그램이 끝날 때까지 남는다 (addons.cpp)
    p->enable = [raw] { raw->enabled = true; };
    p->addon.open = [raw](const Host& host) { return connect(*raw, host); };
    p->addon.chat = [raw](const ChatPlace& place) { return attach(*raw, place); };
    return p;
}

std::vector<std::shared_ptr<Package>> read(const fs::path& folder, const std::string& version) {
    std::vector<fs::path> found;
    std::error_code none;
    for (const auto& e : fs::directory_iterator(folder, none)) {
        const fs::path name = e.path().filename();
        if (name.native().front() == L'.') continue;  // 베끼는 중인 것 (addons::adopt)
        if (e.is_directory(none) ? fs::exists(e.path() / "addon.json", none) : _wcsicmp(name.extension().c_str(), L".eqa") == 0) found.push_back(e.path());
    }
    std::sort(found.begin(), found.end());
    if (found.size() > kPackages) logWarn("Only the first %zu add-ons are read", kPackages), found.resize(kPackages);
    std::vector<std::shared_ptr<Package>> out;
    std::vector<std::weak_ptr<Loaded>> peers;
    for (const fs::path& at : found) {
        auto p = one(at, version);
        peers.push_back(p), out.push_back(std::move(p));
    }
    for (const auto& p : peers) p.lock()->peers = peers;
    return out;
}

}  // namespace mc::addons::lua
