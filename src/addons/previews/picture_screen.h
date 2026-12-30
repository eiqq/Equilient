#pragma once
#include "link_previews.h"
#include "../../screen.h"

namespace mc {
struct PictureView {
    double zoom = 1, panX = 0, panY = 0;
    void scale(double amount, double x, double y);
    void pan(double dx, double dy);
    GuiRect box(int width, int height, int w, int h, float alpha) const;
};

inline Component previewText(const std::string& id) { return Component::translatable("imgurpreview." + id); }
std::u32string previewTrim(Font&, std::u32string text, int width, std::u32string dots = {});
using Pictures = std::shared_ptr<LinkPreviews>;
using Back = std::function<void()>;
struct OptionHooks;
void openPreviewConfig(ScreenHost&, const std::filesystem::path& home, Back back, const OptionHooks* = nullptr);
std::unique_ptr<Screen> pictureScreen(ScreenHost&, Pictures, LinkPreviews::Link, Back back = {});
std::unique_ptr<Screen> historyScreen(ScreenHost&, Pictures, std::string query = {}, double scroll = 0);
}  // namespace mc
