#include "http.h"
#include "version.h"
#include "words.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#include <shlwapi.h>

#include <fstream>
#include <memory>

#pragma comment(lib, "winhttp")
#pragma comment(lib, "bcrypt")
#pragma comment(lib, "shlwapi")

namespace mc {
namespace {

std::wstring wide(const std::string& s) {
    std::wstring w(std::size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error("Download failed: " + what + " (" + std::to_string(GetLastError()) + ")"); }

struct Close { void operator()(void* h) const { WinHttpCloseHandle(h); } };
using Handle = std::unique_ptr<void, Close>;

}  // namespace

bool validHttpUrl(const std::string& url) {
    if (url.empty() || url.find_first_of("\r\n\0", 0, 3) != std::string::npos) return false;
    const auto address = wide(url);
    URL_COMPONENTS parts{sizeof(URL_COMPONENTS)};
    parts.dwHostNameLength = DWORD(-1);
    return WinHttpCrackUrl(address.c_str(), 0, 0, &parts) && parts.lpszHostName && parts.dwHostNameLength && parts.dwHostNameLength < 256 &&
           (parts.nScheme == INTERNET_SCHEME_HTTP || parts.nScheme == INTERNET_SCHEME_HTTPS);
}

namespace {

// GET 이거나, body 가 있으면 JSON 을 POST 한다. 상태와 내용을 돌려준다
int ask(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers, const std::string* body, std::size_t limit, Bytes& out, const char* method = nullptr, const HttpProgress& progress = {}, int hops = 0) {
    const std::wstring address = wide(url);
    URL_COMPONENTS parts{sizeof(URL_COMPONENTS)};
    wchar_t host[256];
    parts.lpszHostName = host, parts.dwHostNameLength = 256;
    parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
    if (!WinHttpCrackUrl(address.c_str(), 0, 0, &parts)) fail("bad address");
    std::wstring path = std::wstring(parts.lpszUrlPath, parts.dwUrlPathLength) + std::wstring(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    path.resize(std::min(path.size(), path.find(L'#')));  // 조각은 보내지 않는다. 서버들이 리소스팩 주소 끝에 #해시 를 붙여 둔다
    static const HINTERNET session = WinHttpOpen(L"Minecraft Java/" MC_NAME, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);  // 하나만 두면 같은 서버와의 연결을 이어 쓴다. 끌 때 닫지 않는다 (뒤에서 쓰는 중일 수 있다)
    if (!session) fail("start");
    static const bool patient = WinHttpSetTimeouts(session, 0, 60000, 60000, 300000);  // 물어봐야 그때 팩을 묶는 서버가 있다. 자바는 끝없이 기다린다
    (void)patient;
    const Handle connection(WinHttpConnect(session, host, parts.nPort, 0));
    if (!connection) fail("connect");
    const Handle request(WinHttpOpenRequest(connection.get(), method ? wide(method).c_str() : body ? L"POST" : L"GET", path.c_str(), nullptr, nullptr, nullptr, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
    if (!request) fail("request");
    // 옮겨 간 주소는 우리가 따라간다. WinHTTP 는 그 주소의 # 을 떼지 않고 보내서 Dropbox 가 400 을 준다. 자바처럼 쿠키도 보내지 않는다
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off);
    WinHttpAddRequestHeaders(request.get(), L"Accept: */*", DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD);
    for (const auto& [name, value] : headers) WinHttpAddRequestHeaders(request.get(), wide(name + ": " + value).c_str(), DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD);
    if (body && !method) WinHttpAddRequestHeaders(request.get(), L"Content-Type: application/json; charset=utf-8", DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD);
    const DWORD length = body ? DWORD(body->size()) : 0;
    if (!WinHttpSendRequest(request.get(), nullptr, 0, body ? const_cast<char*>(body->data()) : nullptr, length, length, 0) || !WinHttpReceiveResponse(request.get(), nullptr)) fail("응답");
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
    if (DWORD n = 0; !body && status > 300 && status < 309 && hops < 20 && !WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_LOCATION, nullptr, nullptr, &n, nullptr) && n) {
        std::wstring next(n / sizeof(wchar_t), L'\0'), full(address.size() + next.size() + 16, L'\0');
        DWORD room = DWORD(full.size());
        WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_LOCATION, nullptr, next.data(), &n, nullptr), next.resize(n / sizeof(wchar_t));
        if (!PathIsURLW(next.c_str()) && UrlCombineW(address.c_str(), next.c_str(), full.data(), &room, 0) == S_OK) next.assign(full, 0, room);
        const auto starts = [&](const wchar_t* with) { return _wcsnicmp(next.c_str(), with, wcslen(with)) == 0; };
        if (starts(L"https://") || (starts(L"http://") && parts.nScheme == INTERNET_SCHEME_HTTP)) return ask(std::filesystem::path(next).u8string(), headers, body, limit, out, method, progress, hops + 1);
    }
    if (!body && status != 200) return int(status);
    std::int64_t total = -1;
    if (DWORD length2 = 0, size2 = sizeof length2; progress && WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &length2, &size2, nullptr)) total = length2;
    if (progress) progress(0, total);
    for (;;) {
        DWORD ready = 0, got = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &ready)) fail("read");
        if (ready == 0) return int(status);
        if (out.size() + ready > limit) throw std::runtime_error("Download failed: too large");
        const std::size_t at = out.size();
        out.resize(at + ready);
        if (!WinHttpReadData(request.get(), &out[at], ready, &got)) fail("read");
        out.resize(at + got);
        if (progress) progress(std::int64_t(out.size()), total);
    }
}

}  // namespace

