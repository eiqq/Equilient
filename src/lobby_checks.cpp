#include "server_ping.h"
#include "gen/packet_ids.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")

namespace {
using namespace mc;

void check(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error("lobby server: " + why);
}

Bytes readAll(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    check(bool(in), path.u8string());
    return Bytes(std::istreambuf_iterator<char>(in), {});
}

struct Scratch {
    const std::filesystem::path dir = "build/lobby/ping-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64());
    const std::filesystem::path file = dir / "servers.dat";
    Scratch() { check(std::filesystem::create_directory(dir), "test directory"); }
    ~Scratch() {
        std::error_code ec;
        std::filesystem::remove(file, ec);
        std::filesystem::remove(dir / "servers.dat_old", ec);
        std::filesystem::remove(dir, ec);
    }
};

void checkList(const Scratch& output) {
    const auto oracle = readAll("build/lobby/servers.oracle.dat");
    ServerList list;
    check(list.load(output.file) && list.visible.empty(), "new list");
    for (int i = 0; i < 3; ++i) {
        ServerData data("서버🍀" + std::to_string(i), "localhost:" + std::to_string(25000 + i));
        data.pack = ServerData::Pack(i);
        if (!i) {
            data.acceptCodeOfConduct("Hi");
            data.icon = {0,1,255,2};
        }
        list.add(std::move(data), i == 2);
    }
    check(list.save() && readAll(output.file) == oracle, "servers.dat bytes");
    check(list.load(output.file) && list.visible.size() == 2 && list.hidden.size() == 1, "load");
    auto& first = list.visible[0];
    check(first.name == "서버🍀0" && first.icon == Bytes{0,1,255,2} && first.hasAcceptedCodeOfConduct("Hi") &&
          !first.hasAcceptedCodeOfConduct("Bye") && !first.decodeIcon(), "properties");
    check(first.pack == ServerData::Pack::Enabled && list.visible[1].pack == ServerData::Pack::Disabled &&
          list.hidden.front().pack == ServerData::Pack::Prompt, "acceptTextures");
    check(list.swap(0, 1), "swap save");
    check(readAll(output.dir / "servers.dat_old") == oracle, "backup bytes");
    check(list.load(output.file) && list.visible.at(1).ip == "localhost:25000", "swap order");
    check(list.find("localhost:25002") == &list.hidden.front() && list.unhide("localhost:25002") &&
          list.hidden.empty() && list.visible.back().name == "서버🍀2", "unhide");
    list.visible.erase(list.visible.begin());
    for (int i = 0; i < 18; ++i) list.add(ServerData("Direct", std::to_string(i)), true);
    check(list.save() && list.load(output.file) && list.visible.size() == 2 && list.hidden.size() == 16 &&
          list.hidden.front().ip == "17" && list.hidden.back().ip == "2", "hidden limit");
    list.visible.clear();
    list.hidden.clear();
    check(list.save() && list.load(output.file) && list.visible.empty() && list.hidden.empty(), "empty list");
}

struct Oracle {
    Bytes bytes = readAll(MC == 260401 ? "../26.4.1/build/lobby/status.oracle.bin" : "build/lobby/status.oracle.bin");
    Reader r{bytes};
    Bytes packet() {
        auto n = std::size_t(r.i32());
        const auto* begin = r.take(n);
        return Bytes(begin, begin + n);
    }
    std::string text() {
        const auto data = packet();
        return std::string(data.begin(), data.end());
    }
    Component component() { return Component::fromJson(Json::parse(text())); }
};

bool same(const Component& a, const Component& b) {
    if (a.type != b.type || a.text != b.text || a.fallback != b.fallback || !(a.style == b.style) ||
        a.with.size() != b.with.size() || a.extra.size() != b.extra.size()) return false;
    for (std::size_t i = 0; i < a.with.size(); ++i) if (!same(a.with[i], b.with[i])) return false;
    for (std::size_t i = 0; i < a.extra.size(); ++i) if (!same(a.extra[i], b.extra[i])) return false;
    return true;
}

struct Sockets {
    Sockets() {
        WSADATA wsa;
        check(!WSAStartup(MAKEWORD(2, 2), &wsa), "WSAStartup");
    }
    ~Sockets() { WSACleanup(); }
};

struct Socket {
    SOCKET handle;
    explicit Socket(SOCKET socket) : handle(socket) {
        check(handle != INVALID_SOCKET, "socket");
        const DWORD ms = 3000;
        check(!setsockopt(handle, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms) &&
              !setsockopt(handle, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms), "timeout");
    }
    Socket(const Socket&) = delete;
    ~Socket() { closesocket(handle); }
    Socket incoming() const {
        WSAPOLLFD wait{handle, POLLRDNORM, 0};
        check(WSAPoll(&wait, 1, 5000) == 1, "accept timeout");
        return Socket(accept(handle, nullptr, nullptr));
    }
    Bytes read(int size) const {
        Bytes b(std::size_t(size), 0);
        int at = 0;
        while (at < size) {
            int n = recv(handle, reinterpret_cast<char*>(b.data() + at), size - at, 0);
            check(n > 0, "recv");
            at += n;
        }
        return b;
    }
    Bytes packet() const {
        unsigned length = 0;
        for (int i = 0; i < 3; ++i) {
            auto b = read(1).front();
            length |= unsigned(b & 127) << (i * 7);
            if (b < 128) return read(int(length));
        }
        throw std::runtime_error("bad status packet size");
    }
    void write(const Bytes& data) const {
        int at = 0;
        while (at < int(data.size())) {
            int n = send(handle, reinterpret_cast<const char*>(data.data() + at), int(data.size()) - at, 0);
            check(n > 0, "send");
            at += n;
        }
    }
    void respond(const Bytes& data) const {
        write(Writer().varint(int(data.size())).raw(data.data(), data.size()).data);
    }
};

void checkPing(Oracle& oracle, const Scratch& output) {
    Sockets network;
    Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof addr;
    check(!bind(listener.handle, reinterpret_cast<const sockaddr*>(&addr), size) && !listen(listener.handle, 1) &&
          !getsockname(listener.handle, reinterpret_cast<sockaddr*>(&addr), &size), "loopback");
    const auto port = ntohs(addr.sin_port);
    const auto ip = "127.0.0.1:" + std::to_string(port);
    auto handshake = oracle.packet();
    const auto request = oracle.packet();
    const auto ping = oracle.packet();
    auto pong = oracle.packet();
    Bytes responses[] = {oracle.packet(), oracle.packet(), oracle.packet()};
    const auto motd = oracle.component();
    const auto count = oracle.component();
    check(handshake.size() >= 3 && ping.size() == 9 && pong.size() == 9, "oracle packet shape");
    handshake[handshake.size() - 3] = std::uint8_t(port >> 8);
    handshake[handshake.size() - 2] = std::uint8_t(port);
    ServerList list;
    check(list.load(output.file), "empty list reload");
    ServerPing worker;
    for (int i = 0; i < 4; ++i) {
        list.visible = {ServerData("A", ip), ServerData("B", ip)};
        worker.start(list.visible.front());
        std::swap(list.visible[0], list.visible[1]);
        auto& row = list.visible[1];
        {
            auto peer = listener.incoming();
            check(peer.packet() == handshake, "handshake");
            check(peer.packet() == request, "status request");
            if (i < 3) {
                peer.respond(responses[i]);
                auto got = peer.packet();
                check(got.size() == ping.size(), "ping size");
                std::copy(got.end() - 8, got.end(), pong.end() - 8);
                Reader timestamp(got.data() + 1, 8);
                const auto sent = timestamp.i64();
                using namespace std::chrono;
                const auto now = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
                check(sent <= now && sent + 5000 >= now, "ping time");
                std::fill(got.end() - 8, got.end(), 0);
                check(got == ping, "ping packet");
                peer.respond(pong);
            }
        }
        if (i == 3) {
            auto peer = listener.incoming();
            Writer expected;
            auto legacy = [&](std::u16string_view s) {
                expected.u16(int(s.size()));
                for (auto c : s) expected.u16(c);
            };
            expected.u8(254).u8(1).u8(250);
            legacy(u"MC|PingHost");
            expected.u16(25).u8(127);
            legacy(u"127.0.0.1");
            expected.i32(port);
            check(peer.read(int(expected.data.size())) == expected.data, "legacy request");
            expected.data.clear();
            expected.u8(255);
            constexpr char16_t response[] = u"§1\0" u"74\0old\0옛날\0" u"3\0" u"8";
            legacy({response, std::size(response) - 1});
            peer.write(expected.data);
        }
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        using State = ServerData::State;
        while (std::chrono::steady_clock::now() < limit) {
            worker.poll(list);
            if (row.state == State::Successful || row.state == State::Incompatible) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        check(row.state == (i == 0 ? State::Successful : State::Incompatible) && list.visible[0].state == State::Initial,
              "status state " + std::to_string(i));
        if (i != 3) check(same(row.motd, motd), "MOTD");
        if (!i) {
            check(same(row.status, count) && row.online == 4 && row.maximum == 16 && row.protocol == packets::kProtocolVersion, "player count");
            check(row.playerList.size() == 3 && row.playerList[0].text == "A" && row.playerList[1].text == "multiplayer.status.anonymous_player" &&
                  row.playerList[2].text == "multiplayer.status.and_more" && row.playerList[2].with.at(0).text == "2", "player sample");
            const auto image = row.decodeIcon();
            check(image && image->rgba[0] == 0xab && image->rgba[1] == 0x23 && image->rgba[2] == 0x74 && image->rgba[3] == 255, "favicon");
            ServerList cached;
            check(cached.load(output.file) && cached.visible.size() == 2 && cached.visible[1].icon == row.icon, "icon persistence");
        } else if (i < 3) {
            check(row.status.text == "multiplayer.status.unknown" && row.status.style.color == 0x555555 &&
                  row.version.text == (i == 1 ? "Old" : "multiplayer.status.old") &&
                  row.protocol == (i == 1 ? packets::kProtocolVersion - 1 : 0), "incompatible version");
        } else check(row.motd.text == "옛날" && row.version.text == "old" && row.online == 3 && row.maximum == 8, "legacy response");
    }
}

}  // namespace

void verifyLobbyServers() {
    using namespace mc;
    Scratch output;
    checkList(output);
    Oracle oracle;
    checkPing(oracle, output);
    const auto bars = oracle.r.i32();
    check(bars == 12, "bar count");
    for (int i = 0; i < bars; ++i) {
        ServerData server;
        server.state = ServerData::State(oracle.r.i32());
        server.ping = oracle.r.i32();
        check(oracle.text() == server.pingSprite(0, 0) && same(oracle.component(), server.pingTooltip()), "bar " + std::to_string(i));
    }
    const auto addresses = oracle.r.i32();
    check(addresses == 14, "address count");
    for (int i = 0; i < addresses; ++i) {
        const auto input = oracle.text();
        auto address = parseServerAddress(input);
        check(bool(address) == oracle.r.boolean(), "validate " + input);
        if (address) check(address->host == oracle.text() && address->port == oracle.r.i32(), "parse " + input);
    }
    // 자바의 IDN.toASCII 가 준 답. 다른 서버로 넘겨질 때(TRANSFER)는 이것만 거친다
    for (const auto& [host, ascii] : {std::pair<const char*, const char*>{"한글.kr", "xn--bj0bj06e.kr"}, {"마크서버.한국", "xn--hz2b23c1zf83t.xn--3e0b707e"}, {"테스트.서버.kr", "xn--9t4b11yi5a.xn--hk3b17f.kr"},
             {"MineCraft서버.KR", "xn--minecraft-j660bu72a.KR"}, {"play.마인크래프트.com", "play.xn--hj2bm5bm1v7vib0c1ue.com"}, {"ㅋㅋㅋ.kr", "xn--eqdaa.kr"}, {"서버。한국", "xn--hk3b17f.xn--3e0b707e"}, {"한글.kr.", "xn--bj0bj06e.kr."},
             {"xn--bj0bj06e.kr", "xn--bj0bj06e.kr"}, {"Example.COM", "Example.COM"}, {"[::1]", "::1"}}) {
        check(asciiHost(host) == ascii, "ascii " + std::string(host) + " " + asciiHost(host));
        const auto typed = parseServerAddress(host);
        check(typed && typed->host == ascii, "typed " + std::string(host));
    }
    const auto announcements = oracle.r.i32();
    check(announcements == 5, "LAN count");
    LanDiscovery lan;
    for (int i = 0; i < announcements; ++i) {
        auto data = oracle.text();
        bool valid = oracle.r.boolean();
        check(lan.announce("127.0.0.1", data) == valid && !lan.announce("127.0.0.1", data), "LAN " + data);
        if (valid) check(lan.servers.back().name == oracle.text() && lan.servers.back().ip == "127.0.0.1:" + oracle.text() &&
                         lan.servers.back().lan, "LAN name");
    }
    check(!oracle.r.remaining(), "trailing data");
    std::cout << "servers.dat " << readAll("build/lobby/servers.oracle.dat").size() << " bytes, loopback 3+1 legacy, "
              << bars << " symbols + tooltips, " << addresses << " addresses, " << announcements << " LAN\n";
}
