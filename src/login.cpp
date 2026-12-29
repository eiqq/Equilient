#include "login.h"
#include "app_name.h"
#include "crypto.h"
#include "json.h"
#include "words.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>

#include <chrono>
#include <ctime>
#include <thread>

#pragma comment(lib, "ws2_32")
#pragma comment(lib, "bcrypt")

namespace mc::login {
namespace {

constexpr const char* kPage = "https://login.microsoftonline.com/consumers/oauth2/v2.0/authorize";
constexpr const char* kToken = "https://login.microsoftonline.com/consumers/oauth2/v2.0/token";
constexpr const char* kScope = "XboxLive.signin offline_access";
constexpr const char* kForm = "application/x-www-form-urlencoded";
constexpr const char* kJson = "application/json";

std::string escaped(std::string_view s) {  // 주소와 양식에 넣을 수 있게
    std::string out;
    for (const unsigned char c : s)
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') out += char(c);
        else out += '%', out += "0123456789ABCDEF"[c >> 4], out += "0123456789ABCDEF"[c & 15];
    return out;
}

std::string unescaped(std::string_view s) {
    std::string out;
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (std::size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && digit(s[i + 1]) >= 0 && digit(s[i + 2]) >= 0) out += char(digit(s[i + 1]) * 16 + digit(s[i + 2])), i += 2;
        else out += s[i] == '+' ? ' ' : s[i];
    }
    return out;
}

std::string inQuotes(std::string_view s) {  // JSON 의 글자. 토큰은 ASCII 뿐이다
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) < 32) throw Error(Why::Service);
        out += c;
    }
    return out += '"';
}

std::string base64url(const std::uint8_t* data, std::size_t n) {
    static const char* const kLetters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    for (std::size_t i = 0; i < n; i += 3) {
        const unsigned v = data[i] << 16 | (i + 1 < n ? data[i + 1] << 8 : 0) | (i + 2 < n ? data[i + 2] : 0);
        out += kLetters[v >> 18], out += kLetters[v >> 12 & 63];
        if (i + 1 < n) out += kLetters[v >> 6 & 63];
        if (i + 2 < n) out += kLetters[v & 63];
    }
    return out;
}

HttpReply ask(const Transport& send, const Request& r) {
    try {
        return send(r);
    } catch (...) {  // 전송기의 예외에 주소나 머리글이 담겼을 수 있다
        throw Error(Why::Network);
    }
}

std::string id() {  // 요청 번호 (UUID 꼴)
    const Bytes b = randomBytes(16);
    std::string out;
    for (std::size_t i = 0; i < b.size(); i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out += '-';
        out += "0123456789abcdef"[b[i] >> 4], out += "0123456789abcdef"[b[i] & 15];
    }
    return out;
}

