#include "account.h"
#include "json.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>

#include <algorithm>
#include <charconv>

#pragma comment(lib, "crypt32")

namespace mc::account {
namespace {

constexpr std::string_view discovery = "https://discovery.minecraftservices.com/minecraft/client";
constexpr std::string_view origin = "https://api.minecraftservices.com/";

bool printable(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return c > 32 && c < 127; });
}

std::string request(const Transport& send, const std::string& url, std::optional<std::string_view> token, bool post = false) {
    // 경로를 서비스 목록에서 받아도 토큰을 보낼 호스트는 제한한다.
    if (!printable(url) || (url.compare(0, origin.size(), origin) && (token || url != discovery))) throw Error();
    Request r{post ? "POST" : "GET", url, {}, post ? "application/json; charset=utf-8" : ""};
    struct Wipe {
        std::string& header;
        ~Wipe() { SecureZeroMemory(header.data(), header.size()); }
    } wipe{r.authorization};
    if (token) {
        if (!printable(*token)) throw Error();
        r.authorization.reserve(7 + token->size());
        r.authorization.append("Bearer ").append(*token);
    }
    HttpReply reply;
    try {
        reply = send(r);
    } catch (...) {
        // 전송기가 예외에 헤더를 담았을 수 있다.
        throw Error();
    }
    if (reply.status < 200 || reply.status >= 300) throw Error(reply.status);
    return std::move(reply.body);
}

Json get(const Transport& send, const std::string& url, std::optional<std::string_view> token = {}) {
    auto body = request(send, url, token);
    if (body.empty()) return {};
    auto root = Json::parse(body);
    if (!root.is(Json::Type::Null)) root.fields();
    return root;
}

const Json& object(const Json& parent, std::string_view key) {
    static const Json empty;
    const auto* value = parent.find(key);
    if (!value || value->is(Json::Type::Null)) return empty;
    value->fields();
    return *value;
}

std::string optionalString(const Json& parent, std::string_view key) {
    const auto* value = parent.find(key);
    return value && !value->is(Json::Type::Null) ? value->string() : std::string{};
}

Uuid uuid(std::string_view text) {
    Uuid result{};
    if (text.size() != 32 && text.size() != 36) throw Error();
    const char* p = text.data();
    for (auto& b : result) {
        const auto offset = p - text.data();
        if (text.size() == 36 && (offset == 8 || offset == 13 || offset == 18 || offset == 23) && *p++ != '-') throw Error();
        const auto parsed = std::from_chars(p, p + 2, b, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != p + 2) throw Error();
        p += 2;
    }
    return result;
}

}  // namespace

HttpReply send(const Request& r) {
    std::vector<std::pair<std::string, std::string>> headers;
    if (!r.authorization.empty()) headers.emplace_back("Authorization", r.authorization);
    if (!r.contentType.empty()) headers.emplace_back("Content-Type", r.contentType);
    return httpAsk(r.method, r.url, headers);
}

Endpoints discover(const Transport& send) try {
    const auto root = get(send, std::string(discovery));
    const auto& data = root.at("discovery");
    const auto& player = data.at("player").at("endpoints");
    const auto& auth = data.at("authentication").at("endpoints");
    return {player.at("getCertificates").at("uri").string(), player.at("getAttributes").at("uri").string(),
            player.at("getBlocklist").at("uri").string(), auth.at("getPublicKeys").at("uri").string()};
} catch (const JsonError&) { throw Error(); }

std::vector<Bytes> certificateKeys(const Transport& send, const Endpoints& urls) try {
    const auto root = get(send, urls.publicKeys);
    std::vector<Bytes> keys;
    // 스킨 서명용 profilePropertyKeys는 채팅 인증서의 신뢰 근거가 아니다.
    const auto* list = root.find("playerCertificateKeys");
    if (!list || list->is(Json::Type::Null)) return keys;
    for (const auto& item : list->items()) {
        const auto& encoded = item.at("publicKey").string();
        if (encoded.empty() || encoded.size() > 16384 || encoded.find('\0') != encoded.npos) throw Error();
        DWORD size = DWORD(encoded.size());
        Bytes key(size);
        if (!CryptStringToBinaryA(encoded.data(), size, CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT,
                                  key.data(), &size, nullptr, nullptr) || !size) throw Error();
        key.resize(size);
        keys.push_back(std::move(key));
    }
    return keys;
} catch (const JsonError&) { throw Error(); }

std::string certificates(std::string_view token, const Transport& send, const Endpoints& urls) {
    return request(send, urls.certificates, token, true);
}

Attributes attributes(std::string_view token, const Transport& send, const Endpoints& urls) try {
    const auto root = get(send, urls.attributes, token);
    const auto& privileges = object(root, "privileges");
    auto enabled = [&](const char* name) { return object(privileges, name).boolean("enabled", false); };
    Attributes a;
    // authlib은 기존 권한과 새 대화 설정이 허용한 항목을 합친다.
    const auto chat = optionalString(object(root, "chatPreferences"), "textCommunication");
    a.chatFriendsOnly = chat == "FRIENDS_ONLY";
    a.chatAllowed = enabled("onlineChat") || chat == "ENABLED" || a.chatFriendsOnly;
    a.serversAllowed = enabled("multiplayerServer");
    a.realmsAllowed = enabled("multiplayerRealms");
    a.telemetryEnabled = enabled("telemetry");
    a.optionalTelemetry = enabled("optionalTelemetry");
    a.profanityFilter = object(root, "profanityFilterPreferences").boolean("profanityFilterOn", false);
    const auto& ban = object(object(object(root, "banStatus"), "bannedScopes"), "MULTIPLAYER");
    if (!ban.is(Json::Type::Null)) {
        auto& details = a.multiplayerBan.emplace();
        if (const auto* id = ban.find("banId")) details.id = uuid(id->string());
        details.expires = optionalString(ban, "expires");
        details.reason = optionalString(ban, "reason");
        details.reasonMessage = optionalString(ban, "reasonMessage");
    }
    return a;
} catch (const JsonError&) { throw Error(); }

Blocklist blocklist(std::string_view token, const Transport& send, const Endpoints& urls) try {
    const auto root = get(send, urls.blocklist, token);
    Blocklist result;
    if (root.is(Json::Type::Null)) return result;
    const auto& list = root.at("blockedProfiles").items();
    auto& ids = result.ids;
    ids.reserve(list.size());
    for (const auto& item : list) {
        const auto id = uuid(item.string());
        if (id != Uuid{}) ids.push_back(id);
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return result;
} catch (const JsonError&) { throw Error(); }

bool Blocklist::contains(const Uuid& id) const {
    return std::binary_search(ids.begin(), ids.end(), id);
}

}  // namespace mc::account
