#pragma once
#include "screen.h"

namespace mc {

class ToastManager {
public:
    enum class System : std::uint64_t {
        PackLoadFailure, PackCopyFailure, FileDropFailure, LowDiskSpace, UnsecureServerWarning,
        PeriodicNotification, NarratorToggle, ChunkLoadFailure, ChunkSaveFailure, PackDownload
    };
    enum class Icon { MovementKeys, Mouse, Tree, RecipeBook, WoodenPlanks, SocialInteractions, RightClick };

    // host가 더 오래 살아야 한다. 조합법은 containerPacket이 푼 것을 RecipeBook::notify로 받는다.
    explicit ToastManager(ScreenHost& host);
    ToastManager(const ToastManager&) = delete;
    ToastManager& operator=(const ToastManager&) = delete;
    bool handle(const Packet&, bool canValidateProfileKeys = true, bool hasServerData = true);
    void clear();  // 음악과 서버 진행도는 유지
    void reset();  // 접속 종료
    void inherit(ToastManager& lobby);  // 로비에 떠 있던 것을 이어 보인다. 바닐라에는 하나뿐이라 월드에 들어가도 남는다
    bool warned() const;  // 채팅 서명이 없는 서버라고 알렸다. 다른 서버로 넘어가도 한 번만

    // HUD를 숨겨도 update는 호출하고 draw만 생략한다. 대기열에서 올라오기 전에는 visible이 거짓이다.
    void update(std::int64_t millis);
    bool visible(bool pauseScreen = false) const;
    std::uint64_t revision() const;  // 같은 화면을 다시 쓸 때 비교
    void draw(GuiGraphics&, bool pauseScreen = false, const ItemContext* level = nullptr) const;  // 아이템 소유자는 없음

    void advancement(Component title, ItemStack icon = {}, int type = 0);  // task 0, challenge 1, goal 2
    void recipe(const ItemStack& station, const ItemStack& result);
    void tutorial(Icon, Component title, std::optional<Component> message = {}, bool progressBar = false, int durationMs = 0);
    void progress(Icon, float value);
    void hide(Icon);
    void socialInteractions();
    void hideSocialInteractions() { hide(Icon::SocialInteractions); }

    bool system(System, Component title, std::optional<Component> message = {}, bool replace = true);  // 애드온이 막았으면 거짓
    void hide(System);
    void unsecureServer();
    void lowDiskSpace();
    void packLoadFailure(std::optional<Component> message = {});
    void packCopyFailure(std::string path);
    void fileDropFailure(int count);
    struct Guest {  // 애드온의 알림 (hud.toast)
        std::weak_ptr<const void> owner;  // 이것이 없어지면 알림도 사라진다
        std::optional<Component> title, text;
        ItemStack item;
        std::string picture;  // 그림의 이름. 있으면 아이템 대신 그린다
        int millis = 5000;
    };
    bool room(const std::weak_ptr<const void>& owner) const;  // 같은 주인의 것이 너무 많이 기다리고 있으면 거짓
    bool guest(Guest toast);                                  // 자리(room)가 없으면 거짓
    System downloadToken();  // 여러 묶음이 동시에 올 수 있다
    void download(System token, int index, int count, std::int64_t bytes = -1, std::int64_t totalBytes = -1);
    void downloadFinished(System token, int failed, int count);

    // 재생된 파일의 ID (예: minecraft:music/game/...) 또는 번역 키. 정지하면 빈 문자열.
    void nowPlaying(std::string soundId, bool show = true);
    void musicOptionsChanged();
    void tickPause(std::int64_t millis);
    void drawNowPlaying(GuiGraphics&) const;  // menus::PauseOptions::nowPlaying
    void resourcesChanged();  // 글꼴·언어를 같은 주소에 다시 읽은 경우

private:
    struct Impl;
    std::shared_ptr<Impl> impl;
    void bindRecipes();
};

}  // namespace mc
