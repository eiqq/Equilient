#include "session.h"

#include "gen/packet_ids.h"
#include "http.h"
#include "json.h"
#include "item_codec.h"
#include "pack.h"

#include <algorithm>
#include <cmath>

namespace mc {
namespace {

namespace login_in = packets::login_in;
namespace login_out = packets::login_out;
namespace config_in = packets::configuration_in;
namespace config_out = packets::configuration_out;
namespace play_in = packets::play_in;
namespace play_out = packets::play_out;

constexpr int kIntentLogin = 2, kIntentTransfer = 3;  // ClientIntent
constexpr int kLevelChunksLoadStart = 13;         // ClientboundGameEventPacket
enum Relative { RelX = 1, RelY = 2, RelZ = 4, RelYRot = 8, RelXRot = 16 };

// 끊김 사유의 글자만 추린 것. 제대로 읽는 것은 Disconnected::reason
std::string printable(Reader r) {
    std::string out;
    while (r.remaining()) {
        const char c = char(r.u8());
        if (std::uint8_t(c) >= 0x80 || (c >= 0x20 && c < 0x7f)) out += c;
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    return out;
}

}  // namespace

std::string_view Session::packetName(State state, int id) {
    auto pick = [id](const auto& names) { return id >= 0 && id < int(std::size(names)) ? names[id] : std::string_view(); };
    switch (state) {
        case State::Login: return pick(login_in::kNames);
        case State::Configuration: return pick(config_in::kNames);
        default: return pick(play_in::kNames);
    }
}

Session::Session(Connection& connection, const std::string& host, std::uint16_t port, Account who, bool transferred, Cookies carried)
    : cookies(std::move(carried)), net(connection), account(std::move(who)) {
    net.send(packets::handshake_out::INTENTION, Writer().varint(packets::kProtocolVersion).utf(host).u16(port).varint(transferred ? kIntentTransfer : kIntentLogin));
    net.send(login_out::HELLO, Writer().utf(account.name).uuid(account.id.value_or(offlineUuid(account.name))));
}

void Session::run(std::chrono::seconds howLong) {
    const auto end = Clock::now() + howLong;
    auto next = Clock::now();
    while (Clock::now() < end) {
        next += std::chrono::milliseconds(50);
        for (;;) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(next - Clock::now()).count();
            if (left <= 0) break;
            poll(int(left));
        }
        tick();
    }
}

bool Session::poll(int timeoutMs) {
    if (joining.valid()) {
        if (joining.wait_for(std::chrono::milliseconds(timeoutMs)) != std::future_status::ready) return false;
        if (const std::string error = joining.get(); !error.empty() && !lan) throw Disconnected(error, Disconnected::Auth);
        loginStatus = "connect.encrypting";
        net.send(login_out::KEY, keyPacket);
#if MC < 260400
        net.encrypt(secret);
#endif
    }
    Packet packet;
    if (!net.receive(packet, timeoutMs)) return false;
    net.incoming += !bundling;
    if (state == State::Play && packet.id == play_in::BUNDLE_DELIMITER) {
        bundling = !bundling;
        std::vector<Packet> all;
        if (!bundling) all.swap(bundle);
        for (const Packet& p : all) handle(p);
    } else if (bundling) {
        if (bundle.size() >= 4096) throw ProtocolError("묶음 패킷이 너무 큼");
        bundle.push_back(std::move(packet));
    } else {
        handle(packet);
    }
    return true;
}

void Session::handle(const Packet& packet) {
    handling = packet.id, arrived = packet.at;
    received[{state, packet.id}]++;
    if (onPacket) onPacket(state, packet);
    Reader r(packet.body);
    if ((state == State::Configuration && packet.id == config_in::CUSTOM_REPORT_DETAILS) ||
        (state == State::Play && packet.id == play_in::CUSTOM_REPORT_DETAILS)) {
        const int count = r.varint();
        if (count < 0 || count > 32) throw ProtocolError("서버 보고서 항목 수가 잘못됨");
        std::map<std::string, std::string> details;
        for (int i = 0; i < count; ++i) {
            const auto key = r.utf(128);
            details[key] = r.utf(4096);
        }
        reportDetails = std::move(details);
    } else switch (state) {
        case State::Login: handleLogin(packet.id, r); break;
        case State::Configuration: handleConfiguration(packet.id, r); break;
        case State::Play: handlePlay(packet.id, r); break;
    }
    handling = -1;
}

// ClientHandshakePacketListenerImpl.handleHello (26.4 부터 handleKey): 비밀 열쇠를 만들어 모장에 "이 서버에 들어간다"고 알리고, 그 열쇠를 서버에 건넨다
void Session::authorize(Reader& r) {
#if MC >= 260400
    const std::int64_t salt = r.i64();
#endif
    const std::string serverId = r.utf(20);
    auto bytes = [&] {
        const int n = r.varint();
        const std::uint8_t* p = r.take(std::size_t(n));
        return Bytes(p, p + n);
    };
    const Bytes publicKey = bytes();
#if MC >= 260400
    const bool authenticate = r.boolean();
    keys = exchangeKeys(randomBytes(32), publicKey, serverId, account.name, packets::kProtocolVersion, salt, authenticate);
    keyPacket = Writer().varint(int(keys.publicKey.size())).raw(keys.publicKey.data(), keys.publicKey.size()).raw(keys.signature.data(), keys.signature.size());
    const std::string digest = keys.digest;
#else
    const Bytes challenge = bytes();
    const bool authenticate = r.boolean();
    secret = randomBytes(16);
    const Bytes sealedSecret = rsaEncrypt(publicKey, secret), sealedChallenge = rsaEncrypt(publicKey, challenge);
    keyPacket = Writer().varint(int(sealedSecret.size())).raw(sealedSecret.data(), sealedSecret.size()).varint(int(sealedChallenge.size())).raw(sealedChallenge.data(), sealedChallenge.size());
    const std::string digest = loginDigest(serverId, secret, publicKey);
#endif
    joining = background([token = account.token, id = account.id, authenticate, digest]() -> std::string {
        if (!authenticate) return {};
        if (token.empty() || !id || *id == Uuid{}) return "invalidSession";
        std::string plain;
        for (const std::uint8_t b : *id) plain += "0123456789abcdef"[b >> 4], plain += "0123456789abcdef"[b & 15];
        try {
            const HttpReply reply = httpPost("https://sessionserver.mojang.com/session/minecraft/join", "{\"accessToken\":\"" + token + "\",\"selectedProfile\":\"" + plain + "\",\"serverId\":\"" + digest + "\"}");
            if (reply.status >= 200 && reply.status < 300) return {};
            if (reply.status == 401 || reply.status == 403) {
                try {
                    const auto result = Json::parse(reply.body);
                    const auto cause = result.string("cause", result.string("error", ""));
                    if (cause == "InsufficientPrivilegesException" || cause == "INSUFFICIENT_PRIVILEGES") return "insufficientPrivileges";
                    if (cause == "UserBannedException" || cause == "ForcedUsernameChangeException" ||
                        cause == "USER_BANNED" || cause == "FORCED_USERNAME_CHANGE") return "userBanned";
                } catch (const JsonError&) {}
                return "invalidSession";
            }
            return "serversUnavailable";
        } catch (const std::exception&) {
            return "serversUnavailable";
        }
    });
}

#if MC >= 260400
// applyConnectionOptions: 서버는 이 말 뒤로 새 설정으로 보낸다. 받는 쪽을 먼저 켜고, 답을 옛 설정으로 보낸 다음, 보내는 쪽을 켠다
void Session::applyOptions(int options, int answer) {
    const bool encryption = options & 1, compressed = options & 2;
    if (encryption && keys.inbound.empty()) throw ProtocolError("Key not initialized");
    if (encryption) net.unseal(keys.inbound, keys.inboundVector);
    if (compressed) net.unpack(compression);
    net.send(answer);
    if (encryption) net.seal(keys.outbound, keys.outboundVector), keys = {};
    if (compressed) net.pack(compression);
}
#endif

void Session::handleLogin(int id, Reader r) {
    switch (id) {
        case login_in::LOGIN_DISCONNECT: throw Disconnected(r.utf(262144), Disconnected::LoginJson);
#if MC >= 260400
        case login_in::KEY: loginStatus = "connect.authorizing"; return authorize(r);
        case login_in::SETUP_COMPRESSION: compression = r.varint(); return;
        case login_in::APPLY_OPTIONS: return applyOptions(r.u8(), login_out::OPTIONS_APPLIED);
#else
        case login_in::HELLO: loginStatus = "connect.authorizing"; return authorize(r);
        case login_in::LOGIN_COMPRESSION: return net.setCompression(r.varint());
#endif
        case login_in::CUSTOM_QUERY:
            loginStatus = "connect.negotiating";
            return net.send(login_out::CUSTOM_QUERY_ANSWER, Writer().varint(r.varint()).boolean(false));
        case login_in::COOKIE_REQUEST: return cookie(login_out::COOKIE_RESPONSE, r);
        case login_in::LOGIN_FINISHED:
#if MC >= 260400
            r.take(r.remaining() - 1);  // 프로필과 접속 번호. 맨 끝이 켤 것
            applyOptions(r.u8(), login_out::LOGIN_ACKNOWLEDGED);
            net.startReading(reading());
#else
            net.startReading(reading());
            net.send(login_out::LOGIN_ACKNOWLEDGED);
#endif
            state = State::Configuration;
            net.send(config_out::CUSTOM_PAYLOAD, brandPayload(clientBrand));
#if MC >= 260400
            net.send(config_out::CUSTOM_PAYLOAD, Writer().utf("minecraft:mod_list").varint(0));
#endif
            net.send(config_out::CLIENT_INFORMATION, information ? information() : Writer()
                .utf("en_us").u8(12)          // 언어, 시야 거리
                .varint(0).boolean(true)      // 채팅 전부 보기, 채팅 색
                .u8(0x7f).varint(1)           // 스킨 겉옷 전부, 오른손
                .boolean(false).boolean(true) // 글 거르기, 접속자 목록에 보이기
                .varint(0));                  // 입자 전부
            return;
    }
}

// 받는 스레드에서 패킷마다. 살아 있느냐는 물음에는 여기서 바로 답한다 (바닐라의 handleKeepAlive 도 주 스레드를 기다리지 않는다):
// 서버는 30초쯤 답이 없으면 끊는데, 무거운 서버 팩을 읽는 동안 주 스레드는 그보다 오래 멈추기도 한다
std::function<void(Packet&)> Session::reading() {
    return [&net = net, prepare = prepare, now = State::Configuration](Packet& p) mutable {
        const bool playing = now == State::Play;
        if (p.id == (playing ? int(play_in::KEEP_ALIVE) : int(config_in::KEEP_ALIVE))) net.send(playing ? int(play_out::KEEP_ALIVE) : int(config_out::KEEP_ALIVE), Writer().raw(p.body.data(), p.body.size()));
        if (p.id == (playing ? int(play_in::START_CONFIGURATION) : int(config_in::FINISH_CONFIGURATION))) now = playing ? State::Configuration : State::Play;  // 이다음에 오는 것부터 다른 단계의 번호다
        if (prepare) prepare(p);
    };
}

void Session::handleConfiguration(int id, Reader r) {
    switch (id) {
        case config_in::DISCONNECT: throw Disconnected("서버가 내보냄: " + printable(r), readTag(r));
        case config_in::KEEP_ALIVE: return;  // 받는 스레드가 이미 답했다 (reading)
        case config_in::PING: return net.send(config_out::PONG, Writer().i32(r.i32()));
        case config_in::COOKIE_REQUEST: return cookie(config_out::COOKIE_RESPONSE, r);
        case config_in::STORE_COOKIE: return storeCookie(r);
        case config_in::TRANSFER: return moveTo(r);
        case config_in::POST_EFFECTS: throw ProtocolError("Cannot set player post effects before the player is created.");
        case config_in::CODE_OF_CONDUCT:
            if (std::exchange(seenConduct, true)) throw ProtocolError("Server sent duplicate Code of Conduct");
            return onConduct ? onConduct(r.utf(262144)) : acceptConduct();
        case config_in::RESOURCE_PACK_PUSH: return pushPack(r);
        case config_in::SELECT_KNOWN_PACKS: {
            if (selectPacks) return net.send(config_out::SELECT_KNOWN_PACKS, selectPacks());
            // 바닐라 데이터는 이 PC 의 정품 설치본에 있으니 "안다"고 답한다. 그러면 서버가 그 내용을 보내지 않는다.
            Writer known;
            int count = 0;
            for (int n = r.varint(); n > 0; n--) {
                const std::string ns = r.utf(), pack = r.utf(), version = r.utf();
                if (ns == "minecraft" && pack == "core" && version == packets::kVersionName) {
                    known.utf(ns).utf(pack).utf(version);
                    count++;
                }
            }
            return net.send(config_out::SELECT_KNOWN_PACKS, Writer().varint(count).raw(known.data.data(), known.data.size()));
        }
        case config_in::FINISH_CONFIGURATION:
            net.send(config_out::FINISH_CONFIGURATION);
            state = State::Play;
            return;
    }
}

void Session::acceptConduct() { net.send(config_out::ACCEPT_CODE_OF_CONDUCT); }

void Session::cookie(int packet, Reader& r) {
    const std::string key = fullId(r.utf());
    Writer w;
    w.utf(key);
    const auto it = cookies.find(key);
    w.boolean(it != cookies.end());
    if (it != cookies.end()) w.varint(int(it->second.size())).raw(it->second.data(), it->second.size());
    net.send(packet, w);
}

void Session::storeCookie(Reader& r) {
    const std::string key = fullId(r.utf());
    const int n = r.varint();
    if (n < 0 || n > 5120) throw ProtocolError("쿠키가 너무 큼");
    const std::uint8_t* p = r.take(std::size_t(n));
    cookies[key] = Bytes(p, p + n);
}

void Session::moveTo(Reader& r) {
    ServerTarget to;
    to.host = r.utf(), to.port = std::uint16_t(r.varint());
#if MC >= 260400
    for (int n = r.varint(); n > 0; n--) { std::string key = r.utf(); to.properties.emplace_back(std::move(key), r.utf()); }
#endif
    transfer = std::move(to);
}

void Session::enterConfiguration() {
    net.send(play_out::CONFIGURATION_ACKNOWLEDGED);
    state = State::Configuration;
    inWorld = playerLoaded = chunksStarting = seenConduct = false;
    chunks.clear();
}

void Session::handlePlay(int id, Reader r) {
    switch (id) {
        case play_in::DISCONNECT: throw Disconnected("서버가 내보냄: " + printable(r), readTag(r));
        case play_in::KEEP_ALIVE: return;
        case play_in::PING: return net.send(play_out::PONG, Writer().i32(r.i32()));
        case play_in::COOKIE_REQUEST: return cookie(play_out::COOKIE_RESPONSE, r);
        case play_in::STORE_COOKIE: return storeCookie(r);
        case play_in::TRANSFER: return moveTo(r);
        case play_in::RESOURCE_PACK_PUSH: return pushPack(r);
        case play_in::START_CONFIGURATION: return enterConfiguration();
        case play_in::LOGIN:
        case play_in::RESPAWN:
            inWorld = true;
            loadDeadline = Clock::now() + std::chrono::seconds(30);
            playerLoaded = chunksStarting = false;
            chunks.clear();
            return;
        case play_in::GAME_EVENT:
            if (r.u8() == kLevelChunksLoadStart) chunksStarting = true;
            return;
        case play_in::LEVEL_CHUNK_WITH_LIGHT: {
            const int cx = r.i32(), cz = r.i32();
            chunks.emplace(cx, cz);
            return;
        }
        case play_in::FORGET_LEVEL_CHUNK: {
            const std::int64_t packed = r.i64();  // 아래 32비트가 x
            chunks.erase({int(std::int32_t(packed)), int(std::int32_t(packed >> 32))});
            return;
        }
        case play_in::CHUNK_BATCH_START: batchStart = arrived; return;  // 바닐라처럼 받는 스레드에서 걸린 시간을 센다
        case play_in::CHUNK_BATCH_FINISHED:
            if (const int size = r.varint(); size > 0) {
                const double took = double(std::chrono::duration_cast<std::chrono::nanoseconds>(arrived - batchStart).count()) / size;
                const double clamped = std::clamp(took, nanosPerChunk / 3.0, nanosPerChunk * 3.0);
                nanosPerChunk = (nanosPerChunk * oldSamplesWeight + clamped) / (oldSamplesWeight + 1);
                oldSamplesWeight = std::min(49, oldSamplesWeight + 1);
            }
            return net.send(play_out::CHUNK_BATCH_RECEIVED, Writer().f32(float(7000000.0 / nanosPerChunk)));
        case play_in::PLAYER_ROTATION: {
            if (readPose) readPose();
            else {
                const float yaw = r.f32();
                yRot = (r.boolean() ? yRot : 0.0f) + yaw;
                const float pitch = r.f32();
                xRot = std::clamp((r.boolean() ? xRot : 0.0f) + pitch, -90.0f, 90.0f);
            }
            return net.send(play_out::MOVE_PLAYER_ROT, Writer().f32(yRot).f32(xRot).u8(0));
        }
        case play_in::PLAYER_POSITION: {
            const int teleport = r.varint();
            const double px = r.f64(), py = r.f64(), pz = r.f64();
            r.take(24);  // 속도는 물리와 함께 M3
            const float yaw = r.f32(), pitch = r.f32();
            const int relative = r.i32();
            if (readPose) readPose();
            else if (!riding) {
                x = (relative & RelX ? x : 0.0) + px;
                y = (relative & RelY ? y : 0.0) + py;
                z = (relative & RelZ ? z : 0.0) + pz;
                yRot = (relative & RelYRot ? yRot : 0.0f) + yaw;
                xRot = std::clamp((relative & RelXRot ? xRot : 0.0f) + pitch, -90.0f, 90.0f);
            }
            net.send(play_out::ACCEPT_TELEPORTATION, Writer().varint(teleport).f64(x).f64(y).f64(z).f32(yRot).f32(xRot));
            if (afterTeleport) afterTeleport();
            return;
        }
    }
}

void Session::pushPack(Reader r) {
    PackPush p;
    p.id = r.uuid(), p.url = r.utf(), p.hash = r.utf(40), p.required = r.boolean();
    if (!validHttpUrl(p.url)) return replyPack(p.id, InvalidUrl);
    if (onPack) onPack(p);
    else replyPack(p.id, Declined);
}

void Session::replyPack(const Uuid& id, PackReply reply) {
    net.send(state == State::Play ? play_out::RESOURCE_PACK : config_out::RESOURCE_PACK, Writer().uuid(id).varint(reply));
}

void Session::tickConnection() {
    if (state != State::Play || !inWorld || playerLoaded || !chunksStarting) return;
    if (Clock::now() > loadDeadline || (ready ? ready() : chunks.count({int(std::floor(x)) >> 4, int(std::floor(z)) >> 4}) != 0)) {
        net.send(play_out::PLAYER_LOADED);
        playerLoaded = true;
    }
}

void Session::tick(bool standStill) {
    if (state != State::Play || !inWorld) return;
    if (standStill) tickConnection();
    if (onTick) onTick();
    if (playerLoaded && standStill) sendPosition();
    net.send(play_out::CLIENT_TICK_END);
}

void Session::sendPosition() {
    // 물리가 없는 동안(M3 전)은 서버가 놓은 자리에 서 있는다
    constexpr int kOnGround = 1;
    const double dx = x - xLast, dy = y - yLast, dz = z - zLast;
    positionReminder++;
    const bool move = dx * dx + dy * dy + dz * dz > 2.0E-4 * 2.0E-4 || positionReminder >= 20;
    const bool rot = yRot != yRotLast || xRot != xRotLast;
    if (move && rot) net.send(play_out::MOVE_PLAYER_POS_ROT, Writer().f64(x).f64(y).f64(z).f32(yRot).f32(xRot).u8(kOnGround));
    else if (move) net.send(play_out::MOVE_PLAYER_POS, Writer().f64(x).f64(y).f64(z).u8(kOnGround));
    else if (rot) net.send(play_out::MOVE_PLAYER_ROT, Writer().f32(yRot).f32(xRot).u8(kOnGround));
    if (move) {
        xLast = x, yLast = y, zLast = z;
        positionReminder = 0;
    }
    if (rot) yRotLast = yRot, xRotLast = xRot;
}

}  // namespace mc
