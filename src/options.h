#pragma once
// 사용자 설정. 이름과 뜻, 기본값은 바닐라 options.txt
#include "key_binds.h"
#include <array>
#include <functional>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <string_view>

namespace mc {

struct Options {
    int renderDistance = 12, biomeBlendRadius = 2, mipmapLevels = 4, weatherRadius = 10, cloudRange = 128, menuBackgroundBlurriness = 5, guiScale = 0;
    int screenScale = 0;  // 떠 있는 화면이 정한 배율 (Screen::scale). 0 이면 guiScale 대로. 적어 두지 않는다
    int maxAnisotropyBit = 2, textureFiltering = 0;  // 0 없음, 1 RGSS, 2 이방성
    int prioritizeChunkUpdates = 0;
    float fov = 70, gamma = 0.5f, glintStrength = 0.75f, glintSpeed = 0.5f, chunkSectionFadeInTime = 0.75f, entityDistanceScaling = 1;
    float screenEffectScale = 1, fovEffectScale = 1, darknessEffectScale = 1, damageTiltStrength = 1;
    enum class Clouds { Off, Fast, Fancy } clouds = Clouds::Fancy;
    bool ao = true, cutoutLeaves = true, bobView = true, entityShadows = true, vignette = true, hideLightningFlash = false;
    bool improvedFog = true;  // 26.4 부터: 멀어진 땅이 안개색 대신 뒤의 하늘(과 구름)에 녹아든다. 26.3 에서는 보지 않는다

    int anisotropy() const { return textureFiltering == 2 ? 1 << maxAnisotropyBit : 1; }

    KeyBinds keys;
    std::vector<std::string> resourcePacks, incompatibleResourcePacks;
    std::string lang, lastServer, fullscreenResolution;
    bool hideSplashTexts = false, hideServerAddress = false, skipMultiplayerWarning = false, joinedFirstServer = false;
    double panoramaScrollSpeed = 1;
    int modelParts = 0;
    int simulationDistance = 0, debugGuiScale = 0, maxFps = 0, particles = 0, chatVisibility = 0, attackIndicator = 0, sprintWindow = 0;
    bool enableVsync = false, fullscreen = false, exclusiveFullscreen = false, forceUnicodeFont = false, japaneseGlyphVariants = false;
    bool improvedTransparency = false, reducedDebugInfo = false, showSubtitles = false, directionalAudio = false;
    bool autoJump = false, rotateWithMinecart = false, operatorItemsTab = false, autoSuggestions = false;
    bool chatColors = false, chatLinks = false, chatLinksPrompt = false, onlyShowSecureChat = false, saveChatDrafts = false;
    bool invertXMouse = false, invertYMouse = false, discreteMouseScroll = false, highContrast = false, highContrastBlockOutline = false;
    bool smoothCamera = false;  // 실행 중에만 바뀐다
    // 바닐라에 없는 것
    bool moreChatHistory = false;  // 채팅을 100줄 대신 16384줄까지 둔다
    int zoomStrength = 4;          // 줌 키를 누르면 처음에 당기는 배율
    std::map<std::string, int, std::less<>> extras;  // 켠 애드온들의 설정 (addons/addon_api.h 의 Setting)
    int extra(std::string_view id) const { const auto it = extras.find(id); return it == extras.end() ? 0 : it->second; }
    std::map<std::string, std::string, std::less<>> extraText;
    std::set<std::string> unread;  // 비밀 설정의 파일이 있는데 읽지 못한 애드온. 새로 적은 것이 없으면 덮어쓰지 않는다
    static bool validText(std::string_view value, int most);
    bool backgroundForChatOnly = false, advancedItemTooltips = false, pauseOnLostFocus = false, allowServerListing = false;
    double mouseSensitivity = 0, mouseWheelSensitivity = 0, chatOpacity = 0, chatLineSpacing = 0, textBackgroundOpacity = 0;
    double chatHeightFocused = 0, chatHeightUnfocused = 0, chatDelay = 0, chatScale = 0, chatWidth = 0, notificationDisplayTime = 0;
    std::array<double, 11> soundVolumes{};  // SoundSource 순서

    Options();
    bool load(const std::string& path = "options.txt");
    bool save(const std::string& path = "options.txt") const;
    std::string get(const std::string& name) const;
    static std::vector<std::string> names();  // 아는 것 모두
    struct Range { double least = 0, most = 0; std::vector<std::string> choices; };  // choices: 글로 된 것이 가질 수 있는 값 (options.txt 의 모양)
    static std::optional<Range> range(const std::string& name);  // 켜고 끄는 것이면 없다
    static std::optional<std::string> valid(const std::string& name, const std::string& value);  // 게임이 받는 값이면 options.txt 에 적히는 모양. 범위 밖이면 없다 (set 은 그럴 때 처음 값으로 되돌린다)
    void set(const std::string& name, const std::string& value);
    // 세션 하나만의 설정 (tabs.h). 그 세션이 앞에 있는 동안 빌려 쓰고, 파일에는 늘 원래 값을 적는다. 그동안 플레이어가 그 설정을 바꾸면 그 세션의 것이 바뀐다
    using Own = std::vector<std::pair<std::string, std::string>>;  // 이름과 options.txt 의 모양. 같은 이름은 한 번만
    void lend(Own own);
    Own giveBack();                                                // 빌려 쓰던 값을 돌려주고 원래대로. 빌린 것이 없으면 빈 것
    static std::string packList(const std::vector<std::string>& ids);  // resourcePacks 의 모양
    void applyPreset(const std::string& name, bool anisotropyIssues = false, const std::function<void(const std::string&)>& changed = {});
private:
    Own lent;  // 빌려 쓰는 동안: 이름과 원래 값
    void trade(Own& with);
    std::vector<std::string> values, unknown;
    void assign(const std::string& name, const std::string& value);
};

}  // namespace mc
