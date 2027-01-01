#pragma once
// 서버 접속의 진행: 로그인 -> 설정 -> 게임. 바닐라 Client*PacketListenerImpl 이 보내는 응답을 같은 순서로 보낸다.
#include "connection.h"
#include "crypto_exchange.h"
#include "version.h"
#include "nbt.h"

#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <optional>
#include <set>

namespace mc {

enum class State { Login, Configuration, Play, Tick, Own };  // 캡처 파일에 적는 번호이기도 하다 (dev/tools/oracle/Decode.java). Tick 은 캡처에만 있고, 그때 한 틱이 흘렀다는 표시다. Own 은 녹화에만 있다 (recording.h)

struct Disconnected : std::runtime_error {  // 서버가 내보냈거나 들어가지 못했다
    using std::runtime_error::runtime_error;
    enum Format { Plain, LoginJson, Auth } format = Plain;
    Disconnected(const std::string& what, Format kind) : std::runtime_error(what), format(kind) {}
    Disconnected(const std::string& what, Nbt text) : std::runtime_error(what), reason(std::move(text)) {}
    Nbt reason;  // 서버가 보낸 글 (Component 의 NBT). 없으면 우리 쪽 사유다
};

struct ServerTarget {  // 서버가 다른 서버로 가라고 했을 때 (ClientboundTransferPacket)
    std::string host;
    std::uint16_t port = 25565;
    std::vector<std::pair<std::string, std::string>> properties;  // 26.4 부터: 그 서버에 전할 것
    std::string name() const {
        const std::string at = host.find(':') == host.npos ? host : "[" + host + "]";  // IPv6
        return port == 25565 ? at : at + ":" + std::to_string(port);
    }
};

struct Account {  // 정품 런처가 준 것. token 이 비어 있으면 오프라인으로 들어간다. token 은 어디에도 적지 않는다
    std::string name;
    std::optional<Uuid> id;
    std::string token;
};

class Session {
public:
    static inline std::string brand = "vanilla";  // 서버와 F3 에 알리는 이름. 나눠 주는 판만 APP_BRAND 로 바꾼다. 개발 판은 바닐라와 견줘야 해서 그대로 둔다
    std::string clientBrand = brand;
    static Writer brandPayload(const std::string& name) { return Writer().utf("minecraft:brand").utf(name); }
    struct PackPush { Uuid id{}; std::string url, hash; bool required = false; };
    using Cookies = std::map<std::string, Bytes>;
    enum PackReply { Loaded, Declined, FailedDownload, Accepted, Downloaded, InvalidUrl, FailedReload, Discarded };  // ServerboundResourcePackPacket.Action

    // transferred: 다른 서버가 보내서 왔다. 그때는 받아 둔 쿠키도 들고 온다
    Session(Connection& connection, const std::string& host, std::uint16_t port, Account account, bool transferred = false, Cookies cookies = {});
    std::function<void(State, const Packet&)> onPacket;  // 받은 것 전부. 답을 보내기 전에 부른다
    std::function<void(Packet&)> prepare;                // 받는 스레드가 줄에 세우기 전에 부른다. 로그인이 끝나기 전에 넣어 둔다
    std::function<void()> onTick;                        // 월드에서 한 틱을 끝낼 때
    std::function<Writer()> information;                 // 언어와 시야 거리 (optionClientInformation). 없으면 기본값
    std::function<void(const PackPush&)> onPack;         // 없으면 거절한다. 받은 쪽이 replyPack 으로 답한다
    void replyPack(const Uuid& id, PackReply reply);
    std::function<void(const std::string& text)> onConduct;  // 서버의 행동 강령. 없으면 그냥 받아들인다. 받아들였으면 acceptConduct
    void acceptConduct();
    std::optional<ServerTarget> transfer;                // 이리로 옮겨 가야 한다
    Cookies cookies;                                     // 서버가 맡긴 것

    void run(std::chrono::seconds howLong);  // 20틱으로 돌며 가만히 머문다. 끊기면 예외
    bool poll(int timeoutMs = 0);            // 온 패킷 하나를(묶음이면 묶음째) 처리한다. 없으면 거짓
    void feed(const Packet& p) { handle(p); }  // 다시 보기: 받은 것 대신 녹화에서
    void tickConnection();
    void tick(bool standStill = true);       // 한 틱의 끝. 직접 움직임을 보내는 쪽은 standStill 을 끈다

    State state = State::Login;
    int handling = -1;
    std::map<std::string, std::string> reportDetails;
    const char* loginStatus = "connect.connecting";
    bool lan = false;
    bool playerLoaded = false;
    std::function<void()> readPose, afterTeleport;
    std::function<Writer()> selectPacks;
    std::function<bool()> ready;  // 발밑 구역을 그릴 수 있게 됐나. 없으면 청크가 온 것으로 친다. 처음 참이 될 때 서버에 알린다
    bool chunksArriving() const { return chunksStarting; }
    bool riding = false;  // 무언가에 타고 있다. 순간이동 패킷에 답은 하되 자리는 바꾸지 않는다
    double x = 0, y = 0, z = 0;
    float yRot = -180, xRot = 0;
    std::set<std::pair<int, int>> chunks;
    std::map<std::pair<State, int>, int> received;  // (상태, 번호) -> 개수

    static std::string_view packetName(State state, int id);  // 모르는 번호면 빈 문자열

private:
    using Clock = std::chrono::steady_clock;

    Connection& net;
    Account account;
    std::future<std::string> joining;  // 세션 서버의 답. 빈 글자면 됐다
    Writer keyPacket;
    Bytes secret;
#if MC >= 260400
    SessionKeys keys;        // 켜라는 말이 올 때까지 들고 있는 열쇠와 압축의 문턱
    int compression = -1;
    void applyOptions(int options, int answer);
#endif
    bool inWorld = false, chunksStarting = false, seenConduct = false;
    Clock::time_point loadDeadline{};

    // LocalPlayer.sendPosition 의 기억
    double xLast = 0, yLast = 0, zLast = 0;
    float yRotLast = 0, xRotLast = 0;
    int positionReminder = 0;

    // ChunkBatchSizeCalculator
    double nanosPerChunk = 2000000.0;
    int oldSamplesWeight = 1;
    Clock::time_point batchStart = Clock::now(), arrived{};  // arrived: 지금 처리하는 패킷을 받은 때
    bool bundling = false;
    std::vector<Packet> bundle;  // bundle_delimiter 사이의 것은 다 모아 한꺼번에 처리한다 (사이에 틱이나 화면이 끼면 안 된다)

    void handle(const Packet& packet);
    void handleLogin(int id, Reader r);
    void authorize(Reader& r);
    std::function<void(Packet&)> reading();
    void handleConfiguration(int id, Reader r);
    void handlePlay(int id, Reader r);
    void pushPack(Reader r);
    void enterConfiguration();
    void sendPosition();
    void cookie(int packet, Reader& r);
    void storeCookie(Reader& r);
    void moveTo(Reader& r);
};

}  // namespace mc
