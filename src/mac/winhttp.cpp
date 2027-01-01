// 맥의 빌드에서만: shim/winhttp.h 의 몸통. 묻는 것 하나가 curl 하나다. 본문은 읽는 쪽이 달라는 만큼만 받는다
#include <winhttp.h>

#include <curl/curl.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unistd.h>

namespace {
std::string narrow(const wchar_t* s) { return s ? std::filesystem::path(std::wstring(s)).string() : std::string(); }
struct Node {
    std::string agent, host, method, path, body, raw, inbox;
    std::size_t taken = 0;
    bool direct = false, secure = false, headed = false, paused = false, over = false;
    int port = 0;
    long connectMs = 60000, idleMs = 30000;
    CURLcode result = CURLE_OK;
    CURL* easy = nullptr;
    CURLM* multi = nullptr;
    curl_slist* headers = nullptr;
    ~Node() {
        if (multi && easy) curl_multi_remove_handle(multi, easy);
        if (easy) curl_easy_cleanup(easy);
        if (multi) curl_multi_cleanup(multi);
        curl_slist_free_all(headers);
    }
};
Node& of(HINTERNET h) { return *static_cast<Node*>(h); }
DWORD why(CURLcode c) {  // 오류 글에 적는 번호. 이름, 연결, 시간, 인증서만 윈도우의 것으로
    return c == CURLE_COULDNT_RESOLVE_HOST ? 12007 : c == CURLE_COULDNT_CONNECT ? 12029 : c == CURLE_OPERATION_TIMEDOUT ? 12002 : c == CURLE_SSL_CONNECT_ERROR || c == CURLE_PEER_FAILED_VERIFICATION ? 12175 : 13000 + DWORD(c);
}
bool fail(DWORD e) { return SetLastError(e), false; }
std::size_t onHeader(char* p, std::size_t, std::size_t n, void* to) {
    Node& r = *static_cast<Node*>(to);
    if (n >= 5 && !std::memcmp(p, "HTTP/", 5)) r.raw.clear();  // 100 Continue 나 프록시의 것 다음에 진짜가 온다
    r.raw.append(p, n);
    if (n <= 2 && r.raw.size() > 12 && r.raw[9] != '1') r.headed = true;  // 빈 줄: 머리글이 끝났다. 1xx 면 다음 것을 기다린다
    return n;
}
std::size_t onBody(char* p, std::size_t, std::size_t n, void* to) {
    Node& r = *static_cast<Node*>(to);
    r.headed = true;
    if (r.inbox.size() - r.taken > (1u << 20)) return r.paused = true, std::size_t(CURL_WRITEFUNC_PAUSE);  // 읽는 쪽이 밀렸다
    if (r.taken) r.inbox.erase(0, r.taken), r.taken = 0;
    return r.inbox.append(p, n), n;
}
bool step(Node& r) {  // 조금 더 받는다. 끝났거나 틀렸으면 over
    int running = 0, left = 0;
    if (curl_multi_perform(r.multi, &running) != CURLM_OK) return r.over = true, r.result = CURLE_RECV_ERROR, false;
    while (const CURLMsg* m = curl_multi_info_read(r.multi, &left)) if (m->msg == CURLMSG_DONE) r.over = true, r.result = m->data.result;
    if (!r.over && !r.paused && r.inbox.size() == r.taken) curl_multi_poll(r.multi, nullptr, 0, 200, nullptr);
    return !r.over || r.result == CURLE_OK;
}
}  // namespace

