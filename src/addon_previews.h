#pragma once
// 링크 미리보기 애드온: 채팅에 올라온 유튜브, X, Imgur 링크의 그림과 영상
// 받는 것은 link_previews, 그리는 것은 hud_previews, 영상은 video_player. 여기에는 이름과 글과 키와 설정이 있다
#include "addon_api.h"

namespace mc::addons {
const Addon& previews();
}
