#pragma once
#include "gui.h"

namespace mc {
class LoadingOverlay {
public:
    explicit LoadingOverlay(bool fadeIn = false) : fadeIn_(fadeIn) {}
    static void registerLogo(Textures&, const Pack& vanilla);
    bool visible(std::int64_t millis) const { return active_ && (MC < 260400 || finish_ < 0 || millis - finish_ < 2000); }  // 26.4 는 그리기 전에 걷는다 (update)
    bool covers(std::int64_t millis) const { return !fadeIn_ || (start_ >= 0 && millis - start_ >= 500); }  // 뒤가 더는 비치지 않는다
    // true가 된 그 틱에 완료 처리를 하고 아래 화면을 다시 배치한다.
    bool tick(std::int64_t millis, bool finished);
    // 화면이 없거나 가려진 동안은 자막만 넘긴다.
    enum class Below { Screen, ScreenAtOrigin, Subtitles };
    using Background = std::function<void(GuiGraphics&, Below)>;
    void draw(GuiGraphics&, std::int64_t millis, float progress, bool monochrome, const Background& below = {}, float ticks = 1);  // ticks: 지난 프레임부터 흐른 틱 (26.4)
    // 첫 로딩은 사각형 대신 렌더패스의 배경색을 바꾼다.
    std::optional<std::uint32_t> clearColor() const { return clear_; }
    float progress() const { return progress_; }
private:
    bool fadeIn_, active_ = true;
    std::int64_t start_ = -1, finish_ = -1;
    float progress_ = 0;
    std::optional<std::uint32_t> clear_;
};
}  // namespace mc
