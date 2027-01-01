// 내려받기: 이상한 주소와 이상한 응답에 바닐라(자바)와 같은 것을 묻고 같은 것을 받는가. 정답은 dev/tools/oracle/Downloads.java 가 바닐라의 코드를 돌려 적은 것
//   verify_http [build/http/cases.tsv]
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include "../connection.h"
#include "../gen/packet_ids.h"
#include "../http.h"
#include "../session.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <future>
#include <thread>

#pragma comment(lib, "ws2_32")

using namespace mc;

namespace {
std::string unhex(const std::string& h) {
    std::string out;
    for (std::size_t i = 0; i + 1 < h.size(); i += 2) out += char(std::stoi(h.substr(i, 2), nullptr, 16));
    return out;
}
std::vector<std::string> split(const std::string& s, char by) {
    std::vector<std::string> out{""};
    for (const char c : s) c == by ? void(out.emplace_back()) : void(out.back() += c);
    return out;
}
std::string put(std::string s, const std::string& from, const std::string& to) {
    for (std::size_t i = 0; (i = s.find(from, i)) != s.npos; i += to.size()) s.replace(i, from.size(), to);
    return s;
}
std::string escaped(const std::string& s) {  // 자바는 날것으로 보낸다. %XX 로 적어 보내도 서버에는 같은 것이다
    std::string out;
    char b[4];
    for (const char c : s) if (const auto u = static_cast<unsigned char>(c); u <= 32 || u >= 127 || std::strchr("\"<>\\^`{|}", c)) std::snprintf(b, sizeof b, "%%%02X", u), out += b; else out += c;
    return out;
}

// 닫은 것과 끊어 버린 것을 가린다. 그 앞에 온 패킷은 먼저 준다
bool ends(bool broken) {
    const SOCKET door = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int n = sizeof a;
    if (bind(door, reinterpret_cast<sockaddr*>(&a), n) || listen(door, 1) || getsockname(door, reinterpret_cast<sockaddr*>(&a), &n)) return false;
    std::thread server([&] {
        const SOCKET s = accept(door, nullptr, nullptr);
        send(s, "\x02\x07\x2a", 3, 0), Sleep(200);
        const linger off{1, 0};
        if (broken) setsockopt(s, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&off), sizeof off);
        closesocket(s), closesocket(door);
    });
    bool got = false, right = false;
    try {
        Connection c("127.0.0.1", ntohs(a.sin_port));
        c.startReading({});
        for (Packet p; c.receive(p, 5000);) got = p.id == 7 && p.body == Bytes{42};
    } catch (const ConnectionClosed& e) { right = e.reset == broken; }
    server.join();
    return got && right;
}

// 멈춘 서버에서도 바로 나갈 수 있는가. 그런 서버는 우리가 닫은 것에 답하지 않는다
bool leaves() {
    const SOCKET door = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int n = sizeof a;
    if (bind(door, reinterpret_cast<sockaddr*>(&a), n) || listen(door, 1) || getsockname(door, reinterpret_cast<sockaddr*>(&a), &n)) return false;
    auto c = std::make_unique<Connection>("127.0.0.1", ntohs(a.sin_port));
    const SOCKET s = accept(door, nullptr, nullptr);
    c->startReading({});
    Sleep(100);
    std::promise<void> left;
    std::thread player([&] { c.reset(), left.set_value(); });
    const bool quick = left.get_future().wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    closesocket(s), closesocket(door);  // 서버가 닫으면 늘 풀린다
    player.join();
    return quick;
}