Player minecraft(const Transport& send, const std::string& microsoft, std::string refresh) {
    // Xbox Live
    const HttpReply user = ask(send, {"POST", "https://user.auth.xboxlive.com/user/authenticate", kJson, {},
        R"({"Properties":{"AuthMethod":"RPS","SiteName":"user.auth.xboxlive.com","RpsTicket":)" + inQuotes("d=" + microsoft) + R"(},"RelyingParty":"http://auth.xboxlive.com","TokenType":"JWT"})"});
    if (user.status != 200) throw Error(Why::Service);
    const std::string userToken = Json::parse(user.body).at("Token").string();
    // 마인크래프트에 쓸 허가
    const HttpReply xsts = ask(send, {"POST", "https://xsts.auth.xboxlive.com/xsts/authorize", kJson, {},
        R"({"Properties":{"SandboxId":"RETAIL","UserTokens":[)" + inQuotes(userToken) + R"(]},"RelyingParty":"rp://api.minecraftservices.com/","TokenType":"JWT"})"});
    if (xsts.status == 401) {
        const Json said = Json::parse(xsts.body);
        const Json* reason = said.find("XErr");
        switch (reason ? std::int64_t(reason->number()) : 0) {
            case 2148916227: throw Error(Why::Banned);
            case 2148916233: throw Error(Why::NoXbox);
            case 2148916235: throw Error(Why::Country);
            case 2148916236: case 2148916237: throw Error(Why::Adult);
            case 2148916238: throw Error(Why::Child);
            default: throw Error(Why::Service);
        }
    }
    if (xsts.status != 200) throw Error(Why::Service);
    const Json allowed = Json::parse(xsts.body);
    const auto& who = allowed.at("DisplayClaims").at("xui").items();
    if (who.empty()) throw Error(Why::Service);
    // 마인크래프트
    const HttpReply entered = ask(send, {"POST", "https://api.minecraftservices.com/authentication/login_with_xbox", kJson, {},
        R"({"identityToken":)" + inQuotes("XBL3.0 x=" + who[0].at("uhs").string() + ";" + allowed.at("Token").string()) + "}"});
    if (entered.status == 403) throw Error(Why::NotApproved);  // 모장이 아직 이 앱을 허락하지 않았다
    if (entered.status != 200) throw Error(Why::Service);
    const Json given = Json::parse(entered.body);
    Player p = owner(send, given.at("access_token").string());
    p.refresh = std::move(refresh), p.expires = std::int64_t(std::time(nullptr)) + given.integer("expires_in", 86400);
    return p;
}

Player exchange(const Transport& send, const std::string& form, const std::string& old) {
    const HttpReply r = ask(send, {"POST", kToken, kForm, {}, form});
    try {
        if (r.status != 200) {
            const std::string error = r.status == 400 || r.status == 401 ? Json::parse(r.body).string("error", {}) : std::string();
            throw Error(error == "invalid_grant" || error == "interaction_required" || error == "consent_required" ? Why::Expired : Why::Service);
        }
        const Json given = Json::parse(r.body);
        return minecraft(send, given.at("access_token").string(), given.string("refresh_token", old));
    } catch (const JsonError&) {
        throw Error(Why::Service);
    }
}

}  // namespace

Player owner(const Transport& send, const std::string& token) {
    const auto get = [&](const std::string& what) {
        HttpReply r = ask(send, {"GET", "https://api.minecraftservices.com/" + what, {}, token, {}});
        if (r.status == 401) throw Error(Why::Expired);
        return r;
    };
    Player p;
    p.token = token;
    // 게임을 샀는가 (Game Pass 도 여기 나온다)
    const HttpReply owned = get("entitlements/license?requestId=" + id());
    if (owned.status != 200) throw Error(Why::Service);
    const Json bought = Json::parse(owned.body);
    bool has = false;
    if (const Json* items = bought.find("items"))
        for (const Json& item : items->items()) {
            const std::string name = item.string("name", {});
            has = has || name == "game_minecraft" || name == "product_minecraft";
        }
    if (!has) throw Error(Why::NotOwned);
    const HttpReply profile = get("minecraft/profile");
    if (profile.status == 404) throw Error(Why::NoName);
    if (profile.status != 200) throw Error(Why::Service);
    const Json me = Json::parse(profile.body);
    p.name = me.at("name").string();
    const std::string& digits = me.at("id").string();
    if (digits.size() != 32 || digits.find_first_not_of("0123456789abcdefABCDEF") != digits.npos || p.name.empty()) throw Error(Why::Service);
    for (std::size_t i = 0; i < 16; i++) p.id[i] = std::uint8_t(std::stoi(digits.substr(i * 2, 2), nullptr, 16));
    return p;
}

HttpReply send(const Request& r) {
    std::vector<std::pair<std::string, std::string>> headers{{"Accept", "application/json"}};
    if (!r.type.empty()) headers.emplace_back("Content-Type", r.type);
    if (!r.bearer.empty()) headers.emplace_back("Authorization", "Bearer " + r.bearer);
    if (r.url.find(".auth.xboxlive.com/") != r.url.npos) headers.emplace_back("x-xbl-contract-version", "1");
    return httpSend(r.method, r.url, headers, r.body);
}

bool Player::fresh() const { return !token.empty() && expires - std::int64_t(std::time(nullptr)) > 3600; }

std::string challenge(const std::string& verifier) {
    std::uint8_t hash[32];
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, PUCHAR(verifier.data()), ULONG(verifier.size()), hash, sizeof hash) != 0) throw Error(Why::Service);
    return base64url(hash, sizeof hash);
}

std::string page(const std::string& client, const std::string& redirect, const std::string& state, const std::string& verifier) {
    // select_account: 부계정을 더할 때 브라우저에 들어 있는 계정으로 곧장 넘어가지 않게
    return std::string(kPage) + "?client_id=" + escaped(client) + "&response_type=code&response_mode=query&redirect_uri=" + escaped(redirect) + "&scope=" + escaped(kScope) +
           "&state=" + escaped(state) + "&code_challenge=" + challenge(verifier) + "&code_challenge_method=S256&prompt=select_account";
}

Player withCode(const Transport& send, const std::string& client, const std::string& redirect, const std::string& code, const std::string& verifier) {
    return exchange(send, "client_id=" + escaped(client) + "&grant_type=authorization_code&code=" + escaped(code) + "&redirect_uri=" + escaped(redirect) +
                          "&code_verifier=" + escaped(verifier) + "&scope=" + escaped(kScope), {});
}

Player renew(const Transport& send, const std::string& client, const std::string& refresh) {
    return exchange(send, "client_id=" + escaped(client) + "&grant_type=refresh_token&refresh_token=" + escaped(refresh) + "&scope=" + escaped(kScope), refresh);
}

// ---- 브라우저가 돌아오는 곳 ----

Loopback::Loopback() : four(INVALID_SOCKET), six(INVALID_SOCKET) {
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    const BOOL alone = TRUE;  // 다른 프로그램이 같은 포트를 가로채지 못하게
    sockaddr_in a{};
    int size = sizeof a;
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    four = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (four == INVALID_SOCKET || setsockopt(four, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&alone), sizeof alone) != 0 || bind(four, reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0 ||
        listen(four, 4) != 0 || getsockname(four, reinterpret_cast<sockaddr*>(&a), &size) != 0) {
        if (four != INVALID_SOCKET) closesocket(four);
        throw Error(Why::Network);
    }
    port = ntohs(a.sin_port);
    sockaddr_in6 b{};  // localhost 를 ::1 로 먼저 찾는 브라우저를 위해. 없어도 127.0.0.1 로 온다
    b.sin6_family = AF_INET6, b.sin6_addr = in6addr_loopback, b.sin6_port = a.sin_port;
    six = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    if (six != INVALID_SOCKET && (setsockopt(six, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&alone), sizeof alone) != 0 || bind(six, reinterpret_cast<const sockaddr*>(&b), sizeof b) != 0 || listen(six, 4) != 0))
        closesocket(six), six = INVALID_SOCKET;
}

