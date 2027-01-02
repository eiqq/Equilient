// 작은 기본 애드온 둘. 속은 본체에 있고(play.cpp 의 줌, hud 의 chatLimit) 여기에는 이름과 키와 설정만 있다
// 처음에는 늘 있는 옵션이었다. 켠 적이 없는 사람에게는 바닐라에 없는 것이 아예 보이지 않게 애드온으로 뺐다 (2027-01-02 제작자)
#include "../addons.h"

namespace mc::addons {
namespace {

const Addon zoom{"zoom-key", {"Zoom", "줌"}, {"Hold a key to zoom in. Choose the key in the game's options.", "키를 누르는 동안 당겨 봅니다. 키는 게임의 옵션에서 정합니다."},
    {{"key.equilient.zoom", "key.category.equilient", 0}},
    {{"key.equilient.zoom", "Zoom (hold)", "줌 (누르고 있기)"}, {"options.equilient.zooming", "Zoom", "줌"}, {"options.equilient.zoomKey", "Zoom key", "줌 키"}, {"options.equilient.zoom", "Zoom strength", "줌 배율"},
     {"options.equilient.zoom.tooltip", "How far the key zooms in. Scroll while holding it to change this for the moment.", "키를 눌렀을 때 확대하는 배율입니다. 누른 채로 휠을 돌리면 그동안만 바뀝니다."}},
    nullptr, nullptr,
    {{Setting::Header, "zooming"}, {Setting::KeyRow, "zoomKey", 0, 0, 0, 0, {"", ""}, "key.equilient.zoom"}, {Setting::Slider, "zoom", 4, 2, 10, 1, {"x", "x"}}},
    "key_key.equilient.zoom:"};
const Addon chat{"chat-history", {"Longer chat history", "긴 채팅 기록"}, {"Keeps 16,384 lines of chat instead of 100.", "채팅을 100줄이 아니라 16,384줄까지 남겨 둡니다."}, {}, {}, nullptr, nullptr, {}, "equilient.moreChatHistory:"};
const Listed first(zoom), second(chat);

}  // namespace
}  // namespace mc::addons
