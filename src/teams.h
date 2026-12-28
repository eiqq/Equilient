#pragma once

#include "scoreboard.h"

namespace mc {
class Game;
struct Entity;

namespace teams {

// 클라이언트에서는 밀리는 쪽이 내 플레이어일 때만 검사한다.
bool pushableBy(const Scoreboard::Team* source, const Scoreboard::Team* target, bool local, bool pushable, bool spectator);
const Scoreboard::Team* teamOf(const Game& game, const Entity& entity);
bool pushesPlayer(const Game& game, const Entity& source);  // PlayerControl::pushers에서 겹침을 확인한 뒤

}  // namespace teams
}  // namespace mc
