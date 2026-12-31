#pragma once
// 창과 전체 화면을 옵션에 맞춘다. F11, 비디오 설정, 애드온의 window 가 모두 여기를 거치므로 어디서 바꿔도 똑같이 저장되고 설정 화면에도 보인다
#include "addons/addon_api.h"
#include "options.h"
#include "window.h"

#include <map>

namespace mc {

class Display final : public addons::WindowHost {
public:
    Display(Window& window, Options& options, std::function<void()> save);  // 켤 때의 모양까지 맞춘다. 창을 보인 다음에 만든다
    ~Display() override { now = nullptr; }
    void toggle();                                    // F11
    void entered();                                   // 로비에서 월드에 들어갔다. 애드온이 정해 둔 모양이 있으면 다음 프레임에 한 번 맞춘다
    void changed(const std::string& option);          // 설정 화면에서 바꿨다. 바로 화면에 옮긴다
    std::function<void(const std::string&)> follow;   // 전체 화면이 아닌 설정을 옮기는 일. 본체가 정해 둔다
    void frame();                                     // 프레임마다 한 번. 애드온이 시킨 것을 여기서 한다: 그리는 도중에 설정이 바뀌지 않고, 창이 자리를 잡기까지 기다리는 것을 애드온의 시간에 넣지 않는다
    std::string title(std::string usual) const { return habit.title.empty() ? usual : habit.title; }

    // addons::WindowHost
    Mode mode() const override;
    void mode(Mode next) override;
    void start(const std::string& addon, When when, std::optional<Mode> mode) override;
    std::vector<Monitor> monitors() const override { return window.monitors(); }
    std::string monitor() const override;
    bool monitor(const std::string& id) override;
    void habits(const Habits& next) override;
    std::pair<int, int> size() const override { return window.size(); }
    void flash() override { window.flash(); }
    void option(const std::string& name, const std::string& value) override { wanted[name] = value; }

private:
    void apply();
    bool settle(When when);                           // 켜진 애드온들이 그때로 정해 둔 모양을 옵션에 옮긴다. 정해 둔 것이 없으면 거짓
    Window& window;
    Options& options;
    const std::function<void()> save;
    bool moved = false;                         // 애드온이 전체 화면이나 모니터를 바꿨다
    std::map<std::string, std::string> wanted;  // 애드온이 바꾼 설정
    Habits habit;
};

}  // namespace mc
