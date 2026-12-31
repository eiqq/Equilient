#include "server_ping.h"
#include "encode.h"
#include "connection.h"
#include "gen/packet_ids.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windns.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "dnsapi.lib")
#pragma comment(lib, "normaliz.lib")

namespace mc {
namespace {

std::int64_t millis() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

struct Winsock {
    WSADATA data{};
    bool ready = !WSAStartup(MAKEWORD(2, 2), &data);
    ~Winsock() { if (ready) WSACleanup(); }
};

std::string idnAscii(std::string_view host) {  // java.net.IDN.toASCII: 마디마다 따로. 영문뿐인 마디는 대소문자까지 그대로 둔다
    if (host.empty() || host == "." || host.find('\0') != host.npos) return host == "." ? "." : "";
    const auto text = utf16(host);
    std::wstring w(text.begin(), text.end());
    for (wchar_t& c : w) if (c == 0x3002 || c == 0xff0e || c == 0xff61) c = L'.';
    std::string out;
    for (std::size_t start = 0; start < w.size();) {
        const std::size_t end = std::min(w.find(L'.', start), w.size());
        std::wstring label = w.substr(start, end - start);
        if (std::any_of(label.begin(), label.end(), [](wchar_t c) { return c >= 128; })) {
            wchar_t result[256];
            label.assign(result, std::size_t(std::max(0, IdnToAscii(0, label.data(), int(label.size()), result, int(std::size(result))))));
        }
        if (label.empty() || label.size() > 63) return {};
        for (const wchar_t c : label) out += char(c);
        if (end < w.size()) out += '.';
        start = end + 1;
    }
    return out;
}

std::optional<ServerAddress> numericAddress(const ServerAddress& in) {
    addrinfo hints{}, *found = nullptr;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    if (getaddrinfo(in.host.c_str(), nullptr, &hints, &found)) return {};
    char host[NI_MAXHOST];
    std::optional<ServerAddress> out;
    for (auto* a = found; a; a = a->ai_next) {
        if (!getnameinfo(a->ai_addr, int(a->ai_addrlen), host, DWORD(sizeof host), nullptr, 0, NI_NUMERICHOST)) {
            out = ServerAddress{host, in.port, {}, in.host};
            if (a->ai_family == AF_INET) break;
        }
    }
    freeaddrinfo(found);
    return out;
}

std::optional<ServerAddress> redirect(const ServerAddress& address) {
    in6_addr numeric{};
    if (address.port != 25565 || InetPtonA(AF_INET, address.host.c_str(), &numeric) == 1 ||
        InetPtonA(AF_INET6, address.host.c_str(), &numeric) == 1) return {};
    const auto name = "_minecraft._tcp." + address.host;
    PDNS_RECORDA records = nullptr;
    if (DnsQuery_A(name.c_str(), DNS_TYPE_SRV, DNS_QUERY_STANDARD, nullptr, &records, nullptr)) return {};
    std::optional<ServerAddress> result;
    for (auto* r = records; r; r = r->pNext) {
        if (r->wType == DNS_TYPE_SRV && r->Data.SRV.pNameTarget) {
            result = ServerAddress{r->Data.SRV.pNameTarget, r->Data.SRV.wPort, {}, {}};
#if MC >= 260400
            if (result->host.back() != '.') result->host += '.';  // 자바의 DNS 는 끝에 점을 붙여 준다. 그 이름을 서버에 그대로 알린다
#endif
            break;
        }
    }
    DnsFree(records, DnsFreeRecordList);
    return result;
}

Component colored(Component value, std::uint32_t rgb) {
    value.style.color = rgb;
    return value;
}

Component countLabel(int online, int maximum) {
    return colored(Component::translatable("multiplayer.status.player_count", {
        colored(Component::literal(std::to_string(online)), 0xaaaaaa),
        colored(Component::literal(std::to_string(maximum)), 0xaaaaaa)}), 0x555555);
}

void sanitize(Component& c, int depth) {
    if (depth > 16) {
        c = Component::literal("...");
        return;
    }
    if (c.type == Component::Selector) c.type = Component::Nothing;
    if (c.object && c.object->kind == FontDescription::PlayerSprite) {
        const auto name = c.object->profile.string("name");
        c.text = "[" + (name.empty() ? "unknown player" : name) + " head]";
        c.object.reset();
        c.type = Component::Text;
    }
    for (auto& e : c.extra) sanitize(e, depth + 1);
    for (auto& arg : c.with) sanitize(arg, depth + 1);
}

bool validUuid(std::string_view value, bool& zero) {
    if (value.size() > 36) return false;
    zero = true;
    for (int i = 0; i < 5; ++i) {
        auto end = value.find('-');
        if ((end == value.npos) != (i == 4)) return false;
        auto part = value.substr(0, end);
        std::uint64_t n;
        auto r = std::from_chars(part.data(), part.data() + part.size(), n, 16);
        if (r.ec != std::errc{} || r.ptr != part.data() + part.size()) return false;
        if (n) zero = false;
        if (i < 4) value.remove_prefix(end + 1);
    }
    return true;
}

std::vector<Component> playerNames(const Json& players, int online) {
    std::vector<Component> names;
    const auto* sample = players.find("sample");
    if (!sample || !sample->is(Json::Type::Array)) return names;
    for (const auto& profile : sample->items()) {
        auto* id = profile.find("id");
        auto* name = profile.find("name");
        bool anonymous;
        if (!id || !id->is(Json::Type::String) || !name || !name->is(Json::Type::String) || !validUuid(id->string(), anonymous)) return {};
        if (anonymous && name->string() == "Anonymous Player") names.push_back(Component::translatable("multiplayer.status.anonymous_player"));
        else names.push_back(Component::literal(name->string()));
    }
    if (!names.empty() && int(names.size()) < online)
        names.push_back(Component::translatable("multiplayer.status.and_more", {Component::literal(std::to_string(online - int(names.size())))}));
    return names;
}

void parseStatus(ServerData& data, const Json& json) {
    // ServerStatus 코덱은 잘못된 선택 필드만 따로 버린다.
    if (!json.is(Json::Type::Object)) throw ProtocolError("서버 상태가 객체가 아님");
    if (const Json* description = json.find("description")) {
        try {
            data.motd = Component::fromJson(*description);
            sanitize(data.motd, 0);
        } catch (const ProtocolError&) {}
    }
    const auto *v = json.find("version"), *p = json.find("players");
    if (v && v->find("name") && v->at("name").is(Json::Type::String) && v->find("protocol") && v->at("protocol").is(Json::Type::Number)) {
        data.protocol = v->at("protocol").integer();
        data.version = Component::literal(v->at("name").string());
    } else {
        data.protocol = 0;
        data.version = Component::translatable("multiplayer.status.old");
    }
    if (p && p->find("online") && p->at("online").is(Json::Type::Number) && p->find("max") && p->at("max").is(Json::Type::Number)) {
        data.online = p->at("online").integer();
        data.maximum = p->at("max").integer();
        data.status = countLabel(data.online, data.maximum);
        data.playerList = playerNames(*p, data.online);
    } else data.status = colored(Component::translatable("multiplayer.status.unknown"), 0x555555);
    if constexpr (MC >= 260400) if (const Json* c = json.find("contact"); c && c->is(Json::Type::String)) data.contact = c->string();
}

// 구형 서버의 FE 01 FA 요청은 Connection의 VarInt 프레임이 아니다.
bool legacy(const ServerAddress& endpoint, const ServerAddress& raw, ServerData& data) {
    Winsock wsa;
    if (!wsa.ready) return false;
    addrinfo hints{}, *a = nullptr;
    hints.ai_flags = AI_NUMERICHOST | AI_NUMERICSERV;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(endpoint.host.c_str(), std::to_string(endpoint.port).c_str(), &hints, &a)) return false;
    struct Socket {
        SOCKET value;
        ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
    } s{socket(a->ai_family, SOCK_STREAM, IPPROTO_TCP)};
    bool connected = s.value != INVALID_SOCKET && !connect(s.value, a->ai_addr, int(a->ai_addrlen));
    freeaddrinfo(a);
    if (!connected) return false;
    DWORD timeout = 3000;
    if (setsockopt(s.value, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof timeout)) return false;
    Writer bytes;
    auto string = [&](std::string_view v) {
        bytes.u16(int(v.size()));
        for (char c : v) bytes.u16(c);
    };
    bytes.u8(254).u8(1).u8(250);
    string("MC|PingHost");
    bytes.u16(7 + 2 * int(raw.host.size())).u8(127);
    string(raw.host);
    bytes.i32(raw.port);
    if (send(s.value, reinterpret_cast<const char*>(bytes.data.data()), int(bytes.data.size()), 0) != int(bytes.data.size())) return false;
    std::uint8_t head[3];
    if (recv(s.value, reinterpret_cast<char*>(head), 3, MSG_WAITALL) != 3 || head[0] != 255) return false;
    int n = (int(head[1]) * 256 + head[2]) * 2;
    Bytes body(std::size_t(n), 0);
    if (n == 0 || recv(s.value, reinterpret_cast<char*>(body.data()), n, MSG_WAITALL) != n) return false;
    Reader reader(body);
    std::wstring value;
    while (reader.remaining()) value += wchar_t(reader.u16());
    std::string decoded(std::size_t(n * 2), '\0');
    int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), int(value.size()), decoded.data(), int(decoded.size()), nullptr, nullptr);
    decoded.resize(std::size_t(size));
    std::string_view left(decoded);
    std::string parts[5];
    for (int i = 0; i < 5; ++i) {
        auto index = left.find('\0');
        if (index == left.npos) return false;
        parts[i] = left.substr(0, index);
        left.remove_prefix(index + 1);
    }
    if (parts[0] != "§1") return false;
    auto integer = [](std::string_view text, int fallback) {
        int result;
        auto p = std::from_chars(text.data(), text.data() + text.size(), result);
        return p.ec == std::errc{} && p.ptr == text.data() + text.size() ? result : fallback;
    };
    data.state = ServerData::State::Incompatible;
    data.version = Component::literal(parts[2]);
    data.motd = Component::literal(parts[3]);
    data.online = integer(parts[4], -1);
    data.maximum = integer(left, -1);
    data.status = countLabel(data.online, data.maximum);
    return true;
}