// 주 스레드가 서버 팩을 읽느라 손을 놓고 있어도 살아 있느냐는 물음에 답하는가 (Session::reading). 답이 없으면 서버가 30초쯤에 끊는다
bool answersWhileBusy() {
    using namespace packets;
    const SOCKET door = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int n = sizeof a;
    if (bind(door, reinterpret_cast<sockaddr*>(&a), n) || listen(door, 1) || getsockname(door, reinterpret_cast<sockaddr*>(&a), &n)) return false;
    bool configuring = false, playing = false;
    std::thread server([&] {
        const SOCKET s = accept(door, nullptr, nullptr);
        const DWORD patience = 2000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&patience), sizeof patience);
        Bytes in;
        const auto say = [&](int id, const Writer& body = {}) {
            const Bytes packet = Writer().varint(id).raw(body.data.data(), body.data.size()).data, all = Writer().varint(int(packet.size())).raw(packet.data(), packet.size()).data;
            send(s, reinterpret_cast<const char*>(all.data()), int(all.size()), 0);
        };
        const auto hears = [&](int id, std::int64_t number) {  // 그 답이 올 때까지. 다른 것은 흘려보낸다
            const Bytes want = Writer().varint(9).u8(id).i64(number).data;
            for (char part[4096];;) {
                if (std::search(in.begin(), in.end(), want.begin(), want.end()) != in.end()) return true;
                const int got = recv(s, part, sizeof part, 0);
                if (got <= 0) return false;
                in.insert(in.end(), part, part + got);
            }
        };
        say(login_in::LOGIN_FINISHED, Writer().uuid(Uuid{}).utf("Busy").varint(0).u8(0));
        say(configuration_in::KEEP_ALIVE, Writer().i64(0x1122334455667788));
        configuring = hears(configuration_out::KEEP_ALIVE, 0x1122334455667788);
        say(configuration_in::FINISH_CONFIGURATION), say(play_in::KEEP_ALIVE, Writer().i64(0x0102030405060708));
        playing = hears(play_out::KEEP_ALIVE, 0x0102030405060708);
        closesocket(s), closesocket(door);
    });
    Connection c("127.0.0.1", ntohs(a.sin_port));
    Session session(c, "127.0.0.1", ntohs(a.sin_port), {"Busy", {}, ""});
    while (session.state == State::Login) session.poll(5000);  // 여기까지만 하고 손을 놓는다
    server.join();
    return configuring && playing;
}

// 다른 줄 알고 두는 것
constexpr std::pair<const char*, const char*> kKnown[]{
    {"주소 http://{}/a/../b/./c.zip", "WinHTTP 가 길을 줄여 보낸다. 서버에서는 같은 파일이다"}, {"주소 http://{}/a/b/..", "같음"}, {"주소 http://{}/a/.", "같음"},
    {"응답 305 넘김", "자바는 그 주소를 프록시로 쓴다"}, {"응답 308 넘김", "자바는 따라가지 않고 '옮겼다'는 글을 팩으로 받는다. 우리는 따라간다"}, {"응답 넘김 /\xC3\xAD\xC2\x8C\xC2\xA9.zip", "자바는 한글이 깨진 주소를 묻는다"},
    {"응답 길이보다 김", "규격에 어긋난 답"}, {"응답 길이가 글자", "규격에 어긋난 답. WinHTTP 가 받지 않는다"}, {"응답 길이 음수", "같음"}, {"응답 콜론 없는 줄", "같음"}};

struct Server {
    SOCKET door = socket(AF_INET, SOCK_STREAM, 0);
    std::string at;
    std::mutex lock;
    std::vector<std::string> answers, asked;
    Server() {
        sockaddr_in a{};
        a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int n = sizeof a;
        if (bind(door, reinterpret_cast<sockaddr*>(&a), n) || listen(door, 50) || getsockname(door, reinterpret_cast<sockaddr*>(&a), &n)) throw std::runtime_error("서버를 열지 못함");
        at = "127.0.0.1:" + std::to_string(ntohs(a.sin_port));
        std::thread([this] { for (SOCKET s; (s = accept(door, nullptr, nullptr)) != INVALID_SOCKET;) std::thread(&Server::serve, this, s).detach(); }).detach();
    }
    void serve(SOCKET s) {
        const DWORD wait = 3000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof wait);
        std::string head, answer;
        for (char c; head.size() < 4 || head.compare(head.size() - 4, 4, "\r\n\r\n");) if (recv(s, &c, 1, 0) != 1) break; else head += c;
        if (!head.empty()) {
            {
                const std::lock_guard hold(lock);
                answer = put(answers[std::min(asked.size(), answers.size() - 1)], "{}", at), asked.push_back(put(head, at, "{}"));
            }
            for (std::size_t i = 0; i < answer.size();) if (const int n = send(s, answer.data() + i, int(answer.size() - i), 0); n > 0) i += std::size_t(n); else break;
            shutdown(s, SD_SEND);
            for (char b[4096]; recv(s, b, sizeof b, 0) > 0;) {}
        }
        closesocket(s);
    }
};

std::map<std::string, std::string> fields(const std::string& head) {  // 머리말. 이름의 대소문자와 차례는 뜻이 없다
    std::map<std::string, std::string> out;
    const auto lines = split(put(head, "\r", ""), '\n');
    for (std::size_t i = 1; i < lines.size(); i++) if (const auto c = lines[i].find(':'); c != std::string::npos) {
        std::string name = lines[i].substr(0, c), value = lines[i].substr(lines[i].find_first_not_of(' ', c + 1));
        for (char& x : name) x = char(std::tolower(x));
        if (name == "connection") for (char& x : value) x = char(std::tolower(x));
        out[name] = value;
    }
    return out;
}
std::string target(const std::string& head) { const auto line = head.substr(0, head.find("\r\n")); return line.substr(0, 4) == "GET " ? escaped(line.substr(4, line.rfind(' ') - 4)) : line; }
}  // namespace

