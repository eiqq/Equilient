#include "wardrobe.h"
#include "crypto.h"
#include "encode.h"
#include "json.h"
#include "words.h"

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <iterator>

namespace mc::wardrobe {
namespace fs = std::filesystem;
namespace {

constexpr const char* kProfile = "https://api.minecraftservices.com/minecraft/profile";

[[noreturn]] void fail(const char* english, const char* hangul) { throw Trouble(phrase(english, hangul)); }
[[noreturn]] void strange() { fail("Mojang sent something unexpected.", "모장 서버의 답을 읽지 못했습니다."); }

HttpReply ask(const login::Transport& send, const login::Request& r) {
    HttpReply got;
    try { got = send(r); } catch (...) {
        if (r.method != "GET") fail("Mojang did not answer. It may have changed already. Go back and open this screen again to see.", "모장 서버의 답을 받지 못했습니다. 이미 바뀌었을 수 있으니 뒤로 갔다가 다시 열어 확인해 주세요.");
        fail("Could not reach Mojang. Please try again.", "모장 서버에 연결하지 못했습니다. 잠시 뒤에 다시 해 주세요.");
    }  // 예외에 주소나 머리글이 담겼을 수 있다
    if (got.status >= 200 && got.status < 300) return got;
    if (got.status == 401 || got.status == 403) fail("Mojang no longer accepts this sign-in. Please sign in again.", "로그인이 만료되었습니다. 다시 로그인해 주세요.");
    if (got.status == 429) fail("Mojang says this was done too often. Wait a few minutes and try again.", "너무 자주 바꿨습니다. 몇 분 뒤에 다시 해 주세요.");
    if (got.status >= 500) fail("Mojang's server is having trouble. Please try again later.", "모장 서버에 문제가 있습니다. 잠시 뒤에 다시 해 주세요.");
    throw Trouble(phrase("Mojang refused this (", "모장이 받아 주지 않았습니다 (") + std::to_string(got.status) + ").");
}

Look from(const std::string& body) {
    try {
        const Json root = Json::parse(body);
        Look out;
        if (const Json* skins = root.find("skins")) for (const Json& s : skins->items()) if (s.string("state", "") == "ACTIVE") out.skin = s.string("url", ""), out.slim = s.string("variant", "") == "SLIM" || s.string("variant", "") == "slim";
        if (const Json* capes = root.find("capes")) for (const Json& c : capes->items()) out.capes.push_back({c.string("id", ""), c.string("alias", ""), c.string("url", ""), c.string("state", "") == "ACTIVE"});
        return out;
    } catch (const JsonError&) { strange(); }
}
Look after(const login::Transport& send, const std::string& token, const HttpReply& got) {  // 바뀐 모습은 답에 실려 온다. 없으면 다시 묻는다
    return got.body.find("\"skins\"") != got.body.npos ? from(got.body) : look(send, token);
}

Look wear(const login::Transport& send, const std::string& token, const Bytes& png, bool slim) {
    std::string edge = "----skin";
    for (const std::uint8_t b : randomBytes(16)) edge += "0123456789abcdef"[b >> 4], edge += "0123456789abcdef"[b & 15];
    std::string body = "--" + edge + "\r\nContent-Disposition: form-data; name=\"variant\"\r\n\r\n" + (slim ? "slim" : "classic") +
                       "\r\n--" + edge + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"skin.png\"\r\nContent-Type: image/png\r\n\r\n";
    body.append(reinterpret_cast<const char*>(png.data()), png.size());
    body += "\r\n--" + edge + "--\r\n";
    return after(send, token, ask(send, {"POST", std::string(kProfile) + "/skins", "multipart/form-data; boundary=" + edge, token, std::move(body)}));
}
Look bare(const login::Transport& send, const std::string& token) { return after(send, token, ask(send, {"DELETE", std::string(kProfile) + "/skins/active", {}, token, {}})); }
Look drape(const login::Transport& send, const std::string& token, const std::string& cape) {
    const std::string at = std::string(kProfile) + "/capes/active";
    if (cape.find_first_not_of("0123456789abcdefABCDEF-") != cape.npos) strange();
    return after(send, token, cape.empty() ? ask(send, {"DELETE", at, {}, token, {}}) : ask(send, {"PUT", at, "application/json", token, "{\"capeId\":\"" + cape + "\"}"}));
}

Bytes bytesOf(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(in), {});
}
constexpr std::string_view kSlim = "-slim", kWide = "-wide";
bool ends(const std::string& s, std::string_view tail) { return s.size() > tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0; }
fs::path placeFor(const fs::path& folder, const std::string& name, const char* mark) {  // 아직 없는 이름
    fs::path at = folder / fs::u8path(name + mark + ".png");
    for (int n = 2; fs::exists(at); n++) at = folder / fs::u8path(name + " (" + std::to_string(n) + ")" + mark + ".png");
    return at;
}
const char* markFor(const Image& image, bool slim) { return thin(image) == slim ? "" : slim ? kSlim.data() : kWide.data(); }

}  // namespace