Loopback::~Loopback() {
    closesocket(four);
    if (six != INVALID_SOCKET) closesocket(six);
    WSACleanup();
}

std::string Loopback::code(const std::string& state, const std::atomic<bool>& stop) const {
    const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(15);
    while (!stop && std::chrono::steady_clock::now() < until) {
        fd_set ready;
        FD_ZERO(&ready);
        FD_SET(four, &ready);
        if (six != INVALID_SOCKET) FD_SET(six, &ready);
        const timeval wait{0, 200000};
        if (select(0, &ready, nullptr, nullptr, &wait) <= 0) continue;
        for (const SOCKET listener : {SOCKET(four), SOCKET(six)}) {
            if (listener == INVALID_SOCKET || !FD_ISSET(listener, &ready)) continue;
            const SOCKET peer = accept(listener, nullptr, nullptr);
            if (peer == INVALID_SOCKET) continue;
            struct Close { SOCKET s; ~Close() { shutdown(s, SD_SEND), closesocket(s); } } close{peer};
            const DWORD limit = 1000;  // 브라우저는 아무 말도 안 할 연결을 미리 열어 두기도 한다
            setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&limit), sizeof limit);
            std::string head;
            char part[2048];
            while (head.find("\r\n\r\n") == head.npos && head.size() < 16384) {
                const int n = recv(peer, part, sizeof part, 0);
                if (n <= 0) break;
                head.append(part, std::size_t(n));
            }
            const std::size_t question = head.find('?'), end = head.find(' ', 4);
            std::vector<std::pair<std::string, std::string>> fields;
            if (head.compare(0, 4, "GET ") == 0 && question < end && end != head.npos)
                for (std::size_t at = question + 1; at < end;) {
                    const std::size_t next = std::min(head.find('&', at), end), equals = std::min(head.find('=', at), next);
                    fields.emplace_back(unescaped(std::string_view(head).substr(at, equals - at)), equals < next ? unescaped(std::string_view(head).substr(equals + 1, next - equals - 1)) : std::string());
                    at = next + 1;
                }
            const auto field = [&](const char* name) {
                for (const auto& [key, value] : fields) if (key == name) return value;
                return std::string();
            };
            const bool mine = !state.empty() && field("state") == state;
            const std::string code = field("code"), refused = field("error");
            const std::string body = !mine ? "" : std::string("<!doctype html><meta charset=utf-8><title>" APP_NAME "</title><body style=\"font:18px sans-serif;text-align:center;margin-top:20vh\"><p>") +
                (code.empty() ? phrase("Not signed in. You can close this page and go back to " APP_NAME ".", "로그인하지 않았습니다. 이 페이지를 닫고 " APP_NAME "로 돌아가세요.")
                              : phrase("Signed in. You can close this page and go back to " APP_NAME ".", "로그인했습니다. 이 페이지를 닫고 " APP_NAME "로 돌아가세요."));
            const std::string reply = std::string(mine ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found") + "\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
            ::send(peer, reply.data(), int(reply.size()), 0);
            if (!mine) continue;
            if (!code.empty()) return code;
            if (!refused.empty()) throw Error(refused == "access_denied" ? Why::Cancelled : Why::Service);
        }
    }
    throw Error(Why::Cancelled);
}

// ---- 뒤에서 ----

void SignIn::run(std::function<Player()> work) {
    std::thread([s = state, work = std::move(work)] {
        try {
            s->player = work();
        } catch (const Error& e) {
            s->why = e.why;
        } catch (...) {
            s->why = Why::Service;
        }
        s->step = 2;
    }).detach();
}

SignIn::SignIn(const std::string& client, const std::function<void(const std::string&)>& browse, Transport send) {
    const auto back = std::make_shared<Loopback>();
    const auto secret = [] { const Bytes b = randomBytes(32); return base64url(b.data(), b.size()); };
    const std::string verifier = secret(), once = secret();
    state->step = 0;
    browse(page(client, back->address(), once, verifier));
    run([s = state.get(), back, once, verifier, client, send = std::move(send)] {
        const std::string code = back->code(once, s->stop);
        s->step = 1;
        return withCode(send, client, back->address(), code, verifier);
    });
}

SignIn::SignIn(const std::string& client, const std::string& refresh, Transport send) {
    run([client, refresh, send = std::move(send)] { return renew(send, client, refresh); });
}

}  // namespace mc::login
