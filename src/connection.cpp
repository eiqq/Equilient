#include "connection.h"

#include "image.h"

#include <algorithm>
#include <chrono>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")


namespace mc {
namespace {

constexpr int kMaxUncompressed = 8388608;

// ponytail: 압축률 0 인 zlib 블록. 보내는 패킷은 거의 다 임계값(256)보다 작다. 큰 것을 자주 보내게 되면 진짜 deflate 로 바꾼다.
void zlibStored(Writer& out, const Bytes& in) {
    out.u8(0x78).u8(0x01);
    std::size_t at = 0;
    do {
        const std::size_t n = std::min<std::size_t>(in.size() - at, 65535);
        const int len = int(n);
        out.u8(at + n == in.size()).u8(len & 255).u8(len >> 8).u8(~len & 255).u8(~len >> 8 & 255).raw(in.data() + at, n);
        at += n;
    } while (at < in.size());
    std::uint32_t a = 1, b = 0;  // adler32
    for (std::uint8_t c : in) {
        a = (a + c) % 65521;
        b = (b + a) % 65521;
    }
    out.i32(std::int32_t(b << 16 | a));
}

}  // namespace

Uuid offlineUuid(std::string_view name) {
    std::string text = "OfflinePlayer:" + std::string(name);
    Uuid u;
    if (BCryptHash(BCRYPT_MD5_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(text.data()), ULONG(text.size()), u.data(), ULONG(u.size())))
        throw std::runtime_error("MD5 failed");
    u[6] = std::uint8_t((u[6] & 0x0f) | 0x30);
    u[8] = std::uint8_t((u[8] & 0x3f) | 0x80);
    return u;
}

// 자바가 적는 문구 그대로 (dev/tools/oracle/ConnectFailure.java 로 확인). 바닐라의 "접속 실패" 화면에 나온다
static std::string connectError(int code) {
    const char* what = code == WSAECONNREFUSED ? "Connection refused" : code == WSAETIMEDOUT ? "Connection timed out" : code == WSAENETUNREACH || code == WSAEADDRNOTAVAIL ? "Network is unreachable"
                     : code == WSAEHOSTUNREACH ? "No route to host" : code == WSAECONNRESET ? "Connection reset" : "Connection failed";
    return std::string(what) + ": getsockopt";
}

Connection::Connection(const std::string& host, std::uint16_t port, const std::atomic<bool>* cancelled) : sock(INVALID_SOCKET) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) throw std::runtime_error("Could not start networking");
    addrinfo hints{}, *list = nullptr;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list)) {
        WSACleanup();
        throw std::runtime_error("unknownHost");
    }
    auto stopped = [&] { return cancelled && cancelled->load(); };
    int failure = 0;  // 마지막에 안 된 까닭 (WSAE...)
    auto dial = [&](addrinfo* a) {
        u_long nonblocking = 1;
        if (ioctlsocket(sock, FIONBIO, &nonblocking)) return false;
        if (connect(sock, a->ai_addr, int(a->ai_addrlen))) {
            if ((failure = WSAGetLastError()) != WSAEWOULDBLOCK) return false;
            // 소켓은 작업 스레드만 닫는다. 취소와 다른 소켓의 핸들 재사용이 겹치지 않는다.
            for (;;) {
                if (stopped()) return false;
                WSAPOLLFD fd{SOCKET(sock), POLLWRNORM, 0};
                const int ready = WSAPoll(&fd, 1, 50);
                if (!ready) continue;
                int error = 0, len = sizeof(error);
                if (ready < 0 || !(fd.revents & POLLWRNORM) ||
                    getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &len) || error) return failure = error, false;
                break;
            }
        }
        nonblocking = 0;
        return !stopped() && !ioctlsocket(sock, FIONBIO, &nonblocking);
    };
    for (addrinfo* a = list; a && !stopped() && sock == INVALID_SOCKET; a = a->ai_next) {
        sock = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (sock != INVALID_SOCKET && !dial(a)) {
            closesocket(sock);
            sock = INVALID_SOCKET;
        }
    }
    freeaddrinfo(list);
    if (sock == INVALID_SOCKET) {
        WSACleanup();
        throw std::runtime_error(connectError(failure));
    }
    heard = std::chrono::steady_clock::now(), opened++;
    const BOOL on = TRUE;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
}

Connection::~Connection() {
    if (sock == INVALID_SOCKET) return;
    if (reader.joinable()) {
        {
            std::lock_guard guard(lock);
            closing = true;
        }
        room.notify_one();
        shutdown(sock, SD_BOTH);  // 서버에 알린다
        reader.join();
    }
    closesocket(sock);
    WSACleanup();
}

void Connection::send(int id, const Writer& body) {
    if (sock == INVALID_SOCKET) return;
    const std::lock_guard guard(sending);  // 암호는 보낸 차례대로 이어진다
    outgoing++;
    Writer packet;
    packet.varint(id).raw(body.data.data(), body.data.size());
    Writer content;
    if (packing < 0) {
        content = std::move(packet);
    } else if (int(packet.data.size()) < packing) {
        content.varint(0).raw(packet.data.data(), packet.data.size());
    } else {
        content.varint(int(packet.data.size()));
        zlibStored(content, packet.data);
    }
    Writer frame;
    frame.varint(int(content.data.size())).raw(content.data.data(), content.data.size());
    if (sealing) sealing->apply(frame.data.data(), frame.data.size());
    for (std::size_t sent = 0; sent < frame.data.size();) {
        const int n = ::send(sock, reinterpret_cast<const char*>(frame.data.data() + sent), int(frame.data.size() - sent), 0);
        if (n <= 0) {
            if (reader.joinable()) return;  // 받는 스레드가 끊긴 것을 안다. 그 앞에 온 것(강퇴 사유)부터 처리하고 알린다
            throw ConnectionClosed();
        }
        sent += std::size_t(n);
    }
}

