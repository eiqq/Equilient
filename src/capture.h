#pragma once
// 캡처 읽기: u8 상태, i32 번호, i32 길이, 내용. connect.exe 가 적은 파일(검사용)과 녹화의 덩어리(recording.h)가 이 모양이다
#include "session.h"

#include <filesystem>
#include <fstream>
#include <iterator>

namespace mc {

struct Captured {
    State state;
    Packet packet;
};

inline std::vector<Captured> parseCapture(const Bytes& all) {
    std::vector<Captured> out;
    for (Reader r(all); r.remaining() >= 9;) {
        Captured c;
        c.state = State(r.u8());
        c.packet.id = r.i32();
        const std::size_t n = std::size_t(r.i32());
        if (n > r.remaining()) break;  // 적는 도중에 꺼서 마지막 것이 잘렸다
        const std::uint8_t* b = r.take(n);
        c.packet.body.assign(b, b + n);
        out.push_back(std::move(c));
    }
    return out;
}

inline std::vector<Captured> readCapture(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("캡처를 열 수 없음: " + path.u8string());
    return parseCapture(Bytes{std::istreambuf_iterator<char>(in), {}});
}

}  // namespace mc