std::vector<Kept> kept(const fs::path& folder) {
    std::vector<std::pair<fs::file_time_type, fs::path>> found;
    std::error_code none, stop;
    for (fs::directory_iterator it(folder, stop), end; !stop && it != end; it.increment(stop))
        if (const auto& e = *it; e.is_regular_file(none) && !_wcsicmp(e.path().extension().c_str(), L".png") && e.file_size(none) <= 1 << 20) found.emplace_back(e.last_write_time(none), e.path());
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<Kept> out;
    for (const auto& [time, file] : found) try {
        if (out.size() == 1000) break;
        Image image = read(bytesOf(file));
        Kept one{file, file.stem().u8string(), thin(image), {}};
        if (ends(one.name, kSlim) || ends(one.name, kWide)) one.slim = ends(one.name, kSlim), one.name.resize(one.name.size() - kSlim.size());
        one.image = std::move(image), out.push_back(std::move(one));
    } catch (const std::exception&) {}  // 스킨이 아니다
    return out;
}

fs::path keep(const Bytes& png, bool slim, const fs::path& folder, const std::string& name, bool sure, const std::vector<Kept>* shelf) {
    const Image raw = read(png);
    std::vector<Kept> own;
    if (!shelf) own = kept(folder), shelf = &own;
    for (const Kept& k : *shelf) if (same(k.image, raw)) return sure ? arms(k, slim) : k.file;
    std::string plain;
    for (const char c : name) plain += static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos ? '_' : c;
    for (const char* device : {"con", "prn", "aux", "nul"}) if (!_stricmp(plain.c_str(), device)) plain = '_' + plain;  // 이런 이름의 플레이어도 있는데 윈도우는 파일 이름으로 쓰지 못한다
    fs::create_directories(folder);
    const fs::path to = placeFor(folder, plain.empty() ? "skin" : plain, markFor(raw, slim));
    return store(to, png.data(), png.size()), to;
}

fs::path arms(const Kept& one, bool slim) {
    const fs::path folder = one.file.parent_path();
    const char* mark = markFor(read(bytesOf(one.file)), slim);
    if (one.slim == slim) return one.file;
    const fs::path to = placeFor(folder, one.name, mark);
    return fs::rename(one.file, to), to;
}

bool same(const Image& a, const Image& b) {
    if (a.width != b.width || a.height != b.height || a.rgba.size() != b.rgba.size()) return false;
    for (std::size_t i = 0; i < a.rgba.size(); i += 4) {
        const bool clear = !a.rgba[i + 3];
        if (clear != !b.rgba[i + 3] || (!clear && !std::equal(&a.rgba[i], &a.rgba[i] + 3, &b.rgba[i]))) return false;
    }
    return true;
}

