#pragma once
// 팀과 점수판 (Scoreboard, PlayerTeam, Objective)
#include "component.h"
#include "entity_packets.h"

#include <array>
#include <set>
#include <unordered_map>

namespace mc {

class Scoreboard {
public:
    struct Team {
        Nbt displayName, prefix, suffix;
        int nameTags = 0, collision = 0;  // 0 언제나, 1 안 함, 2 다른 팀에게 숨김, 3 우리 팀에게 숨김
        std::optional<int> color;         // 0 검정 ~ 15 하양
        bool seeInvisible = false;
        std::set<std::string> members;    // 플레이어 이름이나 엔티티 UUID
    };
    struct Objective { Nbt displayName, numberFormat; int renderType = 0; };
    struct Score {
        int value = 0;
        Nbt display, numberFormat;
        std::optional<Component> formatted(const Objective& objective) const;
    };

    std::map<std::string, Team> teams;
    std::map<std::string, Objective> objectives;
    std::map<std::string, std::map<std::string, Score>> scores;  // [목표][주인]
    int changes = ++made;                                        // 무엇이든 바뀔 때마다 달라진다
    static inline int made = 0;
    int revision = 0;                                            // 이름표에 보이는 것(팀, 이름 아래 점수)이 바뀔 때마다 커진다. 옆 점수판은 세지 않는다
    std::array<std::string, 19> slots;                           // 0 접속자 목록, 1 옆, 2 이름 아래, 3+팀 색

    bool handle(int packet, Reader r, const Registries& registries);  // 점수판 패킷이 아니면 거짓
    const Team* teamOf(const std::string& member) const;
    std::optional<Component> belowName(const std::string& member) const;
    const std::string* teamName(const std::string& member) const;  // 없으면 nullptr
    static Component decorate(const Team* team, Component name);      // PlayerTeam.formatNameForTeam
    static std::uint32_t rgb(int color);                              // TeamColor

private:
    std::unordered_map<std::string, std::string> teamOfMember;  // 이름 -> 팀
};

}  // namespace mc