int main(int argc, char** argv) try {
    WSADATA started;
    if (WSAStartup(MAKEWORD(2, 2), &started)) return 1;
    Server server;
    std::ifstream in(argc > 1 ? argv[1] : "build/http/cases.tsv");
    int count = 0, bad = 0, easier = 0;
    for (std::string line; std::getline(in, line);) {
        const auto c = split(line, '\t');
        const std::string name = unhex(c[0]), url = put(unhex(c[1]), "{}", server.at);
        {
            const std::lock_guard hold(server.lock);
            server.answers.clear(), server.asked.clear();
            for (const auto& a : split(c[4], '|')) server.answers.push_back(unhex(a));
        }
        std::vector<std::pair<std::string, std::string>> headers;
        for (const char* h : {"X-Minecraft-Username", "X-Minecraft-UUID", "X-Minecraft-Version", "X-Minecraft-Version-ID", "X-Minecraft-Pack-Format"}) headers.emplace_back(h, "x");
        headers.emplace_back("User-Agent", "Minecraft Java/x");
        const bool valid = validHttpUrl(url);
        std::string got = "fail", why;
        if (valid) try {
            const Bytes b = httpGet(url, headers, std::size_t(std::stoi(c[3])));
            got = "ok:" + std::string(b.begin(), b.end());
        } catch (const std::exception& e) { why = e.what(); }
        count++;
        if (valid != (c[2] == "1")) bad++, std::printf("다름: %s · 주소를 %s\n", name.substr(0, 90).c_str(), valid ? "받아 줌" : "받지 않음");
        const std::string want = c[5] == "fail" ? "fail" : "ok:" + unhex(c[5].substr(3));
        if (want == "fail") { if (got != "fail") easier++, std::printf("  우리만 됨: %s\n", name.substr(0, 90).c_str()); continue; }  // 바닐라에서 안 되는 것이 우리에게서 되는 것은 괜찮다
        std::string wrong;
        if (!valid) wrong = "주소를 받지 않음";
        else if (got != want) wrong = "받은 것이 다름: " + got.substr(0, 40) + " " + why;
        const auto asked = split(c[6], '|');
        const std::lock_guard hold(server.lock);
        if (wrong.empty() && asked.size() != server.asked.size()) wrong = "물은 횟수 " + std::to_string(asked.size()) + " / " + std::to_string(server.asked.size());
        for (std::size_t i = 0; wrong.empty() && i < asked.size(); i++) {
            const std::string theirs = unhex(asked[i]), &ours = server.asked[i];
            if (target(theirs) != target(ours)) wrong = "물은 것이 다름: " + target(theirs).substr(0, 60) + " / " + target(ours).substr(0, 60);
            else if (fields(theirs) != fields(ours)) {
                wrong = "머리말이 다름:";
                auto a = fields(theirs), b = fields(ours);
                for (const auto& [k, v] : a) if (!b.count(k) || b[k] != v) wrong += " [" + k + ": " + v + " / " + (b.count(k) ? b[k] : "없음") + "]";
                for (const auto& [k, v] : b) if (!a.count(k)) wrong += " [우리만 " + k + ": " + v + "]";
            }
        }
        const auto known = std::find_if(std::begin(kKnown), std::end(kKnown), [&](const auto& k) { return name == k.first; });
        if (!wrong.empty() && known != std::end(kKnown)) std::printf("  알고 있음: %s · %s\n", known->first, known->second);
        else if (!wrong.empty()) bad++, std::printf("다름: %s · %s\n", name.substr(0, 90).c_str(), wrong.c_str());
    }
    if (!answersWhileBusy()) bad++, std::puts("다름: 바쁜 동안 서버의 물음에 답하지 않음");
    if (!leaves()) bad++, std::puts("다름: 답하지 않는 서버에서 바로 나가지 못함");
    for (const bool broken : {false, true}) if (!ends(broken)) bad++, std::printf("다름: 연결이 %s\n", broken ? "끊김" : "닫힘");
    std::printf("경우 %d개, 다른 것 %d개, 바닐라에서는 안 되는데 우리는 되는 것 %d개\n", count, bad, easier);
    return bad != 0 || count == 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 1;
}
