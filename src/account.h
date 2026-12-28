#pragma once
#include "http.h"

#include <functional>
#include <optional>

namespace mc::account {

// 본문은 POST도 0바이트다. 전달받은 인증 헤더를 기록하거나 다른 호스트로 보내지 않는다.
struct Request {
    std::string method, url, authorization, contentType;
};
using Transport = std::function<HttpReply(const Request&)>;
HttpReply send(const Request&);  // 진짜로 보내는 것

struct Error : std::runtime_error {
    explicit Error(int code = 0) : std::runtime_error("계정 서비스 요청 실패"), status(code) {}
    int status;  // HTTP 오류 외에는 0
};

struct Endpoints {
    std::string certificates = "https://api.minecraftservices.com/player/certificates";
    std::string attributes = "https://api.minecraftservices.com/player/attributes";
    std::string blocklist = "https://api.minecraftservices.com/privacy/blocklist";
    std::string publicKeys = "https://api.minecraftservices.com/publickeys";
};

struct Ban {
    Uuid id{};
    std::string expires, reason, reasonMessage;
};

struct Attributes {
    bool chatAllowed = false, chatFriendsOnly = false, serversAllowed = false, realmsAllowed = false;
    bool profanityFilter = false, telemetryEnabled = false, optionalTelemetry = false;
    std::optional<Ban> multiplayerBan;
    bool allowsMultiplayer() const { return serversAllowed && !multiplayerBan; }
};

class Blocklist {
public:
    bool contains(const Uuid& id) const;
    std::size_t size() const { return ids.size(); }

private:
    std::vector<Uuid> ids;
    friend Blocklist blocklist(std::string_view, const Transport&, const Endpoints&);
};

// 접속 전에 작업 스레드에서 호출한다. 인증서 응답은 개인 키를 담으므로 그대로 키 판독기에 넘긴다.
Endpoints discover(const Transport&);
std::vector<Bytes> certificateKeys(const Transport&, const Endpoints& = {});
std::string certificates(std::string_view token, const Transport&, const Endpoints& = {});
Attributes attributes(std::string_view token, const Transport&, const Endpoints& = {});
Blocklist blocklist(std::string_view token, const Transport&, const Endpoints& = {});

}  // namespace mc::account
