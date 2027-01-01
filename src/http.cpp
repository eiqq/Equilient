#include "http.h"
#include "app_name.h"
#include "version.h"
#include "words.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>

#pragma comment(lib, "winhttp")
#pragma comment(lib, "bcrypt")

namespace mc {
namespace {

std::wstring wide(const std::string& s) {
    std::wstring w(std::size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error("Download failed: " + what + " (" + std::to_string(GetLastError()) + ")"); }

// 자바의 URL 이 읽는 그대로 읽고, 바닐라가 보내는 그대로 보낸다. 윈도우의 것(WinHttpCrackUrl, 저절로 넘어가기)은 # 을 보내고 /../ 를 줄이고 빈칸에서 멈춘다
struct Url { std::string scheme, host, path, query; int port = 0; bool asked = false; };  // asked: ? 가 있었다
std::optional<Url> parse(const std::string& given, const Url* from = nullptr) {  // from: 넘겨준 주소. 나머지를 여기서 잇는다
    std::size_t start = 0, end = given.size();
    while (end > 0 && static_cast<unsigned char>(given[end - 1]) <= ' ') end--;
    while (start < end && static_cast<unsigned char>(given[start]) <= ' ') start++;
    std::string s = given.substr(start, end - start);
    const auto lower = [](std::string x) { for (char& c : x) if (c >= 'A' && c <= 'Z') c += 32; return x; };
    if (lower(s.substr(0, 4)) == "url:") s.erase(0, 4);
    Url u;
    if (const auto colon = s.find_first_of(":/#"); colon != s.npos && s[colon] == ':')
        if (const std::string name = lower(s.substr(0, colon)); !name.empty() && name[0] >= 'a' && name[0] <= 'z' && name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.+-") == name.npos) u.scheme = name, s.erase(0, colon + 1);
    if (u.scheme.empty() && !from) return std::nullopt;
    if (u.scheme.empty()) u = *from;
    if (u.scheme != "http" && u.scheme != "https") return std::nullopt;
    if (const auto mark = s.find('#'); mark != s.npos) s.resize(mark);
    if (s.empty() && from) return u;  // 조각뿐이거나 비었으면 같은 곳
    const auto mark = s.find('?');
    u.asked = mark != s.npos, u.query = u.asked ? s.substr(mark + 1) : std::string();
    if (u.asked) s.resize(mark);
    if (s.compare(0, 2, "//") == 0 && s.compare(0, 4, "////") != 0) {
        const auto slash = std::min(s.find('/', 2), s.size());
        std::string host = s.substr(2, slash - 2);
        s.erase(0, slash);
        if (const auto at = host.find('@'); at != host.npos) host = at == host.rfind('@') ? host.substr(at + 1) : std::string();
        const auto colon = host.find(':', host[0] == '[' ? std::min(host.find(']'), host.size()) : 0);
        u.port = 0;
        if (colon != host.npos) {
            const std::string port = host.substr(colon + 1);
            if (port.size() > 5 || port.find_first_not_of("0123456789") != port.npos) return std::nullopt;
            u.port = std::atoi(port.c_str()), host.resize(colon);
        }
        u.host = host, u.path.clear();
    }
    if (s.empty()) { if (u.asked && from) u.path = u.path.substr(0, u.path.rfind('/') + 1); return u; }
    if (s[0] == '/' || u.path.empty()) return u.path = (s[0] == '/' ? "" : "/") + s, u;
    std::string& p = u.path;
    p = p.substr(0, p.rfind('/') + 1) + s;  // 이어 붙인 길만 다듬는다
    for (std::size_t i; (i = p.find("/./")) != p.npos;) p.erase(i, 2);
    for (std::size_t i = 0; (i = p.find("/../", i)) != p.npos;) {
        const auto before = i ? p.rfind('/', i - 1) : p.npos;
        if (before != p.npos && p.compare(before, 4, "/../") != 0) p.erase(before, i + 3 - before), i = 0;
        else i += 3;
    }
    while (p.size() >= 3 && p.compare(p.size() - 3, 3, "/..") == 0) {
        const auto i = p.find("/.."), before = i ? p.rfind('/', i - 1) : p.npos;
        if (before == p.npos) break;
        p.resize(before + 1);
    }
    if (p.size() >= 2 && p.compare(p.size() - 2, 2, "/.") == 0) p.pop_back();
    return u;
}

struct Close { void operator()(void* h) const { WinHttpCloseHandle(h); } };
using Handle = std::unique_ptr<void, Close>;

}  // namespace

bool validHttpUrl(const std::string& url) { return parse(url).has_value(); }  // ClientCommonPacketListenerImpl.parseResourcePackUrl

namespace {

// GET 이거나, body 가 있으면 JSON 을 POST 한다. 상태와 내용을 돌려준다
int ask(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers, const std::string* body, std::size_t limit, Bytes& out, const char* method = nullptr, const HttpProgress& progress = {}, int hops = 0, HttpAllow allow = nullptr, bool again = false) {
    httpRequests++;
    if (allow && !allow(url)) throw std::runtime_error("허용되지 않은 주소");
    const auto to = parse(url);
    const std::string file = to ? (to->path.empty() ? "/" : to->path) + (to->asked ? "?" + to->query : "") : "\n";
    if (file.find('\n') != file.npos || to->host.empty()) fail("bad address");
    const bool secure = to->scheme == "https";
    std::wstring path;
    for (const char c : file) {  // 자바는 빈칸과 한글을 날것으로 보낸다. 받는 쪽에는 %XX 와 같다
        wchar_t hex[4];
        if (const auto b = static_cast<unsigned char>(c); b > 32 && b < 127 && b != '\\') path += wchar_t(b);
        else swprintf_s(hex, L"%%%02X", b), path += hex;
    }
    static const HINTERNET session = WinHttpOpen(L"Minecraft Java/" MC_NAME, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);  // 하나만 두면 같은 서버와의 연결을 이어 쓴다. 끌 때 닫지 않는다 (뒤에서 쓰는 중일 수 있다)
    if (!session) fail("start");
    [[maybe_unused]] static const bool patient = WinHttpSetTimeouts(session, 0, 60000, 60000, 300000);  // 물어봐야 그때 팩을 묶는 서버가 있다. 자바는 끝없이 기다린다
    static DWORD both = TRUE;  // IPv6 가 막힌 집에서 1분씩 기다리지 않게. 자바는 IPv4 부터 해 본다
    [[maybe_unused]] static const bool quick = WinHttpSetOption(session, WINHTTP_OPTION_IPV6_FAST_FALLBACK, &both, sizeof both);
    const Handle connection(WinHttpConnect(session, wide(to->host).c_str(), INTERNET_PORT(to->port ? to->port : secure ? 443 : 80), 0));
    if (!connection) fail("connect");
    const Handle request(WinHttpOpenRequest(connection.get(), method ? wide(method).c_str() : body ? L"POST" : L"GET", path.c_str(), nullptr, nullptr, nullptr, (secure ? WINHTTP_FLAG_SECURE : 0) | WINHTTP_FLAG_ESCAPE_DISABLE | WINHTTP_FLAG_ESCAPE_DISABLE_QUERY));
    if (!request) fail("request");
    if (allow) WinHttpSetTimeouts(request.get(), 5000, 5000, 10000, 10000);
    else if (!progress) WinHttpSetTimeouts(request.get(), 0, 60000, 30000, 30000);  // 오래 기다리는 것은 서버 팩처럼 큰 것을 받을 때만. 접속 확인이 5분씩 매달리지 않게
    // 옮겨 간 주소는 우리가 따라간다. WinHTTP 는 그 주소의 # 을 떼지 않고 보내서 Dropbox 가 400 을 준다. 자바처럼 쿠키도 보내지 않는다
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    if (!WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off) && allow) fail("redirect");
    WinHttpAddRequestHeaders(request.get(), L"Accept: */*", DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD);
    for (const auto& [name, value] : headers) WinHttpAddRequestHeaders(request.get(), wide(name + ": " + value).c_str(), DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD);
    if (body && !method) WinHttpAddRequestHeaders(request.get(), L"Content-Type: application/json; charset=utf-8", DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD);
    const DWORD length = body ? DWORD(body->size()) : 0;
    if (!WinHttpSendRequest(request.get(), nullptr, 0, body ? const_cast<char*>(body->data()) : nullptr, length, length, 0) || !WinHttpReceiveResponse(request.get(), nullptr)) {
        if (!again && (!body || body->empty())) return ask(url, headers, body, limit, out, method, progress, hops, allow, true);  // 이어 쓴 연결을 서버가 말없이 끊어 두었을 수 있다. 자바처럼 한 번 더
        fail("응답");
    }
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
    if (!body && hops < 20 && status >= 300 && status <= 308 && (status < 304 || status > 306)) {  // HttpURLConnection.followRedirect. 308 과 http 에서 https 로 가는 것은 자바는 따라가지 않지만, 따라가면 받아진다
        std::optional<std::string> next;
        std::wstring text(1 << 16, L'\0');
        for (DWORD at = 0, n; n = DWORD(text.size() * sizeof(wchar_t)), WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_LOCATION, nullptr, text.data(), &n, &at);) next = std::filesystem::path(text.substr(0, n / sizeof(wchar_t))).u8string();  // 여럿이면 마지막 것
        auto there = next ? parse(*next) : std::nullopt;
        if (next && !there) there = parse(*next, &*to);
        if (there && (there->scheme == "https" || !secure))
            return ask(there->scheme + "://" + there->host + (there->port ? ":" + std::to_string(there->port) : "") + there->path + (there->asked ? "?" + there->query : ""), headers, body, limit, out, method, progress, hops + 1, allow);
    }
    if (!body && status >= 400) return int(status);
    std::int64_t total = -1;
    if (DWORD length2 = 0, size2 = sizeof length2, none = 0; !WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_TRANSFER_ENCODING, nullptr, nullptr, &none, nullptr) && GetLastError() == ERROR_WINHTTP_HEADER_NOT_FOUND && WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &length2, &size2, nullptr)) total = length2;
    if (progress) progress(0, total);
    for (;;) {
        DWORD ready = 0, got = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &ready)) fail("read");
        if (ready == 0 && total > std::int64_t(out.size()) && status != 304) throw std::runtime_error("Download failed: it stopped halfway");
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