std::string textures(const std::string& skin, bool slim, const std::string& cape) {
    std::string all;
    if (!skin.empty()) all = "\"SKIN\":{\"url\":\"" + skin + "\"" + (slim ? ",\"metadata\":{\"model\":\"slim\"}" : "") + "}";
    if (!cape.empty()) all += (all.empty() ? "" : ",") + ("\"CAPE\":{\"url\":\"" + cape + "\"}");
    const std::string json = "{\"textures\":{" + all + "}}";
    return base64(reinterpret_cast<const std::uint8_t*>(json.data()), json.size());
}

Look look(const login::Transport& send, const std::string& token) { return from(ask(send, {"GET", kProfile, {}, token, {}}).body); }

Bytes fetch(const std::string& url) {
    return httpGet(url.compare(0, 7, "http://") == 0 ? "https://" + url.substr(7) : url, {}, 1 << 20, {}, [](std::string_view to) { return webHost(to) == "textures.minecraft.net"; });
}

Outcome apply(const login::Transport& send, const Fetch& get, const std::string& token, const Change& c, const fs::path& folder, const std::string& name, const std::vector<Standard>& standard) {
    const Look now = look(send, token);  // 화면을 열어 둔 사이에 다른 곳에서 갈아입었을 수 있다. 그것을 저장해야 한다
    Outcome out{now, {}};
    if (!c.png && !c.bare && c.slim && now.skin != c.seen) fail("Your skin was changed somewhere else meanwhile. Go back and open this screen again.", "그사이 다른 곳에서 스킨이 바뀌었습니다. 뒤로 갔다가 다시 열어 주세요.");
    const bool refit = !c.png && !c.bare && c.slim && *c.slim != now.slim;
    if (c.png || c.bare || refit) {
        Bytes worn;
        if (!now.skin.empty()) try {
            worn = get(now.skin);
            const Image old = read(worn);
            if (!refit && std::none_of(standard.begin(), standard.end(), [&](const Standard& s) { return same(s.image, old); })) keep(worn, now.slim, folder, name, true);
        } catch (const std::exception&) { fail("Your present skin could not be saved, so nothing was changed.", "지금 스킨을 저장하지 못해서 바꾸지 않았습니다."); }
        if (refit && worn.empty()) fail("The arms of a default skin cannot be changed.", "기본 스킨의 팔은 바꿀 수 없습니다.");
        out.look = c.bare ? bare(send, token) : wear(send, token, c.png ? *c.png : worn, c.slim.value_or(false));
    }
    if (c.cape) try {
        out.look = drape(send, token, *c.cape);
    } catch (const Trouble& e) {
        if (!(c.png || c.bare || refit)) throw;
        out.trouble = phrase("The skin was changed, but not the cape. ", "스킨은 바꿨지만 망토는 바꾸지 못했습니다. ") + std::string(e.what());
    }
    return out;
}

Image read(const Bytes& png) {
    const auto sized = [](std::uint32_t w, std::uint32_t h) {
        if (w != 64 || (h != 64 && h != 32)) throw Trouble(phrase("A skin has to be 64x64 or 64x32. This picture is ", "스킨은 64x64나 64x32여야 합니다. 이 그림은 ") + std::to_string(w) + "x" + std::to_string(h) + phrase(".", "입니다."));
    };
    const auto big = [&](int at) { return std::uint32_t(png[at]) << 24 | png[at + 1] << 16 | png[at + 2] << 8 | png[at + 3]; };
    if (png.size() > 24 && !std::memcmp(png.data() + 12, "IHDR", 4)) sized(big(16), big(20));  // 풀기 전에 머리에서 본다. 작은 파일이 몇 GB 로 풀릴 수 있다
    else fail("That file is not a PNG picture.", "PNG 그림이 아닙니다.");
    auto image = Image::decode(png.data(), png.size());
    if (!image) fail("That file is not a PNG picture.", "PNG 그림이 아닙니다.");
    return sized(image->width, image->height), std::move(*image);
}

bool thin(const Image& skin) {
    if (skin.height != 64) return false;
    for (int y = 20; y < 32; y++) for (int x = 54; x < 56; x++) if (skin.rgba[std::size_t(y * 64 + x) * 4 + 3]) return false;
    return true;
}

}  // namespace mc::wardrobe
