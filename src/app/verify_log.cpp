// logs/latest.log: 줄의 모양, 쓰는 동안 다른 프로그램이 읽을 수 있는지, 두 번째 창, 지난 것을 날짜별 gz 로 남기는지
#include "../chat_log.h"
#include "../image.h"
#include "../item_codec.h"
#include "../log.h"

#include <io.h>
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <regex>
#include <thread>

using namespace mc;
namespace fs = std::filesystem;

static std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

int wmain(int argc, wchar_t**) {
    const fs::path folder = fs::absolute("build/log_check") / std::to_string(argc > 1 ? GetEnvironmentVariableA("LOG_CHECK", nullptr, 0) : GetCurrentProcessId());
    if (argc > 1) {  // 같은 폴더를 쓰는 둘째 창
        char where[1024];
        GetEnvironmentVariableA("LOG_CHECK", where, sizeof where);
        openLog(fs::u8path(where), "latest", true), logInfo("second");
        return 0;
    }
    FILE* console = _fdopen(_dup(_fileno(stdout)), "w");
    int bad = 0;
    const auto check = [&](bool ok, const char* what) { bad += !ok, std::fprintf(console, "%s %s\n", ok ? "PASS" : "FAIL", what); };
    fs::create_directories(folder);
    const std::string old = "[23:59:58] [Render thread/INFO]: [System] [CHAT] \xec\x96\xb4\xec\xa0\x9c\r\n" + std::string(200000, 'x') + "\r\n";
    std::ofstream(folder / "latest.log", std::ios::binary) << old;
    std::ofstream(folder / "2026-01-02-1.log.gz") << "taken";
    const HANDLE h = CreateFileW((folder / "latest.log").c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    SYSTEMTIME day{2026, 1, 0, 2, 12, 0, 0, 0}, utc;
    FILETIME time;
    TzSpecificLocalTimeToSystemTime(nullptr, &day, &utc), SystemTimeToFileTime(&utc, &time), SetFileTime(h, nullptr, nullptr, &time), CloseHandle(h);

    logInfo("before");  // 아직 콘솔로 나간다
    check(openLog(folder, "latest", true), "opens");
    logInfo("hello %d", 5), logFile("only here");
    std::thread([] { logWarn("%s", "from elsewhere"); }).join();
    const std::string now = slurp(folder / "latest.log");  // 쓰는 동안 읽는다
    check(std::regex_match(now, std::regex(R"(\[\d\d:\d\d:\d\d\] \[Render thread/INFO\]: hello 5\r\n\[\d\d:\d\d:\d\d\] \[Render thread/INFO\]: only here\r\n\[\d\d:\d\d:\d\d\] \[Worker/WARN\]: from elsewhere\r\n)")), "readable while open, same lines as vanilla");

    wchar_t self[1024];
    GetModuleFileNameW(nullptr, self, 1024);
    SetEnvironmentVariableA("LOG_CHECK", folder.u8string().c_str());
    std::wstring line = L"\"" + std::wstring(self) + L"\" second";
    STARTUPINFOW how{sizeof how};
    PROCESS_INFORMATION child{};
    if (CreateProcessW(self, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &how, &child)) WaitForSingleObject(child.hProcess, 10000), CloseHandle(child.hThread), CloseHandle(child.hProcess);
    check(slurp(folder / "latest-2.log").find("second") != std::string::npos && slurp(folder / "latest.log") == now, "a second window writes latest-2.log");

    const fs::path packed = folder / "2026-01-02-2.log.gz";
    for (int i = 0; i < 100 && !fs::exists(packed); i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const std::string gz = slurp(packed);
    std::vector<std::uint8_t> out(old.size());
    check(gz.size() > 18 && gz.size() < 4000 && inflateRaw(reinterpret_cast<const std::uint8_t*>(gz.data()) + 10, gz.size() - 18, out) && std::string(out.begin(), out.end()) == old, "the last log is kept as date-number.log.gz");
    check(!fs::exists(folder / "2026-01-02-2.log"), "and its plain copy is gone");

    const auto lines = chatLog(Component::fromNbt(parseSnbt(R"({text:"",extra:[{text:"Click ",click_event:{action:"open_url",url:"https://a.example/x"}},{text:"here\nnow",bold:1b,click_event:{action:"open_url",url:"https://a.example/x"}},)"
        R"({text:" or "},{text:"Buy",click_event:{action:"run_command",command:"/shop 3"}},{text:"https://b.example",click_event:{action:"open_url",url:"https://b.example"}},{text:"Steve",click_event:{action:"suggest_command",command:"/tell Steve "}}]})")), HudInput::Tag{}, Language());
    check(lines == std::vector<std::string>{"[System] [CHAT] Click here\\nnow or Buyhttps://b.exampleSteve", "[CHAT LINK] Click here\\nnow -> https://a.example/x", "[CHAT COMMAND] Buy -> /shop 3"}, "what clickable text opens is on the next lines");
    for (const auto& l : lines) std::fprintf(console, "     %s\n", l.c_str());
    std::fclose(console);
    return bad ? 1 : 0;
}
