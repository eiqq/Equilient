#pragma once
#include "component.h"
#include "image.h"
#include <memory>

namespace mc {

class ServerList;
struct ServerData {
    enum class Pack { Enabled, Disabled, Prompt };
    enum class State { Initial, Pinging, Unreachable, Incompatible, Successful };

    std::string name, ip;
    Pack pack = Pack::Prompt;
    Bytes icon;
    int acceptedCodeOfConduct = 0;
    bool lan = false;

    State state = State::Initial;
    Component motd, status, version;
    std::vector<Component> playerList;
    std::string contact;  // ServerStatus.contact(26.4). 바닐라 클라이언트도 받기만 하고 어디에도 쓰지 않는다
    int protocol, online = -1, maximum = -1;
    std::int64_t ping = 0;

    ServerData(std::string name = {}, std::string ip = {}, bool lan = false);
    void acceptCodeOfConduct(std::string_view text);
    bool hasAcceptedCodeOfConduct(std::string_view text) const;
    void update(Reader r);  // SERVER_DATA
    bool saveSingle(const std::filesystem::path& file) const;
    std::optional<Image> decodeIcon() const;
    std::string iconTexture() const;
    const char* pingSprite(int row, std::int64_t millis) const;
    Component pingTooltip() const;

private:
    friend class ServerPing;
    std::weak_ptr<ServerList> source;  // 접속할 때 뜬 사본의 변경을 원래 목록에도 반영한다
    std::uint64_t request = 0;  // 순서를 바꾸거나 같은 주소가 여러 번 있어도 답을 찾는다
    static std::optional<Bytes> decodeBase64(std::string_view encoded);
    friend class ServerList;
};

class ServerList : public std::enable_shared_from_this<ServerList> {
public:
    std::vector<ServerData> visible, hidden;
    bool load(const std::filesystem::path& file = "servers.dat");
    bool save() const;
    ServerData* find(std::string_view ip);
    ServerData* unhide(std::string_view ip);
    ServerData& add(ServerData data, bool hiddenServer = false);
    bool swap(int a, int b);  // 순서를 바꿀 때 바로 저장

private:
    std::filesystem::path path = "servers.dat";
};

}  // namespace mc
