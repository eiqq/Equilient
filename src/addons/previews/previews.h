#pragma once
// 링크 미리보기 애드온: 채팅에 올라온 유튜브, X, Imgur 링크의 그림과 영상 (바닐라에는 없다)
//   previews.cpp 이름, 글, 키, 설정 · previews_view.cpp 그리고 누르는 것 · link_previews 받는 것 · video_player 영상 · picture_screen 크게 보기
#include "../chat_guest.h"
#include "../../gui.h"
#include "link_previews.h"
#include "video_player.h"

#include <set>

namespace mc::addons {

const Addon& previews();

class Previews final : public ChatGuest {
public:
    using Link = LinkPreviews::Link;
    struct Shown { int mode = 0, lines = 8, size = 250, x = 75, y = 50, seconds = 30; bool sound = true, autoplay = false; int volume = 50; };  // mode: 0 끔, 1 가리킬 때, 2 채팅 안에, 3 팝업
    struct Video { std::string id; int start, volume; GuiRect box; };  // start: 초

    explicit Previews(ChatPlace at);
    bool settings(const Values& at) override;
    bool show(const Shown& o);
    bool keys(Options& options, Hud& hud) override;
    bool frame(int scale, bool seen) override;
    Tail said(const Said& m, bool fresh, int width, std::int64_t now) override;
    void row(GuiGraphics& g, const HudInput& in, Note& note, const GuiRect& area, int from, int to, float opacity) override;
    void draw(GuiGraphics& g, const HudInput& in) override;
    void hover(GuiGraphics& g, const Said& m, int x, int y) override;
    bool pressed(const MousePress& e, Note* on) override;
    bool dragged(double x, double y) override;               // 머리줄을 잡은 채 움직인다
    void released() override { grabbed.reset(); }
    void cleared() override { popups.clear(); }

    LinkPreviews pictures;
    bool click(double x, double y, Link& open);              // 팝업을 눌렀으면 참. 그림을 눌렀으면 open 을 채운다
    bool play(const Link& link);                             // 유튜브면 팝업에서 재생한다. 한 번에 하나. 재생할 수 없는 것이면 거짓
    std::optional<Video> video();                            // 지금 재생할 유튜브 영상과 자리
    void videoOver(bool failed);                             // 끝났거나 못 띄웠다. 썸네일로 돌아간다
    void close();                                            // 가장 새 팝업부터

private:
    struct Found : Note {                                    // 말에서 찾은 링크. 한 번만 찾는다
        Link link;
        std::int64_t arrived = 0, pictured = 0;              // 채팅 안에 자리를 둔 때와 그림이 나온 때 (밀리초)
    };
    struct Popup {
        Link link;
        int slot = 0;                                        // 온 차례. 그만큼 비스듬히 어긋나게 쌓인다
        std::int64_t born = 0, appeared = 0, until = 0;
        bool video = false;                                  // 재생 중
        int x = 0, y = 0;                                    // 가운데
        std::optional<std::pair<int, int>> moved;            // 끌어 옮긴 가운데
        GuiRect frame, picture, close;                       // 마지막으로 그린 자리
        std::u32string title;
        int room = -1;                                       // title 을 줄인 너비
    };
    ChatPlace at;
    std::vector<Popup> popups;                               // 온 차례대로. 뒤의 것이 위에 그려진다
    int slots = 0;
    std::optional<int> grabbed;                              // 잡고 있는 팝업의 slot
    std::pair<int, int> grip;                                // 잡은 자리에서 가운데까지
    std::set<std::string> unplayable;                        // 퍼가기를 막아 둔 영상
    Shown shown;
    int previewed = 3;                                       // 키로 끈 것을 다시 켤 때의 방식. 처음에는 팝업
    std::int64_t clock = 0;                                  // 마지막으로 그린 때
    std::unique_ptr<VideoPlayer> player;                     // 재생하는 동안만 있다
    std::string playingId;
    static Found& find(const Said& m);
    void add(const Link& link);
    Popup* playing();
    void dismiss(Popup& p);
};

}  // namespace mc::addons
