#pragma once
#include "../chat_guest.h"
#include "../../gui.h"
#include "link_previews.h"
#include "../video_player.h"

namespace mc::addons {

const Addon& previews();

class Previews final : public ChatGuest {
public:
    using Link = LinkPreviews::Link;
    struct Video { std::string id; int start, volume; GuiRect box; };
    struct Popup {
        Link link;
        int slot = 0;
        std::int64_t born = 0, appeared = -1, until = 0;
        bool video = false, closing = false, failed = false;
        int x = 0, y = 0, width = 0, height = 0;
        float animX = 0, animY = 0, bar = 1;
        bool moved = false, positioned = false;
        GuiRect header, picture, close;
        int titleWidth = -1;
        StyledText title;
    };

    explicit Previews(ChatPlace at);
    bool settings(const Values&) override;
    bool keys(Options&, Hud&) override;
    bool frame(int scale, bool seen) override;
    Tail said(const Said&, bool fresh, int width, std::int64_t now) override;
    void row(GuiGraphics&, const HudInput&, Note&, const GuiRect&, int from, int to, float opacity) override;
    void beforeChat(GuiGraphics&, const HudInput&) override;
    void draw(GuiGraphics&, const HudInput&) override {}
    void chatOverlay(GuiGraphics&, int x, int y, int lines) override;
    void hover(GuiGraphics&, const Said&, int x, int y) override;
    void overlay(const Component&, Hud&) override;
    bool pressed(const MousePress&, Note*) override;
    bool dragged(double x, double y) override;
    bool scrolled(double x, double y, double amount) override;
    void released() override { grabbed = -1; }
    void cleared() override;
    void left() override { cleared(); pictures->clear(); }

    std::shared_ptr<LinkPreviews> pictures;
    PreviewConfig& config() const { return pictures->book->config; }
    const std::vector<Popup>& entries() const { return popups; }
    static GuiRect historyButton(int height, int lines, int labelWidth);
    std::optional<Video> video();
    void videoOver(const std::string& error = {});
    void close(bool oldest = false);
    void arrange(int width, int height);

private:
    struct Found : Note {
        Link link;
        std::int64_t arrived = 0, pictured = -1;
        bool embed = false;
        GuiRect visible;
    };
    ChatPlace at;
    std::vector<Popup> popups;
    std::vector<std::weak_ptr<Found>> waiting;
    std::map<std::string, std::shared_ptr<Found>> reserved;
    int slots = 0, grabbed = -1, marker = 0;
    std::pair<int, int> grip;
    GuiRect history;
    float spread = 1;
    PreviewConfig::Mode mode = PreviewConfig::POPUP;
    int lines = 0;
    std::int64_t clock = 0, lastTime = 0, videoSince = 0;
    std::string lastUrl, errorText;
    std::unique_ptr<VideoPlayer> player;
    bool guideChecked = false, visible = true;
    void guide(Hud&);
    void reserve(Hud&, const Link&);
    bool receive(const Link&, bool guideImage = false);
    void sound(PreviewConfig::Timing);
    void paint(GuiGraphics&, const HudInput&, Popup&);
    void play(Popup&);
    Popup* playing();
    void dismiss(Popup&);
    void limit(int count);
};
}  // namespace mc::addons