#if MC >= 260400
std::string escaped(const std::string& s) {  // URLEncoder
    std::string out;
    for (const char c : s)
        if (std::isalnum(std::uint8_t(c)) || c == '.' || c == '-' || c == '*' || c == '_') out += c;
        else if (c == ' ') out += '+';
        else out += '%', out += "0123456789ABCDEF"[std::uint8_t(c) >> 4], out += "0123456789ABCDEF"[c & 15];
    return out;
}
std::optional<std::string> unescaped(std::string_view s) {  // URLDecoder. 틀린 % 는 주소 전체를 못 쓰게 한다
    std::string out;
    for (std::size_t i = 0; i < s.size(); i++) {
        if (s[i] == '+') out += ' ';
        else if (s[i] != '%') out += s[i];
        else {
            if (i + 2 >= s.size() || !std::isxdigit(std::uint8_t(s[i + 1])) || !std::isxdigit(std::uint8_t(s[i + 2]))) return {};
            out += char(std::stoi(std::string(s.substr(i + 1, 2)), nullptr, 16)), i += 2;
        }
    }
    return out;
}
void put(std::vector<std::pair<std::string, std::string>>& all, std::string key, std::string value) {  // 같은 이름은 나중 것이 남는다 (buildKeepingLast)
    all.erase(std::remove_if(all.begin(), all.end(), [&](const auto& p) { return p.first == key; }), all.end());
    all.emplace_back(std::move(key), std::move(value));
}
#endif

}  // namespace

