#include "picture_screen.h"
#include "../../picture_file.h"
#include "../../widgets.h"

#include <algorithm>
#include <chrono>
#include <fstream>

namespace mc {
namespace {
// Imgur Preview 모드의 크게 보기와 같은 꼴: 왼쪽 위에 그 말, 왼쪽 아래에 크기, 아래에 단추 넷. 빈 곳을 누르면 닫힌다
struct PictureScreen : WidgetScreen {
    LinkPreviews& previews;
    LinkPreviews::Link link;
    Button *download = nullptr, *copy = nullptr;
    std::int64_t opened = now(), until = 0;  // until: 저장했다는 글을 치울 때
    std::string saved;
    PictureScreen(ScreenHost& h, LinkPreviews& p, LinkPreviews::Link l) : WidgetScreen(h), previews(p), link(std::move(l)) {}
    std::int64_t now() const { return host.millis ? host.millis() : 0; }
    static Component say(const char* text) { return Component::literal(text); }

    void save() {
        const auto* p = previews.large(link.key);
        if (!p) return;
        const auto starts = [&](std::initializer_list<int> magic) { return p->file.size() >= magic.size() && std::equal(magic.begin(), magic.end(), p->file.begin()); };
        const char* kind = starts({0xff, 0xd8}) ? ".jpg" : starts({0x89, 'P'}) ? ".png" : starts({'G', 'I', 'F'}) ? ".gif" : ".webp";
        const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        const std::filesystem::path to = previews.folder / ("picture_" + std::to_string(stamp) + kind);
        std::error_code error;
        std::filesystem::create_directories(previews.folder, error);
        std::ofstream out(to, std::ios::binary);
        const bool done = bool(out.write(reinterpret_cast<const char*>(p->file.data()), std::streamsize(p->file.size())).flush());
        saved = done ? to.u8string() : std::string(), download->message = say(done ? "Saved!" : "Failed"), until = now() + 5000;
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        const auto place = [&](int i) { return GuiRect{w / 2 - 172 + i * 88, h - 30, 80, 20}; };
        download = &add<Button>(place(0), say("Download"), [this] { save(); });
        copy = &add<Button>(place(1), say("Copy"), [this] {
            if (const auto* p = previews.large(link.key)) copy->message = say(copyPicture(p->image) ? "Copied!" : "Failed"), until = now() + 5000;
        });
        add<Button>(place(2), say("Open link"), [this] { if (host.link) host.link(link.url); });
        add<Button>(place(3), say("Close"), [this] { close(); });
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        const float alpha = std::min(1.f, float(now() - opened) / 200);
        const auto shade = [&](int most, std::uint32_t color) { return std::uint32_t(alpha * float(most)) << 24 | color; };
        g.fill(0, 0, width, height, shade(187, 0));
        if (until && now() > until) until = 0, saved.clear(), download->message = say("Download"), copy->message = say("Copy");
        const auto& large = previews.get("+" + link.key);  // 큰 것이 올 때까지는 썸네일을 보인다
        const bool ready = large.state == LinkPreviews::Preview::Ready;
        const auto& p = ready ? large : previews.get(link.key);
        if (p.state == LinkPreviews::Preview::Ready) {
            const float k = std::min({float(width - 80) / float(p.width), float(height - 120) / float(p.height), 1.f}) * (.95f + .05f * alpha);
            const int w = int(float(p.width) * k), h = int(float(p.height) * k), l = (width - w) / 2, t = (height - 40 - h) / 2;
            g.blit(p.texture, l, t, l + w, t + h, 0, 1, 0, 1, shade(255, 0xffffff));
            g.text(std::to_string(p.width) + "x" + std::to_string(p.height) + (large.state == LinkPreviews::Preview::Loading ? " (Loading...)" : ""), 6, height - 32, shade(255, 0xaaaaaa));
        } else g.centeredText(say(p.state == LinkPreviews::Preview::Loading ? "Loading..." : "Could not load the picture"), width / 2, height / 2, shade(255, 0xcccccc));
        g.text(link.text, 6, 6, shade(255, 0xaaaaaa));
        if (!saved.empty()) g.centeredText(say(saved.c_str()), width / 2, height - 42, shade(255, 0x88ff88));
        download->active = copy->active = ready;
        g.nextStratum();
        if (alpha >= 1) drawWidgets(g, x, y, partial);
    }
    bool pressed(const MousePress& e) override { return WidgetScreen::pressed(e) || (close(), true); }
    bool inGameUi() const override { return true; }
};
}  // namespace

std::unique_ptr<Screen> pictureScreen(ScreenHost& host, LinkPreviews& previews, LinkPreviews::Link link) { return std::make_unique<PictureScreen>(host, previews, std::move(link)); }

}  // namespace mc
