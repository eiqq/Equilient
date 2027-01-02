#pragma once
// 켜면 처음 뜨는 런처 화면 (MultiMC 의 첫 창처럼). 인스턴스를 고르고, 만들고, 고치고, 지운다. 그 옆에서 계정을 넣고, 고르고, 뺀다. 새 판도 여기서 받는다
// 인스턴스보다 위에 있는 것이라 어느 인스턴스의 설정, 팩, 언어도 닿지 않는다 (제작자). 언어도 따로 고른다: 영어(처음)와 한국어. 바닐라에는 없다 (공식 런처가 하던 일)
#include "accounts.h"
#include "addons/addons.h"
#include "instances.h"
#include "picture_file.h"
#include "update.h"
#include "widgets.h"

namespace mc {

struct LauncherSettings {  // 런처만의 설정 (.minecraft/launcher.json)
    int scale = 0;         // 화면 배율. 0 이면 윈도우의 배율에 맞춘다
    bool checkUpdates = true, korean = false;
    std::optional<bool> basics;  // 기본 애드온을 쓰는가 (addons.h 의 shelf). 비었으면 아직 정하지 않았다: 켠다 (제작자)
    void load(const std::filesystem::path& file);
    void save(const std::filesystem::path& file) const;
};

struct LauncherHooks {
    std::shared_ptr<Accounts> accounts;
    std::shared_ptr<Instances> instances;
    std::shared_ptr<LauncherSettings> settings;
    std::shared_ptr<update::Updater> updater;
    std::string client;                            // 마이크로소프트에 등록한 우리 앱의 번호. 비었으면 로그인 단추가 눌리지 않는다
    float display = 1;                             // 윈도우의 화면 배율 (150% 면 1.5)
    std::pair<int, int> desktop{};                 // 주 모니터의 크기
    std::function<void(const Instance&)> play;     // 고른 계정과 이 인스턴스로 게임을 새 창에 켠다. 켜지 못하면 예외
    std::function<void(const std::filesystem::path&)> folder;  // 탐색기로 연다
    std::function<void(const std::string& id, const Image& image)> texture;         // 이 이름으로 그릴 수 있게 올린다
    std::function<std::optional<std::filesystem::path>(Ask, const std::string& name)> chooseFile;  // 탐색기의 창에서 고른다 (picture_file.h)
    std::function<void(const std::filesystem::path& picked)> skin;  // 고른 계정의 스킨 화면을 연다 (skin_screen.h). picked: 돌아왔을 때 골라 둘 인스턴스
    std::shared_ptr<bool> busy;                    // 내보내거나 가져오는 중이다. 그동안 다른 까닭으로 화면을 바꾸지 않는다
    std::function<void(bool)> basics;              // 기본 애드온을 쓰거나 그만 쓴다
    std::function<void()> saveSettings, restart, quit;         // restart: 갈아 끼운 새 exe 로 다시 켠다
    std::function<void()> raise;                   // 브라우저에서 로그인을 마치면 창을 앞으로
    std::function<void(GuiGraphics&)> background;  // 로비의 파노라마
    std::optional<login::Why> failed;              // 저장해 둔 계정으로 들어가다가 안 된 까닭
    std::filesystem::path picked;                  // 골라 둘 인스턴스. 비었으면 마지막에 켠 것
};
std::unique_ptr<Screen> launcherScreen(ScreenHost&, LauncherHooks);
int launcherScale(const LauncherSettings&, float display, int w, int h);  // 런처의 화면들이 함께 쓰는 배율

}  // namespace mc
