#pragma once
// 리소스팩 내려받기, 모장 서버에 묻기 (윈도우에 들어 있는 WinHTTP)
#include "bytes.h"

#include <functional>

namespace mc {

bool validHttpUrl(const std::string& url);
// 200 이 아니거나 limit 보다 크면 예외. 다른 스레드에서 부른다
using HttpProgress = std::function<void(std::int64_t got, std::int64_t total)>;  // total 은 모르면 -1. 받는 스레드에서 부른다
Bytes httpGet(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers, std::size_t limit = 250u << 20, const HttpProgress& progress = {});
struct HttpReply { int status = 0; std::string body; };
HttpReply httpAsk(const std::string& method, const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers);  // 본문 없이. 상태가 무엇이든 돌려준다
HttpReply httpPost(const std::string& url, const std::string& json);  // 닿지 못하면 예외. 다른 스레드에서 부른다
HttpReply httpSend(const std::string& method, const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers, const std::string& body);  // 상태가 무엇이든 돌려준다
std::string sha1Hex(const Bytes& data);
std::string sha256Hex(const Bytes& data);

}  // namespace mc
