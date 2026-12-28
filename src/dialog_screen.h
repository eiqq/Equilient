#pragma once
#include "screen.h"

namespace mc {

class Commands;

// 접속마다 새로 둔다. UPDATE_TAGS의 순서는 Registries가 보관하지 않는다.
struct DialogOptions {
    struct Link { Component label; std::string url; };
    std::vector<Link> links;
    std::string bugReport;
    bool configuration = false;
    std::function<bool()> configuring;
    std::function<void(int, const Writer&)> sendConfiguration;
    std::map<std::string, std::vector<int>> tags;
    bool keyboard = false;
    const Commands* commands = nullptr;  // ChatSession::commands
    std::function<void(const std::string&)> suggestCommand;
    std::function<void(Screen&, const std::string&)> insertText;
    std::function<void(const Component&)> disconnectWithReason;
    bool advancedTooltips = false;
};

// 이름(String)과 본문(Compound)을 모두 받는다. previous는 닫을 때 돌아갈 화면이다.
std::unique_ptr<Screen> dialogScreen(ScreenHost&, const Nbt&, DialogOptions = {}, std::unique_ptr<Screen> previous = {});
// SHOW_DIALOG, CLEAR_DIALOG, SERVER_LINKS, UPDATE_TAGS. 가려지는 화면은 closed()를 호출한 뒤 보관한다.
std::unique_ptr<Screen> dialogPacket(ScreenHost&, std::unique_ptr<Screen> active, State phase, const Packet&, DialogOptions&);
bool waitingForDialog(const Screen&);
std::optional<std::pair<Component, Nbt>> pauseDialog(const Registries&, const DialogOptions&);

}  // namespace mc
