#pragma once
#include "server_list.h"

namespace mc {

struct ServerAddress {
    std::string host;
    std::uint16_t port = 25565;
    std::vector<std::pair<std::string, std::string>> properties;  // 26.4 부터: 주소 뒤에 붙인 ?이름=값&이름=값 (QueryProperties)
    std::string name;  // resolveServerAddress 의 답에만: 숫자로 풀기 전의 이름. DNS 가 다른 곳(SRV)을 가리켰으면 그곳
};
std::optional<ServerAddress> parseServerAddress(std::string_view input);
std::string asciiHost(std::string_view host);  // ServerAddress.getHost: 한글 도메인을 xn--... 로. 쓸 수 없는 이름이면 빈 글
// DNS는 작업 스레드에서만.
std::optional<ServerAddress> resolveServerAddress(const ServerAddress& address);
// 첫 인사(INTENTION)에 적을 주소. 26.3 까지는 SRV 로 옮겨지기 전의 것, 26.4 부터는 옮겨진 곳에 원래 것을 붙인다 (ServerConnectionDetails.remoteConnection)
ServerAddress introduction(const ServerAddress& asked, const ServerAddress& resolved);

class ServerPing {
public:
    ServerPing() = default;
    ~ServerPing();
    ServerPing(const ServerPing&) = delete;
    ServerPing& operator=(const ServerPing&) = delete;
    void start(ServerData& server);
    bool poll(ServerList& servers, const std::function<void(int row, bool iconChanged)>& changed = {}, bool persist = true);
    void cancel();

private:
    struct Queue;
    std::shared_ptr<Queue> queue;
};

class LanDiscovery {
public:
    std::vector<ServerData> servers;
    LanDiscovery() = default;
    ~LanDiscovery();
    LanDiscovery(const LanDiscovery&) = delete;
    LanDiscovery& operator=(const LanDiscovery&) = delete;
    bool start();
    bool poll();
    void stop();
    bool announce(std::string_view sender, std::string_view data);

private:
    std::uintptr_t socketHandle = ~std::uintptr_t(0);
};

}  // namespace mc