ServerAddress introduction(const ServerAddress& asked, const ServerAddress& resolved) {
#if MC >= 260400
    ServerAddress out{resolved.name, resolved.port, asked.properties, {}};
    const bool same = asked.host == resolved.name && asked.port == resolved.port;
    if (!same) put(out.properties, "_o", asked.host + ":" + std::to_string(asked.port));
    else out.properties.erase(std::remove_if(out.properties.begin(), out.properties.end(), [](const auto& p) { return p.first == "_o"; }), out.properties.end());
    for (std::size_t i = 0; i < out.properties.size(); i++) {
        const auto& [key, value] = out.properties[i];
        out.host += (i ? "&" : "?") + escaped(key) + (value.empty() ? "" : "=" + escaped(value));
    }
    return out;
#else
    (void)resolved;
    return asked;
#endif
}

std::string asciiHost(std::string_view host) {
    if (host.size() > 2 && host.front() == '[' && host.back() == ']') host = host.substr(1, host.size() - 2);
    return idnAscii(host);
}

std::optional<ServerAddress> parseServerAddress(std::string_view input) {
#if MC >= 260400
    std::vector<std::pair<std::string, std::string>> properties;
    if (const auto query = input.rfind('?'); query != input.npos) {
        std::string_view rest = input.substr(query + 1);
        while (!rest.empty()) {
            const std::string_view one = rest.substr(0, rest.find('&')), key = one.substr(0, one.find('='));
            const auto k = unescaped(key), v = unescaped(key.size() == one.size() ? std::string_view() : one.substr(key.size() + 1));
            if (!k || !v) return {};
            put(properties, *k, *v);
            rest.remove_prefix(std::min(one.size() + 1, rest.size()));
        }
        input = input.substr(0, query);
    }
    if (const auto user = input.find('@'); user != input.npos) put(properties, "_id", std::string(input.substr(0, user))), input.remove_prefix(user + 1);
#endif
    std::string_view host = input, port;
    if (!input.empty() && input.front() == '[') {
        auto end = input.rfind(']');
        if (end == input.npos || input.find(':') >= end) return {};
        host = input.substr(1, end - 1);
        if (end + 1 != input.size()) {
            if (input[end + 1] != ':') return {};
            port = input.substr(end + 2);
        }
    } else if (auto colon = input.find(':'); colon != input.npos && input.find(':', colon + 1) == input.npos) {
        host = input.substr(0, colon);
        port = input.substr(colon + 1);
    }
    ServerAddress result{idnAscii(host)};
    if (result.host.empty()) return {};
    if (!port.empty()) {
        const auto r = std::from_chars(port.data(), port.data() + port.size(), result.port);
        if (r.ec != std::errc{} || r.ptr != port.data() + port.size()) return {};
    }
#if MC >= 260400
    result.properties = std::move(properties);
#endif
    return result;
}

