// 검사: 서버에 들어가 정한 시간 동안 끊기지 않고 머무는가, 모르는 패킷이 없는가.
// 사용: connect <주소> <포트> <이름> <초> [캡처 파일 [packs]]      끊기거나 모르는 패킷이 있으면 종료 코드 1. packs: 리소스팩을 받은 척한다
#include "../session.h"

#include <cstdio>
#include <filesystem>
#include <fstream>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace mc;

int main(int argc, char** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 5) return std::puts("사용: connect <주소> <포트> <이름> <초> [캡처 파일]"), 2;
    std::ofstream capture;
    if (argc > 5) capture.open(std::filesystem::u8path(argv[5]), std::ios::binary);

    const auto port = std::uint16_t(std::stoi(argv[2]));
    Connection connection(argv[1], port);
    Session session(connection, argv[1], port, {argv[3], {}, {}});
    if (argc > 5) {
        auto write = [&](State state, int id, const Bytes& body) {
            const Writer w = Writer().u8(int(state)).i32(id).i32(std::int32_t(body.size())).raw(body.data(), body.size());
            capture.write(reinterpret_cast<const char*>(w.data.data()), std::streamsize(w.data.size()));
        };
        session.onPacket = [write](State state, const Packet& p) { write(state, p.id, p.body); };
        session.onTick = [write, &capture] { write(State::Tick, 0, {}), capture.flush(); };
    }
    if (argc > 6) session.onPack = [&](const Session::PackPush& p) {
        for (const auto reply : {Session::Accepted, Session::Downloaded, Session::Loaded}) session.replyPack(p.id, reply);
    };
    std::string ended;
    try {
        session.run(std::chrono::seconds(std::stoi(argv[4])));
    } catch (const std::exception& e) {
        ended = e.what();
    }

    int total = 0, unknown = 0;
    for (const auto& [key, count] : session.received) {
        const auto name = Session::packetName(key.first, key.second);
        total += count;
        if (name.empty()) unknown += count;
    }
    std::printf("패킷 %d개 (%zu종류), 모르는 것 %d개 / 청크 %zu개 / 위치 %.2f %.2f %.2f / 월드 준비 %s\n", total, session.received.size(), unknown,
                session.chunks.size(), session.x, session.y, session.z, session.playerLoaded ? "됨" : "안 됨");
    const bool ok = ended.empty() && unknown == 0 && session.playerLoaded;
    std::printf("%s%s%s\n", ok ? "통과: 끝까지 머묾" : "실패", ended.empty() ? "" : ": ", ended.c_str());
    return ok ? 0 : 1;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
