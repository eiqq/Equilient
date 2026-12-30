#pragma once
// 창에 띄우지 않은 화면을 그림으로 받는다: 윈도우의 Composition 에 그리게 하고 GraphicsCapture 로 읽는다. 윈도우 10 1903 부터.
// 만든 스레드에서만 쓰고, 그 스레드는 메시지를 돌려야 한다 (video_player.cpp 의 일하는 스레드)
#include "../image.h"

#include <memory>

struct IUnknown;

namespace mc {

class OffscreenView {
public:
    OffscreenView(int width, int height);  // 안 되면 예외
    ~OffscreenView();
    OffscreenView(const OffscreenView&) = delete;
    IUnknown* target() const;              // 여기에 그리게 한다 (ICoreWebView2CompositionController::put_RootVisualTarget)
    bool poll(Image& out);                 // 지난번 뒤로 바뀌었으면 out 에 담고 참

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace mc