std::optional<ServerAddress> resolveServerAddress(const ServerAddress& address) {
    Winsock wsa;
    if (!wsa.ready || address.host.empty()) return {};
    auto target = numericAddress(address);
    if (auto redirected = redirect(address)) return numericAddress(*redirected);
    return target;
}

const char* ServerData::pingSprite(int row, std::int64_t now) const {
    static const char* const waiting[] = {"minecraft:server_list/pinging_1", "minecraft:server_list/pinging_2", "minecraft:server_list/pinging_3",
                                          "minecraft:server_list/pinging_4", "minecraft:server_list/pinging_5"};
    if (state == State::Pinging) {
        const int step = int((now / 100 + std::int64_t(row) * 2) & 7);
        return waiting[step > 4 ? 8 - step : step];
    }
    if (state == State::Unreachable) return "minecraft:server_list/unreachable";
    if (state == State::Incompatible) return "minecraft:server_list/incompatible";
    if (state == State::Initial || ping >= 1000) return "minecraft:server_list/ping_1";
    if (ping >= 600) return "minecraft:server_list/ping_2";
    if (ping >= 300) return "minecraft:server_list/ping_3";
    if (ping >= 150) return "minecraft:server_list/ping_4";
    return "minecraft:server_list/ping_5";
}

Component ServerData::pingTooltip() const {
    if (state == State::Unreachable) return Component::translatable("multiplayer.status.no_connection");
    if (state == State::Incompatible) return Component::translatable("multiplayer.status.incompatible");
    if (state == State::Successful) return Component::translatable("multiplayer.status.ping", {Component::literal(std::to_string(ping))});
    return Component::translatable("multiplayer.status.pinging");
}

struct ServerPing::Queue {
    struct Job {
        std::weak_ptr<Queue> owner;
        std::uint64_t id;
        std::string ip;
    };
    struct Result {
        std::uint64_t id;
        std::string ip;
        ServerData data;
        bool hasIcon = false;
        bool pong = false;
    };

    // 화면을 닫아도 느린 DNS나 connect를 기다리지 않는다. 작업에는 주소와 번호만 넘긴다.
    struct Pool {
        std::mutex lock;
        std::condition_variable ready;
        std::deque<Job> jobs;
        bool stop = false;
        std::thread workers[5];