void Connection::encrypt(const Bytes& secret) { seal(secret, secret), unseal(secret, secret); }

void Connection::unseal(const Bytes& key, const Bytes& vector) {
    opening = std::make_unique<StreamCipher>(key, vector, false);
    if (at < in.size()) opening->apply(in.data() + at, in.size() - at);  // 이미 받아 둔 것도 그 뒤에 온 것이다
}

bool Connection::parse(Packet& out) {
    std::uint32_t length = 0;
    std::size_t q = at;
    for (int i = 0;; i++) {  // 길이는 21비트까지 (Varint21FrameDecoder)
        if (i == 3) throw ProtocolError("패킷 길이가 21비트를 넘음");
        if (q == in.size()) return false;
        const std::uint8_t b = in[q++];
        length |= std::uint32_t(b & 127) << (i * 7);
        if (!(b & 128)) break;
    }
    if (in.size() - q < length) return false;

    Reader frame(in.data() + q, length);
    Bytes inflated;
    if (unpacking >= 0) {
        const int size = frame.varint();
        if (size != 0) {
            if (size < 0 || size > kMaxUncompressed) throw ProtocolError("압축 크기가 규격을 벗어남");
            inflated.resize(std::size_t(size));
            const std::size_t n = frame.remaining();
            if (!inflateZlib(frame.take(n), n, inflated))
                throw ProtocolError("압축을 풀 수 없음");
            frame = Reader(inflated);
        }
    }
    out.id = frame.varint();
    const std::size_t rest = frame.remaining();
    const std::uint8_t* body = frame.take(rest);
    out.body.assign(body, body + rest);

    // 대역폭에는 압축된 본문과 길이 접두부가 모두 들어간다.
    receivedBytes += length + 1u + (length >= 128) + (length >= 16384);
    at = q + length;
    if (at == in.size()) {
        in.clear();
        at = 0;
    } else if (at > 1 << 20) {
        in.erase(in.begin(), in.begin() + std::ptrdiff_t(at));
        at = 0;
    }
    return true;
}

void Connection::startReading(std::function<void(Packet&)> prepare) {
    reader = std::thread([this, prepare = std::move(prepare)] {
        try {
            for (;;) {
                Packet p;
                if (!read(p, 100)) {  // 우리가 닫은 것은 WSAPoll 을 깨우지 않는다. 서버가 멈춰 답하지 않아도 나갈 수 있게 자주 본다
                    std::lock_guard guard(lock);
                    if (closing) return;
                    continue;
                }
                if (prepare) prepare(p), p.at = std::chrono::steady_clock::now();
                std::unique_lock guard(lock);
                room.wait(guard, [this] { return closing || waiting < 64 << 20; });  // 주 스레드가 오래 멈춰 있으면 더 받지 않는다
                if (closing) return;
                waiting += p.body.size();
                queue.push_back(std::move(p));
                arrived.notify_one();
            }
        } catch (...) {
            std::lock_guard guard(lock);
            failure = std::current_exception();
            arrived.notify_one();
        }
    });
}

bool Connection::receive(Packet& out, int timeoutMs) {
    if (!reader.joinable()) return read(out, timeoutMs);
    std::unique_lock guard(lock);
    const auto some = [this] { return !queue.empty() || failure; };
    if (!some() && (timeoutMs <= 0 || !arrived.wait_for(guard, std::chrono::milliseconds(timeoutMs), some))) return false;
    if (queue.empty()) std::rethrow_exception(failure);  // 받은 것을 다 처리한 뒤에 알린다
    out = std::move(queue.front());
    queue.pop_front();
    waiting -= out.body.size();
    room.notify_one();
    return true;
}

bool Connection::read(Packet& out, int timeoutMs) {
    using namespace std::chrono;
    const auto deadline = steady_clock::now() + milliseconds(timeoutMs);
    while (!parse(out)) {
        const auto left = std::max<long long>(0, duration_cast<milliseconds>(deadline - steady_clock::now()).count());
        WSAPOLLFD fd{SOCKET(sock), POLLRDNORM, 0};
        const int ready = WSAPoll(&fd, 1, int(left));
        if (ready == 0) return false;
        const std::size_t old = in.size();
        in.resize(old + 65536);
        const int n = ready < 0 ? -1 : recv(sock, reinterpret_cast<char*>(in.data() + old), 65536, 0);
        in.resize(old + std::size_t(std::max(n, 0)));
        if (opening && n > 0) opening->apply(in.data() + old, std::size_t(n));
        if (n <= 0) throw ConnectionClosed(n < 0 && WSAGetLastError() == WSAECONNRESET);
        heard = steady_clock::now();
    }
    out.at = steady_clock::now();
    return true;
}

}  // namespace mc
