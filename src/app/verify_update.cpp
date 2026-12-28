// 자동 업데이트: GitHub 의 답 읽기, 새 판인지 가리기, 받아서 갈아 끼우기. GitHub 대신 이 프로그램이 localhost 에서 답한다
//   verify_update 임시폴더
#include "../http.h"
#include "../update.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <thread>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>

#pragma comment(lib, "ws2_32")

using namespace mc;
using namespace mc::update;
namespace fs = std::filesystem;

static int bad = 0, count = 0;
static void check(bool ok, const char* what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what); }
static Bytes contents(const fs::path& f) { std::ifstream in(f, std::ios::binary); return Bytes(std::istreambuf_iterator<char>(in), {}); }

struct Server {  // 길마다 정해 둔 것을 준다. 짧게 끊는 길(/cut)은 말한 길이의 반만 준다
    std::map<std::string, Bytes> pages;
    SOCKET listener = INVALID_SOCKET;
    std::string at;
    std::thread loop;
    Server() {
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
        listener = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(listener, reinterpret_cast<sockaddr*>(&a), sizeof a), listen(listener, 8);
        int n = sizeof a;
        getsockname(listener, reinterpret_cast<sockaddr*>(&a), &n);
        at = "http://127.0.0.1:" + std::to_string(ntohs(a.sin_port));
    }
    void run() {
        loop = std::thread([this] {
            for (SOCKET s; (s = accept(listener, nullptr, nullptr)) != INVALID_SOCKET; closesocket(s)) {
                char asked[4096]{};
                recv(s, asked, sizeof asked - 1, 0);
                const std::string line(asked), path = line.substr(4, line.find(' ', 4) - 4);
                const auto page = pages.find(path);
                const Bytes& body = page == pages.end() ? Bytes{} : page->second;
                const std::string head = std::string("HTTP/1.1 ") + (page == pages.end() ? "404 Not Found" : "200 OK") + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";
                send(s, head.data(), int(head.size()), 0);
                const std::size_t all = path == "/cut" ? body.size() / 2 : body.size();
                for (std::size_t sent = 0; sent < all;) {
                    const int n = send(s, reinterpret_cast<const char*>(body.data()) + sent, int(std::min<std::size_t>(65536, all - sent)), 0);
                    if (n <= 0) break;
                    sent += std::size_t(n);
                }
                shutdown(s, SD_SEND);
            }
        });
    }
    ~Server() { closesocket(listener); if (loop.joinable()) loop.join(); }
};

static Bytes answer(const std::string& url, const Bytes& file, const char* when, const std::string& digest = {}) {
    const std::string s = "{\"tag_name\": \"v0.1.0\", \"assets\": [{\"name\": \"Other.exe\", \"size\": 1, \"digest\": \"sha256:" + std::string(64, '0') + "\", \"updated_at\": \"2030-01-01T00:00:00Z\", \"browser_download_url\": \"x\"}, "
        "{\"name\": \"App-1.exe\", \"size\": " + std::to_string(file.size()) + ", \"digest\": \"" + (digest.empty() ? "sha256:" + sha256Hex(file) : digest) + "\", \"updated_at\": \"" + when + "\", \"browser_download_url\": \"" + url + "\"}]}";
    return Bytes(s.begin(), s.end());
}
static Updater::State settle(const Updater& u) {  // 하던 일이 끝날 때까지
    for (int i = 0; i < 400 && (u.state() == Updater::Checking || u.state() == Updater::Downloading); i++) std::this_thread::sleep_for(std::chrono::milliseconds(25));
    return u.state();
}