        Pool() {
            for (auto& worker : workers) worker = std::thread([this] {
                for (;;) {
                    std::unique_lock<std::mutex> guard(lock);
                    ready.wait(guard, [&] { return stop || !jobs.empty(); });
                    if (stop) return;
                    auto job = std::move(jobs.front());
                    jobs.pop_front();
                    guard.unlock();
                    if (auto q = job.owner.lock(); q && q->active) q->ping(job);
                }
            });
        }
        ~Pool() {
            {
                std::lock_guard<std::mutex> guard(lock);
                stop = true;
            }
            ready.notify_all();
            for (auto& worker : workers) worker.join();
        }
    };

    std::mutex lock;
    std::vector<Result> results;
    std::atomic<bool> active{true};

    void publish(Result result) {
        std::lock_guard<std::mutex> guard(lock);
        if (active) results.push_back(std::move(result));
    }

    bool receive(Connection& net, Packet& packet) const {
        const auto until = millis() + 30000;
        while (active && millis() < until) if (net.receive(packet, 100)) return true;
        return false;
    }

    void ping(const Job& job) {
        auto raw = parseServerAddress(job.ip);
        auto endpoint = raw ? resolveServerAddress(*raw) : std::nullopt;
        if (!active) return;
        bool connected = false, haveStatus = false;
        if (endpoint && raw) {
            try {
                Connection net(endpoint->host, endpoint->port);
                if (!active) return;
                connected = true;
                Result r{job.id, job.ip, ServerData{}};
                r.data.state = ServerData::State::Pinging;
                r.data.motd = Component::translatable("multiplayer.status.pinging");
                publish(std::move(r));
                const ServerAddress me = introduction(*raw, *endpoint);
                net.send(packets::handshake_out::INTENTION, Writer().varint(packets::kProtocolVersion).utf(me.host).u16(me.port).varint(1));
                net.send(0);
                Packet packet;
                if (!receive(net, packet) || packet.id != 0) throw ProtocolError("서버 상태 패킷 없음");
                Reader body(packet.body);
                auto text = body.utf();
                if (body.remaining() || utf16(text).size() > 32767) throw ProtocolError("서버 상태 크기 오류");
                const Json status = Json::parse(text, true);
                Result info{job.id, job.ip, ServerData{}};
                info.data.state = ServerData::State::Pinging;
                parseStatus(info.data, status);
                if (const auto* f = status.find("favicon"); f && f->is(Json::Type::String)) {
                    constexpr std::string_view prefix = "data:image/png;base64,";
                    if (f->string().compare(0, prefix.size(), prefix) == 0) {
                        auto encoded = f->string().substr(prefix.size());
                        encoded.erase(std::remove(encoded.begin(), encoded.end(), '\n'), encoded.end());
                        if (auto bytes = unbase64(encoded)) {
                            info.hasIcon = true;
                            info.data.icon = std::move(*bytes);
                            if (!info.data.decodeIcon()) info.data.icon.clear();
                        }
                    }
                }
                publish(std::move(info));
                haveStatus = true;
                if (!active) return;
                const auto start = millis();
                net.send(1, Writer().i64(start));
                if (receive(net, packet) && packet.id == 1 && packet.body.size() == 8) {
                    Result done{job.id, job.ip, ServerData{}};
                    done.pong = true;
                    done.data.ping = millis() - start;
                    publish(std::move(done));
                }
                return;
            } catch (const std::exception&) {
                if (haveStatus || !active) return;
            }
        }
        Result failed{job.id, job.ip, ServerData{}};
        // 바닐라는 연결 자체가 실패한 때만 UNREACHABLE로 바꾼다.
        failed.data.state = endpoint && !connected ? ServerData::State::Unreachable : ServerData::State::Pinging;
        failed.data.motd = colored(Component::translatable("multiplayer.status.cannot_connect"), 0xff0000);
        publish(std::move(failed));
        if (active && connected && endpoint && raw) {
            Result old{job.id, job.ip, ServerData{}};
            if (legacy(*endpoint, *raw, old.data)) publish(std::move(old));
        }
    }
};

ServerPing::~ServerPing() { cancel(); }

void ServerPing::start(ServerData& server) {
    static Queue::Pool pool;
    static std::atomic<std::uint64_t> serial{0};
    if (!queue) queue = std::make_shared<Queue>();
    server.request = ++serial;
    server.state = ServerData::State::Pinging;
    server.motd = {};
    server.status = {};
    server.playerList.clear();
    {
        std::lock_guard<std::mutex> guard(pool.lock);
        pool.jobs.push_back({queue, server.request, server.ip});
    }
    pool.ready.notify_one();
}

