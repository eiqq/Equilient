#pragma once
// 리소스팩 내려받기, 모장 서버에 묻기 (윈도우에 들어 있는 WinHTTP)
#include "bytes.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>

namespace mc {

bool validHttpUrl(const std::string& url);
// 주소를 읽고 넘어가는 규칙은 자바의 HttpURLConnection 과 같다 (verify_http). 400 이상이거나 limit 보다 크면 예외. 다른 스레드에서 부른다
using HttpProgress = std::function<void(std::int64_t got, std::int64_t total)>;  // total 은 모르면 -1. 받는 스레드에서 부른다
using HttpAllow = bool (*)(std::string_view);  // 처음 주소와 옮겨 간 주소마다 확인한다
Bytes httpGet(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers, std::size_t limit = 250u << 20, const HttpProgress& progress = {}, HttpAllow allow = nullptr);
struct HttpReply { int status = 0; std::string body; };
struct WebFile {  // 본문 대신 보낼 파일의 한 토막
    std::shared_ptr<void> handle;  // 윈도우의 HANDLE
    std::uint64_t from = 0, size = 0;
    std::string path;
};
struct WebRequest {
    std::string url, body;
    std::vector<std::pair<std::string, std::string>> headers;
    bool post = false;
    std::string method;  // 비었으면 post 에 따라 POST 나 GET
    WebFile file;
    std::chrono::steady_clock::time_point until{};
};
struct WebReply {
    int status = 0;
    std::string body, type, location;
    std::vector<std::pair<std::string, std::string>> headers;  // 이름은 소문자
};
std::string webHost(std::string_view url);
std::string webRedirect(const std::string& url, const std::string& location);
WebReply httpWebAt(const WebRequest& request, int port);  // 검사: 0 이 아니면 암호 없이 127.0.0.1 의 이 포트로
WebReply httpWeb(const WebRequest& request);  // 한 번만 묻는다. 옮길 주소도 먼저 허락을 받아야 한다.
HttpReply httpAsk(const std::string& method, const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers);  // 본문 없이. 상태가 무엇이든 돌려준다
HttpReply httpPost(const std::string& url, const std::string& json);  // 닿지 못하면 예외. 다른 스레드에서 부른다
HttpReply httpSend(const std::string& method, const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers, const std::string& body);  // 상태가 무엇이든 돌려준다
inline std::atomic<int> httpRequests{0};  // 이 프로그램이 물은 수 (검사)
std::string sha1Hex(const Bytes& data);
std::string sha256Hex(const Bytes& data);
// 받은 것을 적는다. 다 적은 다음에 이름을 바꾸므로 반쪽 파일이 남지 않는다. 다른 창이 먼저 놓고 쓰는 중이면 그것으로 된다
void store(const std::filesystem::path& to, const void* data, std::size_t n);

}  // namespace mc