HINTERNET WinHttpOpen(const wchar_t* agent, DWORD access, const wchar_t*, const wchar_t*, DWORD) {
    static const bool ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    if (!ready) return nullptr;
    auto* n = new Node;
    return n->agent = narrow(agent), n->direct = access == WINHTTP_ACCESS_TYPE_NO_PROXY, n;
}
HINTERNET WinHttpConnect(HINTERNET session, const wchar_t* host, INTERNET_PORT port, DWORD) {
    auto* n = new Node;
    const Node& s = of(session);
    return n->agent = s.agent, n->direct = s.direct, n->connectMs = s.connectMs, n->idleMs = s.idleMs, n->host = narrow(host), n->port = port, n;
}
HINTERNET WinHttpOpenRequest(HINTERNET connection, const wchar_t* method, const wchar_t* path, const wchar_t*, const wchar_t*, const wchar_t**, DWORD flags) {
    const Node& c = of(connection);
    auto r = std::make_unique<Node>();
    r->agent = c.agent, r->direct = c.direct, r->host = c.host, r->port = c.port, r->connectMs = c.connectMs, r->idleMs = c.idleMs, r->method = narrow(method), r->path = narrow(path), r->secure = flags & WINHTTP_FLAG_SECURE;
    r->easy = curl_easy_init(), r->multi = curl_multi_init();
    return r->easy && r->multi ? r.release() : nullptr;
}
BOOL WinHttpCloseHandle(HINTERNET h) { return delete static_cast<Node*>(h), TRUE; }
BOOL WinHttpSetTimeouts(HINTERNET h, int, int connect, int, int receive) { return of(h).connectMs = connect > 0 ? connect : 60000, of(h).idleMs = receive > 0 ? receive : 300000, TRUE; }
BOOL WinHttpSetOption(HINTERNET, DWORD, void*, DWORD) { return TRUE; }  // 쿠키, 저절로 옮겨 가기, 저절로 로그인: curl 은 시키지 않으면 하지 않는다
BOOL WinHttpAddRequestHeaders(HINTERNET h, const wchar_t* line, DWORD, DWORD) {
    std::string text = narrow(line);
    if (text.find_first_of("\r\n") != text.npos) return fail(87);
    if (const auto colon = text.find(':'); colon != text.npos && text.find_first_not_of(" \t", colon + 1) == text.npos) text = text.substr(0, colon) + ";";  // 빈 값은 이렇게 적어야 보낸다
    curl_slist* more = curl_slist_append(of(h).headers, text.c_str());
    return more ? (of(h).headers = more, true) : fail(14);
}
BOOL WinHttpSendRequest(HINTERNET h, const wchar_t*, DWORD, void* body, DWORD n, DWORD, DWORD_PTR) { return of(h).body.assign(static_cast<const char*>(body ? body : ""), body ? n : 0), TRUE; }
BOOL WinHttpWriteData(HINTERNET h, const void* data, DWORD n, DWORD* done) { return of(h).body.append(static_cast<const char*>(data), n), *done = n, TRUE; }
BOOL WinHttpReceiveResponse(HINTERNET h, void*) {  // 여기서 보내고, 머리글이 다 올 때까지 기다린다
    Node& r = of(h);
    CURL* c = r.easy;
    const std::string host = r.host.find(':') != std::string::npos && r.host[0] != '[' ? "[" + r.host + "]" : r.host;
    const std::string url = (r.secure ? "https://" : "http://") + host + ":" + std::to_string(r.port) + (r.path.empty() ? "/" : r.path);
    for (const char* none : {"Expect:"}) if (curl_slist* more = curl_slist_append(r.headers, none)) r.headers = more;
    curl_easy_setopt(c, CURLOPT_URL, url.c_str()), curl_easy_setopt(c, CURLOPT_PATH_AS_IS, 1L), curl_easy_setopt(c, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L), curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L), curl_easy_setopt(c, CURLOPT_USERAGENT, r.agent.c_str());
    curl_easy_setopt(c, CURLOPT_HTTP_VERSION, long(CURL_HTTP_VERSION_1_1)), curl_easy_setopt(c, CURLOPT_HTTPHEADER, r.headers), curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, r.secure ? "https" : "http");
    if (r.direct) curl_easy_setopt(c, CURLOPT_PROXY, "");
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, r.connectMs), curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L), curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, std::max(1L, r.idleMs / 1000));
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, onHeader), curl_easy_setopt(c, CURLOPT_HEADERDATA, &r), curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onBody), curl_easy_setopt(c, CURLOPT_WRITEDATA, &r);
    if (r.method == "HEAD") curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
    else if (r.method != "GET" || !r.body.empty()) curl_easy_setopt(c, CURLOPT_POSTFIELDS, r.body.data()), curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, curl_off_t(r.body.size()));
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, r.method.c_str());
    if (curl_multi_add_handle(r.multi, c) != CURLM_OK) return fail(12029);
    while (!r.headed && !r.over) if (!step(r)) return fail(why(r.result));
    return !r.raw.empty() || fail(12152);
}
BOOL WinHttpQueryHeaders(HINTERNET h, DWORD what, const wchar_t*, void* out, DWORD* bytes, DWORD* index) {
    Node& r = of(h);
    const DWORD kind = what & 0xffff;
    std::string value = r.raw;
    if (kind == WINHTTP_QUERY_STATUS_CODE) {
        long status = 0;
        curl_easy_getinfo(r.easy, CURLINFO_RESPONSE_CODE, &status);
        return *static_cast<DWORD*>(out) = DWORD(status), TRUE;
    }
    if (kind != WINHTTP_QUERY_RAW_HEADERS_CRLF) {
        const char* name = kind == WINHTTP_QUERY_LOCATION ? "location" : kind == WINHTTP_QUERY_CONTENT_TYPE ? "content-type" : kind == WINHTTP_QUERY_TRANSFER_ENCODING ? "transfer-encoding" : "content-length";
        bool found = false;
        DWORD seen = 0;
        for (std::size_t at = 0; at < r.raw.size() && !found;) {
            const auto end = std::min(r.raw.find("\r\n", at), r.raw.size());
            const std::string line = r.raw.substr(at, end - at);
            at = end + 2;
            const auto colon = line.find(':');
            if (colon == line.npos || strcasecmp(line.substr(0, colon).c_str(), name) != 0 || seen++ != (index ? *index : 0)) continue;
            const auto from = line.find_first_not_of(" \t", colon + 1);
            value = from == line.npos ? "" : line.substr(from, line.find_last_not_of(" \t") + 1 - from), found = true;
        }
        if (!found) return fail(ERROR_WINHTTP_HEADER_NOT_FOUND);
        if (index) ++*index;
        if (what & WINHTTP_QUERY_FLAG_NUMBER64) return *static_cast<ULONGLONG*>(out) = std::strtoull(value.c_str(), nullptr, 10), TRUE;
        if (what & WINHTTP_QUERY_FLAG_NUMBER) return *static_cast<DWORD*>(out) = std::strtoul(value.c_str(), nullptr, 10), TRUE;
    }
    std::wstring wide;
    for (const char c : value) wide += wchar_t(static_cast<unsigned char>(c));  // 머리글은 한 글자가 한 바이트다
    const DWORD need = DWORD((wide.size() + 1) * sizeof(wchar_t));
    if (!out || *bytes < need) return *bytes = need, fail(ERROR_INSUFFICIENT_BUFFER);
    return std::memcpy(out, wide.c_str(), need), *bytes = need - DWORD(sizeof(wchar_t)), TRUE;
}
BOOL WinHttpQueryDataAvailable(HINTERNET h, DWORD* ready) {
    Node& r = of(h);
    while (r.inbox.size() == r.taken && !r.over) step(r);
    *ready = DWORD(std::min<std::size_t>(r.inbox.size() - r.taken, 1u << 16));
    return *ready || r.result == CURLE_OK || fail(why(r.result));
}
BOOL WinHttpReadData(HINTERNET h, void* out, DWORD n, DWORD* done) {
    Node& r = of(h);
    for (*done = 0;;) {
        if (const std::size_t have = r.inbox.size() - r.taken) {
            *done = DWORD(std::min<std::size_t>(have, n)), std::memcpy(out, r.inbox.data() + r.taken, *done), r.taken += *done;
            if (r.paused && r.inbox.size() == r.taken) r.paused = false, curl_easy_pause(r.easy, CURLPAUSE_CONT);
            return TRUE;
        }
        if (r.over) return r.result == CURLE_OK || fail(why(r.result));
        step(r);
    }
}
BOOL ReadFile(HANDLE h, void* out, DWORD n, DWORD* done, OVERLAPPED* at) {
    return ReadFileAt(h, out, n, done, std::int64_t(ULONGLONG(at->OffsetHigh) << 32 | at->Offset));
}
