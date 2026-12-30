#include "accounts.h"
#include "app_name.h"
#include "json.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dpapi.h>
#include <wincrypt.h>

#include <algorithm>
#include <fstream>

#pragma comment(lib, "crypt32")

namespace mc {
namespace {

std::string hex(const Uuid& id) {
    std::string out;
    for (const std::uint8_t b : id) out += "0123456789abcdef"[b >> 4], out += "0123456789abcdef"[b & 15];
    return out;
}

Uuid unhex(const std::string& s) {
    Uuid id{};
    if (s.size() == 32 && s.find_first_not_of("0123456789abcdef") == s.npos)
        for (std::size_t i = 0; i < 16; i++) id[i] = std::uint8_t(std::stoi(s.substr(i * 2, 2), nullptr, 16));
    return id;
}

std::string locked(std::string plain) {  // 잠가서 base64 로. 못 잠그면 빈 것 (적지 않는다)
    DATA_BLOB in{DWORD(plain.size()), reinterpret_cast<BYTE*>(plain.data())}, out{};
    const bool ok = CryptProtectData(&in, L"" APP_NAME, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out) != 0;
    SecureZeroMemory(plain.data(), plain.size());
    if (!ok) return {};
    std::string text;
    DWORD n = 0;
    if (CryptBinaryToStringA(out.pbData, out.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &n)) {
        text.resize(n);
        CryptBinaryToStringA(out.pbData, out.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, text.data(), &n);
        text.resize(n);
    }
    LocalFree(out.pbData);
    return text;
}

std::string unlocked(const std::string& text) {  // 다른 PC 나 다른 사용자가 잠근 것이면 빈 것
    DWORD n = 0;
    if (text.empty() || !CryptStringToBinaryA(text.data(), DWORD(text.size()), CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr)) return {};
    std::vector<BYTE> bytes(n);
    CryptStringToBinaryA(text.data(), DWORD(text.size()), CRYPT_STRING_BASE64, bytes.data(), &n, nullptr, nullptr);
    DATA_BLOB in{n, bytes.data()}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    std::string plain(reinterpret_cast<const char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return plain;
}

}  // namespace

Accounts::Accounts(std::filesystem::path path, const Uuid& mine) : file(std::move(path)), current(mine), guest(mine != Uuid{}) {
    std::ifstream in(file, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    if (text.empty()) return;
    try {
        const Json root = Json::parse(text);
        chosen = unhex(root.string("active", {}));
        if (!guest) current = chosen;
        for (const Json& saved : root.at("accounts").items()) {
            login::Player p;
            p.name = saved.at("name").string(), p.id = unhex(saved.at("id").string());
            // 잠근 것: 끝나는 때, 토큰, 갱신 토큰을 빈칸으로 이은 것
            const std::string plain = unlocked(saved.string("secret", {}));
            const std::size_t a = plain.find(' '), b = plain.find(' ', a + 1);
            if (a != plain.npos && b != plain.npos) p.expires = std::stoll(plain), p.token = plain.substr(a + 1, b - a - 1), p.refresh = plain.substr(b + 1);
            if (p.id != Uuid{} && !p.name.empty()) list.push_back(std::move(p));
        }
    } catch (const std::exception&) {}  // 망가진 파일이면 읽은 데까지. 다시 로그인하면 새로 적는다
}

bool Accounts::reread() {
    const login::Player* mine = active();
    Accounts saved(file);
    std::vector<login::Player> now = std::move(saved.list);
    if (guest) chosen = saved.chosen;
    const bool gone = mine && std::none_of(now.begin(), now.end(), [&](const login::Player& p) { return p.id == current; });
    if (gone) now.push_back(*mine);  // 지금 쓰는 것은 다른 창이 지웠어도 끌 때까지 쓴다
    list = std::move(now);
    return !gone;
}

login::Player* Accounts::active() {
    const auto it = std::find_if(list.begin(), list.end(), [&](const login::Player& p) { return p.id == current; });
    return it == list.end() ? nullptr : &*it;
}

void Accounts::choose(std::size_t index) {
    if (index >= list.size() || list[index].id == current) return;
    chosen = current = list[index].id;
    if (reread() || !guest) save();  // 런처에서 지운 계정이면 되살리지 않는다 (remember)
}

void Accounts::remember(login::Player player) {
    const bool kept = reread() || !guest;
    current = player.id;
    if (!guest) chosen = current;
    if (login::Player* known = active()) *known = std::move(player);
    else list.push_back(std::move(player));
    if (kept) save();  // 런처에서 지운 계정을, 그 계정으로 놀던 게임이 로그인을 이으면서 되살리지 않는다
}

void Accounts::remove(std::size_t index) {
    if (index >= list.size()) return;
    const Uuid gone = list[index].id;
    reread();
    const auto it = std::find_if(list.begin(), list.end(), [&](const login::Player& p) { return p.id == gone; });
    if (it != list.end()) index = std::size_t(it - list.begin()), list.erase(it);
    if (gone == current) chosen = current = list.empty() ? Uuid{} : list[std::min(index, list.size() - 1)].id;
    save();
}

void Accounts::save() const {
    std::string text = "{\n  \"active\": \"" + hex(chosen) + "\",\n  \"accounts\": [";
    for (const login::Player& p : list) {
        if (p.name.find_first_of("\"\\") != p.name.npos) continue;
        text += std::string(&p == list.data() ? "" : ",") + "\n    {\"name\": \"" + p.name + "\", \"id\": \"" + hex(p.id) + "\", \"secret\": \"" +
                (p.refresh.empty() ? "" : locked(std::to_string(p.expires) + " " + p.token + " " + p.refresh)) + "\"}";
    }
    text += "\n  ]\n}\n";
    const std::filesystem::path next = file.wstring() + L".tmp";
    {
        std::ofstream out(next, std::ios::binary);
        if (!(out << text) || !out.flush()) return;  // 적지 못해도 이번 판은 그대로 논다
    }
    MoveFileExW(next.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
}

}  // namespace mc
