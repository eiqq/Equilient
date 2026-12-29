#include "previews.h"

namespace mc::addons {
namespace {
using S = Setting;
constexpr const char* kCategory = "key.category.equilient";
// 설정 linkPreviews: 0 끔, 1 가리킬 때, 2 채팅에 끼워 넣기, 3 팝업
bool shows(const Values& at) { return at("linkPreviews") >= 2; }
bool inChat(const Values& at) { return at("linkPreviews") == 2; }
bool popup(const Values& at) { return at("linkPreviews") == 3; }
}  // namespace

const Addon& previews() {
    static const Addon addon{"previews", {"Link previews", "링크 미리보기"}, {"Thumbnails and videos for YouTube, X and Imgur links in chat.", "채팅에 올라온 유튜브, X, Imgur 링크의 그림과 영상을 보여 줍니다."},
        {{"key.equilient.previews", kCategory, 45}, {"key.equilient.closePopup", kCategory, 0}},  // 처음에는 - 키 (Imgur Preview 모드처럼)
        {
            {"key.equilient.previews", "Link Previews On/Off", "링크 미리보기 켜기/끄기"},
            {"key.equilient.closePopup", "Close Link Popup", "링크 팝업 닫기"},
            {"options.equilient.previews", "Link Previews", "링크 미리보기"},
            {"options.equilient.linkPreviews", "Show previews", "보이는 방식"},
            {"options.equilient.linkPreviews.1", "On Hover", "가리킬 때"},
            {"options.equilient.linkPreviews.2", "In Chat", "채팅 안에"},
            {"options.equilient.linkPreviews.3", "Popup", "팝업"},
            {"options.equilient.linkPreviews.tooltip", "Thumbnails of YouTube, X and Imgur links in chat. They are downloaded from those sites, and FxTwitter looks up the ones on X.",
                "채팅에 올라온 유튜브, X, Imgur 링크의 그림을 보여 줍니다. 그림은 그 사이트에서 받고, X의 글은 FxTwitter로 찾습니다."},
            {"options.equilient.previewsKey", "Turn on/off key", "켜고 끄는 키"},
            {"options.equilient.closePopupKey", "Close popup key", "팝업 닫는 키"},
            {"options.equilient.previewSound", "Sound", "소리"},
            {"options.equilient.previewLines", "Picture height", "그림 높이"},
            {"options.equilient.popupSize", "Popup size", "팝업 크기"},
            {"options.equilient.popupX", "Popup X", "팝업 X"},
            {"options.equilient.popupY", "Popup Y", "팝업 Y"},
            {"options.equilient.popupTime", "Popup time", "팝업 시간"},
            {"options.equilient.videos", "YouTube Videos", "유튜브 영상"},
            {"options.equilient.videoAutoplay", "Play", "재생"},
            {"options.equilient.videoAutoplay.0", "When Clicked", "눌렀을 때"},
            {"options.equilient.videoAutoplay.1", "Automatically", "자동으로"},
            {"options.equilient.videoAutoplay.tooltip", "Videos play in YouTube's own player, inside the popup.", "영상은 팝업 안에서 유튜브의 플레이어로 재생됩니다."},
            {"options.equilient.videoVolume", "Volume", "음량"},
        },
        nullptr,
        [](const ChatPlace& at) -> std::unique_ptr<ChatGuest> { return std::make_unique<Previews>(at); },
        {
            {S::Header, "previews"},
            {S::Choice, "linkPreviews", 3, 0, 3},
            {S::KeyRow, "previewsKey", 0, 0, 0, 0, {"", ""}, "key.equilient.previews"},
            {S::Toggle, "previewSound", 1, 0, 1, 1, {"", ""}, nullptr, shows},
            {S::Slider, "previewLines", 8, 3, 16, 1, {" lines", "줄"}, nullptr, inChat},
            {S::Slider, "popupSize", 250, 100, 400, 10, {" px", " px"}, nullptr, popup},
            {S::Slider, "popupX", 75, 0, 100, 5, {"%", "%"}, nullptr, popup},
            {S::Slider, "popupY", 50, 0, 100, 5, {"%", "%"}, nullptr, popup},
            {S::Slider, "popupTime", 30, 3, 180, 1, {" s", "초"}, nullptr, popup},
            {S::KeyRow, "closePopupKey", 0, 0, 0, 0, {"", ""}, "key.equilient.closePopup", popup},
            {S::Header, "videos", 0, 0, 0, 0, {"", ""}, nullptr, popup},
            {S::Toggle, "videoAutoplay", 0, 0, 1, 1, {"", ""}, nullptr, popup},
            {S::Slider, "videoVolume", 50, 0, 100, 5, {"%", "%"}, nullptr, popup},
        },
        "equilient.linkPreviews:"};
    return addon;
}
static const Listed listed(previews());

}  // namespace mc::addons
