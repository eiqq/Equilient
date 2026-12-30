#pragma once
// 채팅을 logs/latest.log 에 남길 줄들
#include "hud.h"

namespace mc {

// 첫 줄은 바닐라와 같다 (ChatComponent.logChatMessage). 바닐라는 글자만 적으므로, 누르는 글이 무엇을 여는지를 다음 줄들에 적는다 (2026-12-30 제작자)
//   [System] [CHAT] Click here
//   [CHAT LINK] Click here -> https://example.com
std::vector<std::string> chatLog(const Component& text, const std::optional<HudInput::Tag>& tag, const Language& language);

}  // namespace mc