Bytes httpGet(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers, std::size_t limit, const HttpProgress& progress) {
    Bytes out;
    if (const int status = ask(url, headers, nullptr, limit, out, nullptr, progress); status != 200) throw std::runtime_error("Download failed: the server answered " + std::to_string(status));
    return out;
}

HttpReply httpAsk(const std::string& method, const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers) {
    Bytes out;
    const std::string nothing;
    const int status = ask(url, headers, &nothing, 4 << 20, out, method.c_str());
    return {status, std::string(out.begin(), out.end())};
}

HttpReply httpPost(const std::string& url, const std::string& json) {
    Bytes out;
    const int status = ask(url, {}, &json, 1 << 20, out);
    return {status, std::string(out.begin(), out.end())};
}

HttpReply httpSend(const std::string& method, const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers, const std::string& body) {
    Bytes out;
    const int status = ask(url, headers, &body, 4 << 20, out, method.c_str());
    return {status, std::string(out.begin(), out.end())};
}

template <std::size_t N> static std::string hashed(BCRYPT_ALG_HANDLE kind, const Bytes& data) {
    std::uint8_t hash[N];
    if (BCryptHash(kind, nullptr, 0, const_cast<PUCHAR>(data.data()), ULONG(data.size()), hash, sizeof hash) != 0) throw std::runtime_error("Could not hash a file");
    std::string out;
    for (const std::uint8_t b : hash) out += "0123456789abcdef"[b >> 4], out += "0123456789abcdef"[b & 15];
    return out;
}
std::string sha1Hex(const Bytes& data) { return hashed<20>(BCRYPT_SHA1_ALG_HANDLE, data); }
std::string sha256Hex(const Bytes& data) { return hashed<32>(BCRYPT_SHA256_ALG_HANDLE, data); }

void store(const std::filesystem::path& to, const void* data, std::size_t n) {
    namespace fs = std::filesystem;
    fs::create_directories(to.parent_path());
    const fs::path part = to.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId()) + L".part";
    {
        std::ofstream out(part, std::ios::binary);
        out.write(static_cast<const char*>(data), std::streamsize(n));
        if (!out.flush()) throw std::runtime_error(phrase("Could not write the file: ", "파일을 저장하지 못했습니다: ") + to.u8string());
    }
    if (!MoveFileExW(part.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        std::error_code ignored;
        fs::remove(part, ignored);
        if (!fs::exists(to)) throw std::runtime_error(phrase("Could not write the file: ", "파일을 저장하지 못했습니다: ") + to.u8string());
    }
}

}  // namespace mc
