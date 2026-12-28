#include "picture_screen.h"
#include "widgets.h"

#include <algorithm>

namespace mc {
namespace {
struct PictureScreen : WidgetScreen {
    LinkPreviews& previews;
    LinkPreviews::Link link;
    PictureScreen(ScreenHost& h, LinkPreviews& p, LinkPreviews::Link l) : WidgetScreen(h), previews(p), link(std::move(l)) {}
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        add<Button>({w / 2 - 154, h - 26, 150, 20}, Component::translatable("chat.link.open"), [this] { if (host.link) host.link(link.url); });
        add<Button>({w / 2 + 4, h - 26, 150, 20}, Component::translatable("gui.done"), [this] { close(); });
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        g.fill(0, 0, width, height, 0xc0101010);
        const auto& large = previews.get("+" + link.key);  // 큰 것이 올 때까지는 썸네일을 늘려 둔다
        const auto& p = large.state == LinkPreviews::Preview::Ready ? large : previews.get(link.key);
        if (p.state == LinkPreviews::Preview::Ready) {
            const float k = std::min(float(width - 20) / float(p.width), float(height - 46) / float(p.height));
            const int w = int(float(p.width) * k), h = int(float(p.height) * k), l = (width - w) / 2, t = 10 + (height - 46 - h) / 2;
            g.blit(p.texture, l, t, l + w, t + h, 0, 1, 0, 1);
        }
        g.nextStratum();
        drawWidgets(g, x, y, partial);
    }
    bool inGameUi() const override { return true; }
};
}  // namespace

std::unique_ptr<Screen> pictureScreen(ScreenHost& host, LinkPreviews& previews, LinkPreviews::Link link) { return std::make_unique<PictureScreen>(host, previews, std::move(link)); }

}  // namespace mc
