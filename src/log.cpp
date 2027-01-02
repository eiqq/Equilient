#include "log.h"

#include "encode.h"
#include "http.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <thread>

namespace mc {
namespace fs = std::filesystem;
namespace {

unsigned long gameThread = 0;  // 0 이면 아직 파일을 열지 않았다
thread_local std::map<std::string, std::string> hidden;

// 이름부터 바꾸고 뒤에서 묶는다. 묶는 도중에 꺼져도 글은 남는다. 다른 창이 쓰는 중이면 이름이 바뀌지 않는다
void keep(const fs::path& old) {
    struct _stat64 file{};
    std::error_code ec;
    if (_wstat64(old.c_str(), &file) != 0) return;
    std::tm day{};
    localtime_s(&day, &file.st_mtime);
    char date[16];
    std::strftime(date, sizeof date, "%Y-%m-%d-", &day);
    fs::path from = old;
    for (int i = 1; i < 10000; i++) {
        const fs::path to = old.parent_path() / (date + std::to_string(i) + ".log"), packed = to.wstring() + L".gz";
        if (fs::exists(to, ec) || fs::exists(packed, ec)) continue;
        if (!MoveFileExW(from.c_str(), to.c_str(), 0)) {
            if (GetLastError() == ERROR_ALREADY_EXISTS) continue;  // 함께 켠 창이 방금 이 번호를 썼다. 덮지 않는다
            return;
        }
        from = to;
        if (fs::exists(packed, ec)) continue;  // 그 창이 그사이 다 묶었다
        if (file.st_size < 64 << 20) std::thread([to, packed, size = std::size_t(file.st_size)] {
            try {
                std::error_code gone;
                std::ifstream in(to, std::ios::binary);
                const Bytes text(std::istreambuf_iterator<char>(in), {}), all = compress(Packing::Gzip, text.data(), text.size());
                in.close();
                if (!all.empty() && text.size() == size) store(packed, all.data(), all.size()), fs::remove(to, gone);  // 다 읽었을 때만
            } catch (const std::exception&) {}
        }).detach();
        return;
    }
}

void put(const char* level, const char* format, va_list args) {
    va_list again;
    va_copy(again, args);
    std::string text(std::size_t(std::max(0, std::vsnprintf(nullptr, 0, format, again))) + 1, '\0');
    va_end(again);
    std::vsnprintf(text.data(), text.size(), format, args);
    // Lua의 print와 오류, 채팅에 설정값이 그대로 들어가도 남기지 않는다.
    for (const auto& entry : hidden) {
        const auto& value = entry.second;
        for (std::size_t at = 0; (at = text.find(value, at)) != text.npos; at += value.size())
            text.replace(at, value.size(), value.size(), '*');
    }
    text.back() = '\n';
    static std::mutex& lock = *new std::mutex;  // 끝날 때 다른 스레드가 적고 있어도 되게 지우지 않는다
    const std::lock_guard<std::mutex> hold(lock);
    if (gameThread) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        std::printf("[%02d:%02d:%02d] [%s/%s]: ", t.wHour, t.wMinute, t.wSecond, GetCurrentThreadId() == gameThread ? "Render thread" : "Worker", level);
    }
    std::fwrite(text.data(), 1, text.size(), stdout), std::fflush(stdout);
}

}  // namespace

bool openLog(const fs::path& folder, const std::string& name, bool history) {
    if (history) keep(folder / "previous.log");  // 12/30 까지의 판이 남긴 것
    FILE *file = nullptr, *same = nullptr;
    for (int n = 1; n < 10 && !file; n++) {
        const fs::path at = folder / (name + (n == 1 ? "" : "-" + std::to_string(n)) + ".log");
        if (history) keep(at);
        if (std::error_code none; history && fs::exists(at, none)) continue;  // 다른 창이 쓰는 중이거나, 누가 열어 보고 있어 옮기지 못했다. 지우지 않는다
        file = _wfsopen(at.c_str(), L"w", _SH_DENYWR);
    }
    if (!file) return false;
    const bool ok = _wfreopen_s(&same, L"NUL", L"w", stdout) == 0 && _wfreopen_s(&same, L"NUL", L"w", stderr) == 0 &&  // 창만 있는 프로그램에는 아직 표준 출력이 없다
                    _dup2(_fileno(file), _fileno(stdout)) == 0 && _dup2(_fileno(file), _fileno(stderr)) == 0;
    std::fclose(file);
    if (ok) gameThread = GetCurrentThreadId();
    return ok;
}
bool logOpened() { return gameThread != 0; }
void hideFromLog(const std::string& key, const std::string& value) {
    if (value.size() < 4) hidden.erase(key);  // 한두 글자까지 가리면 로그를 읽을 수 없다
    else hidden[key] = value;
}

#define LOG(level) va_list args; va_start(args, format); put(level, format, args); va_end(args)
void logInfo(const char* format, ...) { LOG("INFO"); }
void logWarn(const char* format, ...) { LOG("WARN"); }
void logError(const char* format, ...) { LOG("ERROR"); }
void logFile(const char* format, ...) {
    if (!gameThread) return;
    LOG("INFO");
}
#undef LOG

}  // namespace mc
