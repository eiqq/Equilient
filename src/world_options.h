#pragma once
#include "screen.h"

namespace mc {

std::unique_ptr<Screen> worldOptions(ScreenHost&, std::function<void()> back);
// Play 단계에서 Game::handle 다음에 호출한다. 닫혀 있을 때도 로그인과 난이도를 기억한다.
bool worldOptionsPacket(ScreenHost&, Screen* open, const Packet&);
int worldDifficulty(ScreenHost&);  // 그때 기억한 것. 0 평화로움, 1 쉬움, 2 보통, 3 어려움

namespace world_options_detail {
struct Rule {
    const char* id;
    const char* category;
    bool integer;
    int initial, minimum, maximum;
};
extern const Rule rules[];
extern const int ruleCount, requestRules, gamemaster, normalDifficulty;
extern const char* const difficultyKeys[4];
std::optional<int> parseRule(const Rule&, std::string_view);

std::unique_ptr<Screen> gameRules(ScreenHost&, std::function<void()> back, std::function<void()> lost, bool keyboard);
bool gameRulesPacket(Screen*, const Packet&);
int gameRulesFocus(Screen*);
int screenFocus(Screen*);
}  // namespace world_options_detail
}  // namespace mc
