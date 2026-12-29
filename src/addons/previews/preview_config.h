#pragma once
#include "../../json.h"
#include <filesystem>

namespace mc {
struct Options;

struct PreviewConfig {
    enum Mode { POPUP, CHAT_EMBED, HOVER } displayMode = POPUP;
    enum Playback { CLICK, AUTO } youtubePlayMode = AUTO;
    enum Timeout { RETRY_ONCE, FAIL_IMMEDIATELY } timeoutBehavior = RETRY_ONCE;
    enum Direction { N, NE, E, SE, S, SW, W, NW } stackDirection = SE;
    enum Timing { ON_DETECT, ON_LOAD } soundTiming = ON_DETECT;
    int maxImages = 20, chatLines = 8, popupSize = 250, popupPosX = 75, popupPosY = 50, popupDuration = 30;
    int videoVolume = 50, loadTimeoutSeconds = 10, soundPitch = 150, fadeDuration = 300;
    int dashSpeed = 30, dashThickness = 1, dashAlpha = 200, dashLength = 5, dashGap = 5;
    bool youtubePreview = true, twitterPreview = true, previewEnabled = true, cacheEnabled = true, gifAsStatic = false;
    bool stackNewestFirst = true, spreadMode = false, spreadFromRight = false, soundEnabled = true, dashClockwise = true, firstRun = true;
    std::string soundId = "minecraft:entity.item.pickup", dashColor = "FFFFFF";
    std::vector<std::string> blockedUsers;

    struct Range {
        const char* name;
        int PreviewConfig::*field;
        int low, high, step;
        int snap(double value) const;
    };
    static const Range& range(int PreviewConfig::*field);
    static bool hex(std::string_view s);
    bool blocks(std::string_view text) const;
    void load(const std::filesystem::path& home, const Options& options);
    bool save() const;
    void reset();
private:
    std::filesystem::path path;
    Json original;
};

}  // namespace mc