int main(int argc, char** argv) try {
    if (argc > 1 && std::string(argv[1]) == "--wait") return Sleep(20000), 0;  // 켜 둔 exe 노릇
    const fs::path dir = fs::absolute(argc > 1 ? argv[1] : "build/update_check"), exe = dir / "App.exe";
    fs::remove_all(dir), fs::create_directories(dir);
    wchar_t self[1024];
    GetModuleFileNameW(nullptr, self, 1024);
    fs::copy_file(self, exe);  // 진짜 exe 여야 만든 때가 들어 있다
    const Bytes old = contents(exe);
    Bytes fresh = old;
    fresh.insert(fresh.end(), 300000, 7);  // 새 판

    check(sha256Hex({'a', 'b', 'c'}) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 (FIPS 180-2 부록 B)");
    const Bytes good = answer("u", fresh, "2026-12-28T11:32:04Z");
    const auto r = parse(std::string(good.begin(), good.end()), "App-1.exe");
    check(r && r->tag == "v0.1.0" && r->url == "u" && r->size == std::int64_t(fresh.size()) && r->sha256 == sha256Hex(fresh) && r->published == 1798457524, "GitHub 의 답 읽기");
    check(!parse(std::string(good.begin(), good.end()), "App-2.exe"), "없는 파일");
    const Bytes unsigned_ = answer("u", fresh, "2026-12-28T11:32:04Z", "null");
    check(!parse(std::string(unsigned_.begin(), unsigned_.end()), "App-1.exe"), "견줄 검사값이 없으면 새 판으로 치지 않는다");
    const std::int64_t built = builtAt(exe);
    check(built > 1700000000 && built <= std::int64_t(std::time(nullptr)) + 60 && builtAt(dir / "none.exe") == 0, "exe 를 만든 때");
    Release later = *r;
    later.published = built + 100;
    check(newer(later, exe), "다르고 나중에 올라온 것은 새 판");
    later.published = built - 100;
    check(!newer(later, exe), "지금 것보다 먼저 올라온 것으로 되돌리지 않는다");
    later.published = built + 100, later.sha256 = sha256Hex(old);
    check(!newer(later, exe), "같은 파일이면 새 판이 아니다");

    const auto refused = [&](const Release& what, const Bytes& with) {
        try { replace(exe, what, with); } catch (const std::exception&) { return contents(exe) == old && !fs::exists(dir / "App.exe.new"); }
        return false;
    };
    Bytes damaged = fresh;
    damaged[1000] ^= 1;
    check(refused(*r, damaged) && refused(*r, Bytes(fresh.begin(), fresh.end() - 1)) && refused(*r, {}), "한 글자라도 다르면 바꾸지 않는다");

    Server server;
    server.pages["/file"] = server.pages["/cut"] = fresh;
    server.pages["/new"] = answer(server.at + "/file", fresh, "2035-01-01T00:00:00Z");
    server.pages["/same"] = answer(server.at + "/file", old, "2035-01-01T00:00:00Z");
    server.pages["/short"] = answer(server.at + "/cut", fresh, "2035-01-01T00:00:00Z");
    server.pages["/broken"] = Bytes{'{'};
    server.run();
    const auto ask = [&](const char* path) { Updater u(exe, server.at + path, "App-1.exe"); u.check(); return settle(u); };
    check(ask("/same") == Updater::Current, "같으면 최신");
    check(ask("/none") == Updater::Offline && ask("/broken") == Updater::Offline, "묻지 못하면 조용히");
    {
        Updater u(exe, server.at + "/short", "App-1.exe");
        u.check();
        check(settle(u) == Updater::Available, "새 판이 있다");
        u.install();
        check(settle(u) == Updater::Failed && contents(exe) == old && !fs::exists(dir / "App.exe.new"), "받다가 끊기면 쓰던 것이 그대로 남는다");
    }
    // 켜 둔 exe 를 갈아 끼운다: 진짜로 켜 놓고
    std::wstring line = L"\"" + exe.wstring() + L"\" --wait";
    STARTUPINFOW how{sizeof how};
    PROCESS_INFORMATION child{};
    check(CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &how, &child) != 0, "켜 두기");
    Updater u(exe, server.at + "/new", "App-1.exe");
    u.install();
    check(u.state() == Updater::Idle, "확인하기 전에는 받지 않는다");
    u.check(), settle(u), u.install();
    check(settle(u) == Updater::Done && u.percent() == 100 && contents(exe) == fresh, "켜 둔 exe 를 새것으로");
    sweep(exe);
    check(fs::exists(dir / "App.exe.old"), "옛것은 아직 쓰는 중이라 남는다");
    Release again = *r;
    replace(exe, again, fresh);
    check(fs::exists(dir / "App.exe.old1") && contents(exe) == fresh, "옛 이름을 쓰는 중이면 다음 번호로");
    TerminateProcess(child.hProcess, 0), WaitForSingleObject(child.hProcess, 5000), CloseHandle(child.hThread), CloseHandle(child.hProcess);
    std::ofstream(dir / "App.exe.txt") << "x";
    sweep(exe);
    check(!fs::exists(dir / "App.exe.old") && !fs::exists(dir / "App.exe.old1") && fs::exists(dir / "App.exe.txt") && contents(exe) == fresh, "꺼지면 옛것만 치운다");
    fs::remove_all(dir);
    std::printf("%s %d개 중 틀린 것 %d개\n", bad ? "실패" : "통과", count, bad);
    return bad != 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 1;
}
