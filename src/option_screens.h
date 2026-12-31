#pragma once
#include "screen.h"
#include "image.h"
#include "json.h"

namespace mc {

enum class OptionPage { Main, Video, Sound, Controls, Mouse, KeyBinds, Chat, Skin, Language, Accessibility, Online, Packs, Font, Equilient };

struct OptionHooks {
    std::function<void()> back, save, reload, openFolder, credits;
    std::function<void(GuiGraphics&, float)> panorama;
    bool inGame = false, textFiltering = false, minecartImprovements = false;
    bool extras = false;  // 바닐라에 없는 옵션도 보인다
    int maxScale = 0, maxDistance = 32;  // 바닐라 1GB 미만은 16
    std::string startupBackend;
    bool vulkanOnly = false;             // OpenGL 로는 그리지 않는다. 그 설정을 잠가 둔다 (바닐라와 견주는 검사에서는 거짓)
    std::vector<std::string> audioDevices;
    struct VideoMode { int width, height, bits; std::string refreshRate, id; };
    std::vector<VideoMode> videoModes;
    std::function<void(const std::string&)> changed; // 설정을 바꾼 직후, options.txt의 키
    std::filesystem::path directory = "resourcepacks";
    std::function<void(std::string)> copyFailed;  // 끌어다 놓은 팩을 그 폴더에 베끼지 못했다
    // 기본 팩의 pack.mcmeta와 pack.png는 Resources의 이름공간 밖에 있다.
    std::shared_ptr<Pack> basePack;
    std::vector<std::shared_ptr<Pack>> enabledPacks;  // 언어 메타데이터, 낮은 우선순위부터
    std::function<std::vector<std::shared_ptr<Pack>>()> serverPacks;  // 지금 서버가 준 팩, 낮은 우선순위부터. 고르기 화면의 맨 위에 붙어 있다
    std::function<std::string(const std::string& id, const Image&)> packIcon;
};

std::string packCompatibility(const Json& pack);  // pack.mcmeta 의 "pack". 맞으면 빈 것, 아니면 old, new, unknown
Writer optionClientInformation(const Options&, bool textFiltering = false);
std::unique_ptr<Screen> optionScreen(ScreenHost&, OptionPage page = OptionPage::Main, OptionHooks hooks = {});
std::vector<std::array<std::string, 3>> languageList(const std::shared_ptr<Pack>& basePack, const std::vector<std::shared_ptr<Pack>>& enabledPacks);  // 고를 수 있는 언어: 코드, 이름, 지역

}  // namespace mc
