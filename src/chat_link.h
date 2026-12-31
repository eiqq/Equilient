#pragma once
#include "commands.h"
#include "screen.h"

#include <deque>

namespace mc {

// 접속 하나에 하나. 화면을 바꿔도 초안과 읽음 창이 남아야 한다.
class ChatSession {
public:
    explicit ChatSession(ScreenHost& owner) : host(owner) {}
    Commands commands;
    std::string draft;
    std::deque<std::string> history;
    bool submit(std::string_view input, bool remember = true);
    bool submitTyped(std::string_view input);  // 초안과 기록을 건드리지 않고 채팅창의 글자 제한과 권한을 적용한다
    static bool signIn(std::string_view command);
    static std::string normalize(std::string_view input);
    bool receive(int packet, Reader body, bool shown = true);  // HudFeed에도 같은 패킷을 준다
    void runCommand(std::string command);  // 클릭으로 실행할 때는 권한·서명·파싱 오류를 먼저 확인
    using Signature = std::array<std::uint8_t, 256>;
    void processed(const Signature&, bool shown = true);
    void ignorePending(const Signature&);
    void acknowledge();
    std::function<void(std::string_view text, bool command)> sender;  // 있으면 보내는 일을 맡는다 (서명)
    std::function<std::int64_t()> timestamp, salt;  // 비우면 UTC 밀리초와 난수
    std::function<void(Component title, Component message, Component accept, std::function<void()> onAccept)> confirmCommand;
    void restoreHistory(std::deque<std::string> saved);
    std::function<void(const std::deque<std::string>&)> saveHistory;  // command_history.txt

private:
    ScreenHost& host;
    std::deque<std::string> savedCommands;
    struct Seen {
        Signature signature;
        std::uint8_t checksum = 0;
        bool shown = false, pending = false;
    };
    std::array<Seen, 20> seen{};
    int tail = 0, offset = 0;
    std::optional<Signature> last;
    std::vector<Signature> cache;
    void writeUpdate(Writer&);
    Signature unpack(Reader&) const;
    void playerChat(Reader&, bool shown);
};

// -1 은 처리하지 않음(Shift 삽입 뒤에도 클릭을 넘긴다), 0 은 처리함, 양수는 책의 쪽 번호(1부터).
inline bool clickable(const Style& s) { return bool(s.clickEvent); }
inline bool hoverable(const Style& s) { return bool(s.hoverEvent); }
inline bool insertable(const Style& s) { return s.clickEvent || s.insertion; }  // Shift 를 누른 채
int chatClick(ScreenHost&, const Style&, bool shift = false,
              const std::function<void(const std::string&, bool replace)>& insert = {}, ChatSession* chat = nullptr);
void chatHover(GuiGraphics&, const Style&, int x, int y, const ScreenHost& host);  // 아이템과 고급 설명까지 설정대로
void chatHover(GuiGraphics&, const Style&, int x, int y,
               const std::function<std::vector<StyledText>(const ItemStack&)>& item = {}, bool advanced = false);

}  // namespace mc
