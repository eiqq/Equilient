#include "picture_screen.h"
#include "../../connection.h"
#include "../../picture_file.h"
#include "../../widgets.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>

namespace mc {
std::u32string previewTrim(Font& font, std::u32string text, int width, std::u32string dots) {
    const auto fits = [&](const std::u32string& value) { return font.width(StyledText{{{}, value}}) <= width; };
    if (fits(text)) return text;
    std::size_t lo = 0, hi = text.size();
    while (lo + 1 < hi) {
        const std::size_t mid = (lo + hi) / 2;
        if (fits(text.substr(0, mid) + dots)) lo = mid;
        else hi = mid;
    }
    return text.substr(0, lo) + dots;
}
void PictureView::scale(double amount, double x, double y) {
    const double next = std::clamp(zoom * std::pow(1.2, amount), 1., 8.);
    if (next <= 1.000001) { *this = {}; return; }
    panX = x + (panX - x) * next / zoom;
    panY = y + (panY - y) * next / zoom;
    zoom = next;
}
void PictureView::pan(double dx, double dy) {
    if (zoom > 1) panX = std::clamp(panX + dx, -32000., 32000.), panY = std::clamp(panY + dy, -32000., 32000.);
}
GuiRect PictureView::box(int width, int height, int w, int h, float alpha) const {
    if (w <= 0 || h <= 0) return {};
    const float fit = std::min({float(std::max(1, width - 80)) / float(w), float(std::max(1, height - 120)) / float(h), 1.f});
    const float factor = fit * (.95f + .05f * alpha) * float(zoom);
    const int dw = std::max(1, int(float(w) * factor)), dh = std::max(1, int(float(h) * factor));
    return {(width - dw) / 2 + std::clamp(int(std::round(panX)), -dw / 2, dw / 2),
            (height - 40 - dh) / 2 + std::clamp(int(std::round(panY)), -dh / 2, dh / 2), dw, dh};
}

namespace {
using namespace std::chrono;
using Preview = LinkPreviews::Preview;
std::string savePicture(const std::filesystem::path& folder, const LinkPreviews::Picture& p) {
    const auto stamp = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    const bool animated = p.frames.size() > 1;
    const char* ext = !animated ? ".png" : (*p.file)[0] == 'G' ? ".gif" : ".mp4";
    std::filesystem::create_directories(folder);
    const auto path = folder / ("imgur_" + std::to_string(stamp) + ext);
    if (animated) {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(p.file->data()), std::streamsize(p.file->size()));
        out.close();
        if (!out) return {};
    } else p.frames.front().save(path);
    return path.u8string();
}
struct PictureScreen : WidgetScreen {
    Pictures pictures;
    LinkPreviews::Link link;
    Back back;
    Button *download = nullptr, *copy = nullptr, *open = nullptr;
    PictureView view;
    GuiRect image;
    bool dragging = false, movedImage = false, saving = false, queued = false;
    std::future<std::string> work;
    std::int64_t opened = 0, until = 0;
    Component feedback;
    PictureScreen(ScreenHost& h, Pictures p, LinkPreviews::Link l, Back b)
        : WidgetScreen(h), pictures(std::move(p)), link(std::move(l)), back(std::move(b)), opened(now()) {
        pictures->get(link, opened, true, true);
    }
    std::int64_t now() const { return host.millis ? host.millis() : 0; }
    void done(std::string result) {
        const bool ok = !result.empty();
        until = now() + (!ok ? 2000 : saving ? 5000 : 3000);
        if (saving) {
            download->message = previewText(ok ? "status.saved" : "status.failed");
            feedback = Component::literal(std::move(result));
        } else feedback = previewText(ok ? "status.copied_clipboard" : "status.failed");
    }
    void action(bool save) {
        if (work.valid()) return;
        saving = save;
        const auto& p = pictures->get(link, now(), true);
        queued = p.state == Preview::Loading;
        feedback = previewText("status.loading"), until = now() + 10000;
        if (queued) return;
        const auto* thumb = pictures->lookup(link);
        auto source = p.picture ? p.picture : thumb ? thumb->picture : nullptr;
        if (!source) return done({});
        try {
            work = background([source, folder = pictures->folder, save, clipboard = pictures->clipboard] {
                if (save) return savePicture(folder, *source);
                const auto& frame = source->frames.front();
                return std::string((clipboard ? clipboard(frame) : copyPicture(frame)) ? "ok" : "");
            });
        } catch (const std::exception&) { done({}); }
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        const auto position = [&](int i) { return GuiRect{w / 2 - 172 + i * 88, h - 30, 80, 20}; };
        download = &add<Button>(position(0), previewText("button.download"), [this] { action(true); });
        copy = &add<Button>(position(1), previewText("button.copy_clipboard"), [this] { action(false); });
        open = &add<Button>(position(2), previewText("button.open_link"), [this] {
            if (host.browse) host.browse(link.url);
            else if (host.link) host.link(link.url);
        });
        add<Button>(position(3), previewText("button.close"), [this] { close(); });
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        const auto time = now();
        const float alpha = std::clamp(float(time - opened) / 200, 0.f, 1.f);
        const auto shade = [&](int most, std::uint32_t color) { return std::uint32_t(alpha * float(most)) << 24 | color; };
        g.fill(0, 0, width, height, shade(187, 0));
        if (work.valid() && work.wait_for(seconds(0)) == std::future_status::ready) {
            try { done(work.get()); } catch (const std::exception&) { done({}); }
        }
        if (until && time > until) until = 0, download->message = previewText("button.download");
        const auto& full = pictures->get(link, time, true);
        if (queued && full.state != Preview::Loading) action(saving);
        const bool ready = full.state == Preview::Ready;
        const auto* thumb = pictures->lookup(link);
        if (alpha > 0 && (ready || (thumb && thumb->state == Preview::Ready))) {
            const auto& p = pictures->visible(link, time, ready);
            image = view.box(width, height, p.width, p.height, alpha);
            g.enableScissor(0, 0, width, std::max(1, height - 36));
            g.blit(p.texture, image.x, image.y, image.right(), image.bottom(), 0, 1, 0, 1, shade(255, 0xffffff));
            g.disableScissor();
            auto label = Component::literal(std::to_string(p.width) + "x" + std::to_string(p.height));
            if (full.state == Preview::Loading) label.extra = {Component::literal(" ("), previewText("status.loading"), Component::literal(")")};
            g.text(label, 6, height - 32, shade(255, 0xaaaaaa));
        } else g.centeredText(previewText(full.status()), width / 2, height / 2, shade(255, full.failed() ? 0xff5555 : 0xcccccc));
        g.text(link.text, 6, 6, shade(255, 0xaaaaaa));
        if (time < until) g.centeredText(feedback, width / 2, height - 42, shade(255, 0x88ff88));
        download->visible = copy->visible = open->visible = alpha >= 1;
        g.nextStratum();
        drawWidgets(g, x, y, partial);
    }
    bool pressed(const MousePress& e) override {
        if (now() - opened < 200 || WidgetScreen::pressed(e)) return true;
        if (view.zoom > 1 && e.button == 1 && e.x >= image.x && e.x < image.right() && e.y >= image.y && e.y < image.bottom())
            dragging = true, movedImage = false;
        else close();
        return true;
    }
    bool dragged(const MousePress& e, double dx, double dy) override {
        if (!dragging) return WidgetScreen::dragged(e, dx, dy);
        view.pan(dx, dy), movedImage = true;
        return true;
    }
    bool released(const MousePress& e) override {
        if (!std::exchange(dragging, false)) return WidgetScreen::released(e);
        if (!movedImage) close();
        return true;
    }
    bool scrolled(double x, double y, double, double amount) override {
        view.scale(amount, x - width / 2, y - (height - 40) / 2);
        return true;
    }
    bool key(const KeyPress& e) override {
        if (e.key == 6 && e.mods.control()) return action(false), true;
        if (e.key == 39 || e.key == 98) return view = {}, true;
        if (e.key == 45 || e.key == 86 || e.key == 46 || e.key == 87) return view.scale(e.key == 45 || e.key == 86 ? -1 : 1, 0, 0), true;
        if (view.zoom > 1 && e.key >= 79 && e.key <= 82) {
            view.pan(e.key == 79 ? 16 : e.key == 80 ? -16 : 0, e.key == 81 ? 16 : e.key == 82 ? -16 : 0);
            return true;
        }
        return WidgetScreen::key(e);
    }
    void close() override { if (back) back(); else WidgetScreen::close(); }
    bool inGameUi() const override { return true; }
};
}  // namespace
std::unique_ptr<Screen> pictureScreen(ScreenHost& host, Pictures p, LinkPreviews::Link link, Back back) {
    return std::make_unique<PictureScreen>(host, std::move(p), std::move(link), std::move(back));
}
}  // namespace mc