bool ServerPing::poll(ServerList& servers, const std::function<void(int, bool)>& changed, bool persist) {
    if (!queue) return false;
    std::vector<Queue::Result> pending;
    {
        std::lock_guard<std::mutex> guard(queue->lock);
        pending.swap(queue->results);
    }
    bool dirty = false, save = false;
    for (auto& r : pending) {
        for (auto& server : servers.visible) {
            if (r.id != server.request || r.ip != server.ip || server.state == ServerData::State::Initial) continue;
            dirty = true;
            bool iconChanged = false;
            if (r.pong) {
                server.state = server.protocol == packets::kProtocolVersion ? ServerData::State::Successful : ServerData::State::Incompatible;
                server.ping = r.data.ping;
            } else {
                if (r.hasIcon && server.icon != r.data.icon) {
                    server.icon = std::move(r.data.icon);
                    iconChanged = save = true;
                }
                server.state = r.data.state;
                server.protocol = r.data.protocol;
                server.version = std::move(r.data.version);
                server.motd = std::move(r.data.motd);
                server.status = std::move(r.data.status);
                server.contact = std::move(r.data.contact);
                server.playerList = std::move(r.data.playerList);
                server.online = r.data.online;
                server.maximum = r.data.maximum;
            }
            if (changed) changed(int(&server - servers.visible.data()), iconChanged);
            break;
        }
    }
    if (save && persist) servers.save();
    return dirty;
}

void ServerPing::cancel() {
    if (queue) queue->active = false;
    queue.reset();
}

LanDiscovery::~LanDiscovery() { stop(); }

bool LanDiscovery::start() {
    stop();
    servers.clear();
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return false;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        return false;
    }
    socketHandle = s;
    const BOOL reuse = TRUE;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(4445);
    ip_mreq membership{};
    InetPtonA(AF_INET, "224.0.2.60", &membership.imr_multiaddr);
    u_long nonBlocking = 1;
    if (setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof reuse) ||
        bind(s, reinterpret_cast<const sockaddr*>(&address), sizeof address) ||
        setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&membership), sizeof membership) ||
        ioctlsocket(s, FIONBIO, &nonBlocking)) {
        stop();
        return false;
    }
    return true;
}

bool LanDiscovery::poll() {
    if (socketHandle == INVALID_SOCKET) return false;
    bool changed = false;
    // 한 틱에서 너무 오래 머물지 않도록 수신량을 제한한다.
    for (int i = 0; i < 64; ++i) {
        sockaddr_in source{};
        int len = sizeof source;
        char data[1024], host[INET_ADDRSTRLEN];
        int n = recvfrom(socketHandle, data, int(sizeof data), 0, reinterpret_cast<sockaddr*>(&source), &len);
        if (n < 0 && WSAGetLastError() == WSAEMSGSIZE) n = int(sizeof data);
        if (n < 0) break;
        if (InetNtopA(AF_INET, &source.sin_addr, host, sizeof host) && announce(host, std::string_view(data, std::size_t(n)))) changed = true;
    }
    return changed;
}

bool LanDiscovery::announce(std::string_view sender, std::string_view data) {
    auto end = data.find("[/MOTD]");
    if (end == data.npos || data.find("[/MOTD]", end + 7) != data.npos) return false;
    auto start = data.find("[AD]", end + 7);
    if (start == data.npos) return false;
    auto stopAt = data.find("[/AD]", start + 4);
    if (stopAt == data.npos) return false;
    std::string ip(sender);
    ip += ':';
    ip += data.substr(start + 4, stopAt - start - 4);
    for (const auto& s : servers) if (s.ip == ip) return false;
    auto motd = data.find("[MOTD]");
    std::string name = motd < end ? std::string(data.substr(motd + 6, end - motd - 6)) : "missing no";
    servers.emplace_back(std::move(name), std::move(ip), true);
    return true;
}

void LanDiscovery::stop() {
    if (socketHandle != INVALID_SOCKET) {
        closesocket(socketHandle);
        WSACleanup();
        socketHandle = INVALID_SOCKET;
    }
}

}  // namespace mc