Bytes httpGet(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers, std::size_t limit, const HttpProgress& progress, HttpAllow allow) {
    Bytes out;
    if (const int status = ask(url, headers, nullptr, limit, out, nullptr, progress, 0, allow); status >= 400 || (allow && status != 200)) throw std::runtime_error("Download failed: the server answered " + std::to_string(status));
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

std::string webHost(std::string_view url) {
    if (url.size() > 8192 || url.size() < 9) return {};
    for (unsigned char c : url) if (c <= 32 || c == 127 || c == '\\') return {};
    const auto lower = [](std::string s) {
        for (char& c : s) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        return s;
    };
    if (lower(std::string(url.substr(0, 8))) != "https://") return {};
    url.remove_prefix(8);
    auto host = url.substr(0, url.find_first_of("/?#"));
    if (const auto port = host.find(':'); port != host.npos) {
        if (host.substr(port) != ":443") return {};
        host = host.substr(0, port);
    }
    if (host.size() > 253 || host.find('.') == host.npos) return {};
    const auto result = lower(std::string(host));
    host = result;
    for (;;) {
        const auto dot = host.find('.');
        const auto part = host.substr(0, dot);
        if (part.empty() || part.size() > 63 || part.front() == '-' || part.back() == '-' ||
            part.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != part.npos) return {};
        if (dot == host.npos) break;
        host.remove_prefix(dot + 1);
    }
    // 숫자뿐인 끝 이름과 16진수로 적은 주소도 받지 않는다.
    if (host == "localhost" || host.find_first_not_of("0123456789") == host.npos ||
        (host.substr(0, 2) == "0x" && host.find_first_not_of("0123456789abcdef", 2) == host.npos)) return {};
    return result;
}

std::string webRedirect(const std::string& url, const std::string& location) {
    if (location.empty() || location.size() > 8192) return {};
    for (unsigned char c : location) if (c <= 32 || c == 127 || c == '\\') return {};
    // 절대 주소는 parse가 사용자 이름을 떼기 전에 검사한다.
    if (location.compare(0, 2, "//") == 0) return "https:" + location;
    const auto first = location.find_first_of(":/?#");
    if (first != location.npos && location[first] == ':') return location;
    if (location.front() == '?') return url.substr(0, url.find_first_of("?#")) + location;
    const auto from = parse(url);
    if (!from) return {};
    const auto to = parse(location, &*from);
    if (!to) return {};
    return "https://" + from->host + to->path + (to->asked ? "?" + to->query : "");
}

WebReply httpWeb(const WebRequest& request) { return httpWebAt(request, 0); }
WebReply httpWebAt(const WebRequest& request, int port) {
    const auto host = webHost(request.url);
    const auto to = parse(request.url);
    if (!to || host.empty() || request.body.size() > (1u << 20)) fail("address");
    const auto left = [&] {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(request.until - std::chrono::steady_clock::now()).count();
        if (ms <= 0) throw std::runtime_error("timeout");
        return int(std::min<std::int64_t>(ms, request.file.handle ? 60000 : 15000));  // 파일은 오래 걸린다. 이만큼 멈춰 있으면 끊긴 것이다
    };
    // 계정이나 다른 다운로드가 쓴 연결과 인증 정보를 함께 쓰지 않는다.
    Handle session(WinHttpOpen(L"" APP_NAME "/" APP_VERSION, WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0));
    const int ms = left();
    if (!session || !WinHttpSetTimeouts(session.get(), ms, ms, ms, ms)) fail("session");
    Handle connection(WinHttpConnect(session.get(), port ? L"127.0.0.1" : wide(host).c_str(), port ? INTERNET_PORT(port) : INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!connection) fail("connect");
    const auto path = wide((to->path.empty() ? "/" : to->path) + (to->asked ? "?" + to->query : ""));
    Handle call(WinHttpOpenRequest(connection.get(), request.method.empty() ? request.post ? L"POST" : L"GET" : wide(request.method).c_str(), path.c_str(), nullptr, nullptr, nullptr, port ? 0 : WINHTTP_FLAG_SECURE));
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    DWORD auth = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    if (!call || !WinHttpSetOption(call.get(), WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off) ||
        !WinHttpSetOption(call.get(), WINHTTP_OPTION_AUTOLOGON_POLICY, &auth, sizeof auth)) fail("request");
    for (const auto& [key, value] : request.headers)
        if (!WinHttpAddRequestHeaders(call.get(), wide(key + ": " + value).c_str(), DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD)) fail("header");
    const DWORD size = DWORD(request.body.size());
    const bool sends = request.file.handle != nullptr;
    if (sends && request.file.size > (64u << 20)) fail("file");
    if (!WinHttpSendRequest(call.get(), nullptr, 0, size ? const_cast<char*>(request.body.data()) : nullptr, size, sends ? DWORD(request.file.size) : size, 0)) fail("send");
    const auto timeout = [&] {
        const int remaining = left();
        if (!WinHttpSetTimeouts(call.get(), remaining, remaining, remaining, remaining)) fail("timeout");
    };
    if (sends) {
        std::vector<char> block(1 << 16);
        for (std::uint64_t done = 0; done < request.file.size;) {
            timeout();
            OVERLAPPED at{};
            at.Offset = DWORD(request.file.from + done), at.OffsetHigh = DWORD((request.file.from + done) >> 32);
            DWORD got = 0, sent = 0;
            if (!ReadFile(request.file.handle.get(), block.data(), DWORD(std::min<std::uint64_t>(block.size(), request.file.size - done)), &got, &at) || !got) fail("file");
            if (!WinHttpWriteData(call.get(), block.data(), got, &sent) || sent != got) fail("send");
            done += got;
        }
    }
    timeout();
    if (!WinHttpReceiveResponse(call.get(), nullptr)) fail("response");
    WebReply reply;
    DWORD status = 0, bytes = sizeof status;
    if (!WinHttpQueryHeaders(call.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &bytes, nullptr)) fail("status");
    reply.status = int(status);
    const auto header = [&](DWORD which) -> std::string {
        std::wstring value(8192, L'\0');
        DWORD n = DWORD(value.size() * sizeof(wchar_t));
        if (!WinHttpQueryHeaders(call.get(), which, nullptr, value.data(), &n, nullptr)) {
            if (GetLastError() == ERROR_WINHTTP_HEADER_NOT_FOUND) return {};
            fail("header");
        }
        return std::filesystem::path(value.substr(0, n / sizeof(wchar_t))).u8string();
    };
    reply.type = header(WINHTTP_QUERY_CONTENT_TYPE);
    {
        DWORD length = 0;
        WinHttpQueryHeaders(call.get(), WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &length, WINHTTP_NO_HEADER_INDEX);
        std::wstring raw(length <= (1u << 18) ? length / sizeof(wchar_t) + 1 : 0, L'\0');
        if (!raw.empty() && length && WinHttpQueryHeaders(call.get(), WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, raw.data(), &length, WINHTTP_NO_HEADER_INDEX)) {
            raw.resize(length / sizeof(wchar_t));
            for (std::size_t from = std::min(raw.find(L"\r\n"), raw.size()); from < raw.size();) {  // 첫 줄은 HTTP/1.1 200 OK 다
                const auto end = std::min(raw.find(L"\r\n", from), raw.size());
                const std::wstring line = raw.substr(from, end - from);
                from = end + 2;
                const auto colon = line.find(L':');
                if (colon == line.npos || !colon) continue;
                std::string name = std::filesystem::path(line.substr(0, colon)).u8string();
                for (char& c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
                const auto value = line.find_first_not_of(L" \t", colon + 1);
                reply.headers.emplace_back(std::move(name), value == line.npos ? std::string() : std::filesystem::path(line.substr(value)).u8string());
            }
        }
    }
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) reply.location = header(WINHTTP_QUERY_LOCATION);
    if (!reply.location.empty()) return reply;
    for (;;) {
        timeout();
        char buffer[16384];
        DWORD got = 0;
        if (!WinHttpReadData(call.get(), buffer, sizeof buffer, &got)) fail("read");
        if (!got) return reply;
        if (reply.body.size() + got > (4u << 20)) throw std::runtime_error("reply too large");
        reply.body.append(buffer, got);
    }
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
        std::ifstream there(to, std::ios::binary);  // 다른 창이 먼저 놓아 쥐고 있으면 괜찮다. 내용이 다르면(깨진 옛것) 안 된다
        const std::string old{std::istreambuf_iterator<char>(there), {}};
        if (!there.is_open() || old.size() != n || std::memcmp(old.data(), data, n) != 0) throw std::runtime_error(phrase("Could not write the file: ", "파일을 저장하지 못했습니다: ") + to.u8string());
    }
}

}  // namespace mc
