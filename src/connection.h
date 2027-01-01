#pragma once
// 서버와의 TCP 연결: 패킷 자르기, 압축, 암호화
#include "crypto.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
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
    std::chrono::steady_clock::time_point at{};  // 다 받은 때
    std::shared_ptr<void> ready;                 // 받는 스레드가 미리 풀어 둔 것 (startReading 의 prepare)
};

struct ConnectionClosed : std::runtime_error {
    explicit ConnectionClosed(bool broken = false) : std::runtime_error(broken ? "Internal Exception: java.net.SocketException: Connection reset" : "closed"), reset(broken) {}
    bool reset;  // 닫은 것이 아니라 끊어 버렸다 (RST)
};

Uuid offlineUuid(std::string_view name);  // 바닐라 UUIDUtil.createOfflinePlayerUUID

class Connection {
public:
    Connection(const std::string& host, std::uint16_t port, const std::atomic<bool>* cancelled = nullptr);
    Connection() : sock(~std::uintptr_t(0)) {}  // 서버 없이 (다시 보기). 보내는 것은 모두 버린다
    ~Connection();
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    void send(int id, const Writer& body = {});  // 여러 스레드에서 불러도 된다
    bool receive(Packet& out, int timeoutMs);  // 시간 안에 온 것이 없으면 false, 끊기면 ConnectionClosed
    // 로그인이 끝나면(압축과 암호가 더는 바뀌지 않을 때) 부른다. 그때부터 받기, 암호와 압축 풀기, prepare 를 따로 도는 스레드가 한다 (바닐라의 Netty 스레드)
    void startReading(std::function<void(Packet&)> prepare);
    void setCompression(int bytes) { packing = unpacking = bytes; }
    std::int64_t takeReceivedBytes() { return receivedBytes.exchange(0); }
    bool timedOut() const { return std::chrono::steady_clock::now() - heard.load() > std::chrono::seconds(30); }
    static inline std::atomic<int> opened{0};  // 이 프로그램이 이은 수 (검사)
    std::atomic<int> outgoing = 0;
    int incoming = 0;                   // 오간 패킷의 수. 묶음은 하나로 센다. F3 이 가져가며 비운다
    void encrypt(const Bytes& secret);  // 이다음에 오가는 것부터 모두 암호로 (Connection.setEncryptionKey)
    // 26.4 부터는 받는 쪽과 보내는 쪽을 따로 켠다 (setInboundEncryptionKey, setupInboundCompression 들)
    void unseal(const Bytes& key, const Bytes& vector);
    void seal(const Bytes& key, const Bytes& vector) { sealing = std::make_unique<StreamCipher>(key, vector, true); }
    void unpack(int bytes) { unpacking = bytes; }
    void pack(int bytes) { packing = bytes; }

private:
    std::uintptr_t sock;
    std::atomic<std::chrono::steady_clock::time_point> heard{};
    int packing = -1, unpacking = -1;  // 보낼 때와 받을 때의 압축. 음수면 안 한다
    Bytes in;            // 받았지만 아직 자르지 않은 바이트 (암호는 풀려 있다)
    std::unique_ptr<StreamCipher> sealing, opening;
    std::mutex sending;
    std::size_t at = 0;
    std::atomic<std::int64_t> receivedBytes = 0;

    std::thread reader;
    std::mutex lock;  // 아래의 것을 지킨다
    std::condition_variable arrived, room;
    std::deque<Packet> queue;
    std::size_t waiting = 0;  // 줄에 선 바이트
    std::exception_ptr failure;
    bool closing = false;

    bool parse(Packet& out);
    bool read(Packet& out, int timeoutMs);
};

}  // namespace mc
