#pragma once
#include "link_previews.h"
#include "../../screen.h"

namespace mc {
std::unique_ptr<Screen> pictureScreen(ScreenHost& host, LinkPreviews& previews, LinkPreviews::Link link);  // 채팅의 썸네일을 크게 본다 (바닐라에는 없다)
}
