#include "loading_overlay.h"
#include <algorithm>
#include <cmath>

namespace mc {
namespace {
constexpr auto logo = "minecraft:textures/gui/title/mojangstudios.png";
}
void LoadingOverlay::registerLogo(Textures& textures, const Pack& vanilla) {
    auto data = vanilla.read("assets/minecraft/textures/gui/title/mojangstudios.png");
    auto image = data ? Image::decode(data->data(), data->size()) : std::nullopt;
    if (!image) throw std::runtime_error(logo);
    textures.add(logo, *image, {true, true, false, false});
}

bool LoadingOverlay::tick(std::int64_t millis, bool finished) {
    if (!finished || finish_ >= 0 || (fadeIn_ && (start_ < 0 || millis - start_ < 1000))) return false;
    finish_ = millis;
    return true;
}

void LoadingOverlay::draw(GuiGraphics& g, std::int64_t millis, float progress, bool monochrome, const Background& below, float ticks) {
    if (!active_) return;
    if (fadeIn_ && start_ < 0) start_ = millis;
    if constexpr (MC >= 260400) {  // update: 막대는 흐른 시간만큼 따라가고, 다 걷혔으면 그리지 않는다
        progress_ = std::clamp(progress_ + (1.f - float(std::pow(double(.85f), double(ticks)))) * (progress - progress_), 0.f, 1.f);
        if (!visible(millis)) { active_ = false; return; }
    }
    const int w = g.width(), h = g.height();
    const float in = start_ < 0 ? -1.f : float(millis - start_) / 500.f;
    const float out = finish_ < 0 ? -1.f : float(millis - finish_) / 1000.f;
    const std::uint32_t rgb = monochrome ? 0 : 0xef323d;
    float alpha = 1;
    clear_.reset();
    if (out >= 1 || fadeIn_) {
        if (below) below(g, out >= 1 ? Below::ScreenAtOrigin : in < 1 ? Below::Screen : Below::Subtitles);
        alpha = out >= 1 ? 1 - std::clamp(out - 1, 0.f, 1.f) : std::clamp(in, 0.f, 1.f);
        auto bg = std::uint32_t(out >= 1 ? std::ceil(alpha * 255.f) : std::ceil(std::clamp(double(in), .15, 1.) * 255.));
        g.nextStratum();
        g.fill(0, 0, w, h, rgb | (bg << 24));
    } else clear_ = 0xff000000 | rgb;
    const double height = std::min(w * .75, double(h)) * .25;
    const int x = w / 2, y = h / 2 - int(height * .5), half = int(height * 2);
    auto white = 0xffffff | (std::uint32_t(alpha * 255) << 24);
    // 그림의 위아래 절반을 좌우로 잇는다. 가운데 틈을 막는 텍셀 오프셋.
    g.blit(logo, x - half, y, x, y + int(height), -.0625f / 120, 119.9375f / 120, 0, .5f, white, "mojang_logo");
    g.blit(logo, x, y, x + half, y + int(height), .0625f / 120, 120.0625f / 120, .5f, 1, white, "mojang_logo");
    if constexpr (MC < 260400) progress_ = std::clamp(progress_ * .95f + progress * (1.f - .95f), 0.f, 1.f);
    if (out < 1) {
        int top = int(h * .8325) - 5, left = x - half, right = x + half;
        int width = int(std::ceil((half * 2 - 2) * progress_));
        white = 0xffffff | (std::uint32_t(std::round((1 - std::max(0.f, out)) * 255)) << 24);
        g.fill(left + 2, top + 2, left + width, top + 8, white);
        g.fill(left + 1, top, right - 1, top + 1, white);
        g.fill(left + 1, top + 10, right - 1, top + 9, white);
        g.fill(left, top, left + 1, top + 10, white);
        g.fill(right, top, right - 1, top + 10, white);
    }
    if (out >= 2) active_ = false;
}
}  // namespace mc
