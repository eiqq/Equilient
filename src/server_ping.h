#pragma once
#include "server_list.h"

namespace mc {

struct ServerAddress {
    std::string host;
    std::uint16_t port = 25565;
};
std::optional<ServerAddress> parseServerAddress(std::string_view input);
// DNS는 작업 스레드에서만. 핸드셰이크에는 SRV 리다이렉트 전의 주소를 보낸다.
std::optional<ServerAddress> resolveServerAddress(const ServerAddress& address);

class ServerPing {
public:
    ServerPing() = default;
    ~ServerPing();
    ServerPing(const ServerPing&) = delete;
    ServerPing& operator=(const ServerPing&) = delete;
    void start(ServerData& server);
    bool poll(ServerList& servers, const std::function<void(int row, bool iconChanged)>& changed = {});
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
