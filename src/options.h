#pragma once
// 사용자 설정. 이름과 뜻, 기본값은 바닐라 options.txt
#include "key_binds.h"
#include <array>
#include <functional>
#include <string>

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
    int linkPreviews = 0;          // 채팅의 링크 썸네일: 0 끔, 1 가리킬 때, 2 채팅에 끼워 넣기, 3 팝업
    int previewLines = 8;          // 채팅에 끼워 넣는 그림의 높이 (줄)
    bool videoAutoplay = false;    // 유튜브 링크가 올라오면 바로 재생한다. 아니면 누를 때
    int videoVolume = 50;
    int popupSize = 250, popupX = 75, popupY = 50, popupTime = 30;  // 팝업의 그림이 들 크기(픽셀), 가운데의 자리(%), 보이는 시간(초)
    bool previewSound = true;      // 링크가 올라오면 소리로 알린다
    bool backgroundForChatOnly = false, advancedItemTooltips = false, pauseOnLostFocus = false, allowServerListing = false;
    double mouseSensitivity = 0, mouseWheelSensitivity = 0, chatOpacity = 0, chatLineSpacing = 0, textBackgroundOpacity = 0;
    double chatHeightFocused = 0, chatHeightUnfocused = 0, chatDelay = 0, chatScale = 0, chatWidth = 0, notificationDisplayTime = 0;
    std::array<double, 11> soundVolumes{};  // SoundSource 순서

    Options();
    bool load(const std::string& path = "options.txt");
    bool save(const std::string& path = "options.txt") const;
    std::string get(const std::string& name) const;
    void set(const std::string& name, const std::string& value);
    void applyPreset(const std::string& name, bool anisotropyIssues = false, const std::function<void(const std::string&)>& changed = {});
private:
    std::vector<std::string> values, unknown;
    void assign(const std::string& name, const std::string& value);
};

}  // namespace mc
