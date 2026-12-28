#pragma once
// 서버와의 TCP 연결: 패킷 자르기, 압축, 암호화
#include "crypto.h"

#include <atomic>
#include <chrono>
#include <future>
#include <thread>

namespace mc {

// 접속을 취소해도 메인 스레드가 DNS나 HTTP 완료를 기다리지 않게 한다. 작업에는 소유한 값만 넘긴다.
template<class F> auto background(F work) {
    std::packaged_task<std::invoke_result_t<F>()> task(std::move(work));
    auto result = task.get_future();
    std::thread(std::move(task)).detach();
    return result;
}

struct Packet {
    int id = 0;
    Bytes body;
};

struct ConnectionClosed : std::runtime_error {
    using std::runtime_error::runtime_error;
};

Uuid offlineUuid(std::string_view name);  // 바닐라 UUIDUtil.createOfflinePlayerUUID

class Connection {
public:
    Connection(const std::string& host, std::uint16_t port, const std::atomic<bool>* cancelled = nullptr);
    ~Connection();
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    void send(int id, const Writer& body = {});
    bool receive(Packet& out, int timeoutMs);  // 시간 안에 온 것이 없으면 false, 끊기면 ConnectionClosed
    void setCompression(int bytes) { threshold = bytes; }
    std::int64_t takeReceivedBytes() { const auto n = receivedBytes; receivedBytes = 0; return n; }
    bool timedOut() const { return std::chrono::steady_clock::now() - heard > std::chrono::seconds(30); }
    void encrypt(const Bytes& secret);  // 이다음에 오가는 것부터 모두 암호로 (Connection.setEncryptionKey)

private:
    std::uintptr_t sock;
    std::chrono::steady_clock::time_point heard{};
    int threshold = -1;  // 음수면 압축 안 함
    Bytes in;            // 받았지만 아직 자르지 않은 바이트 (암호는 풀려 있다)
    std::unique_ptr<StreamCipher> sealing, opening;
    std::size_t at = 0;
    std::int64_t receivedBytes = 0;

    bool parse(Packet& out);
};

}  // namespace mc
