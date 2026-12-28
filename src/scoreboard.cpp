#include "scoreboard.h"

#include "gen/packet_ids.h"
#include "pack.h"

#include <algorithm>

namespace mc {

// 점수에 지정한 서식이 목표 서식보다 우선이다. 기본 글자색은 그리는 곳마다 다르다.
std::optional<Component> Scoreboard::Score::formatted(const Objective& objective) const {
    const Nbt& format = numberFormat ? numberFormat : objective.numberFormat;
    if (!format) return std::nullopt;
    const std::string type = fullId(format.string("type"));
    if (type == "minecraft:blank") return Component::literal("");
    if (type == "minecraft:fixed") {
        if (const Nbt* fixed = format.find("value")) return Component::fromNbt(*fixed);
        return std::nullopt;
    }
    Nbt styled = format;
    styled.fields.erase(std::remove_if(styled.fields.begin(), styled.fields.end(), [](const auto& f) { return f.first == "type"; }), styled.fields.end());
    Nbt text;
    text.type = Nbt::String, text.text = std::to_string(value);
    styled.fields.emplace_back("text", std::move(text));
    return Component::fromNbt(styled);
}

std::optional<Component> Scoreboard::belowName(const std::string& member) const {
    const auto& id = slots[2];
    if (id.empty()) return std::nullopt;
    const auto all = scores.find(id);
    if (all == scores.end()) return std::nullopt;
    const auto score = all->second.find(member);
    const auto objective = objectives.find(id);
    if (score == all->second.end() || objective == objectives.end()) return std::nullopt;
    auto number = score->second.formatted(objective->second);
    Component line = Component::literal("");
    line.extra.reserve(3);
    line.extra.push_back(number ? std::move(*number) : Component::literal(std::to_string(score->second.value)));
    line.extra.push_back(Component::literal(" "));
    line.extra.push_back(Component::fromNbt(objective->second.displayName));
    return line;
}

bool Scoreboard::handle(int id, Reader r, const Registries& reg) {
    namespace in = packets::play_in;
    if (id == in::SET_OBJECTIVE || id == in::SET_DISPLAY_OBJECTIVE || id == in::SET_SCORE || id == in::RESET_SCORE || id == in::SET_PLAYER_TEAM) changes = ++made;
    switch (id) {
        case in::SET_OBJECTIVE: {
            auto p = packet::SetObjective::read(r, reg);
            if (p.method != p.Add && !objectives.count(p.name)) return true;
            if (p.name == slots[2]) revision++;
            if (p.method == p.Remove) {
                objectives.erase(p.name);
                scores.erase(p.name);
                for (auto& s : slots) if (s == p.name) s.clear();
            } else if (p.method == p.Add || p.method == p.Change) {
                objectives[p.name] = {std::move(p.displayName), std::move(p.numberFormat), p.renderType};
            }
            return true;
        }
        case in::SET_DISPLAY_OBJECTIVE: {
            const auto p = packet::SetDisplayObjective::read(r, reg);
            if (p.slot >= 0 && p.slot < int(slots.size())) {
                auto& slot = slots[std::size_t(p.slot)];
                if (objectives.count(p.objective)) slot = p.objective;
                else slot.clear();
            }
            if (p.slot == 2) revision++;
            return true;
        }
        case in::SET_SCORE: {
            auto p = packet::SetScore::read(r, reg);
            if (!objectives.count(p.objective)) return true;
            if (p.objective == slots[2]) revision++;
            scores[p.objective][p.owner] = {p.score, std::move(p.display), std::move(p.numberFormat)};
            return true;
        }
        case in::RESET_SCORE: {
            const auto p = packet::ResetScore::read(r, reg);
            if (!slots[2].empty()) revision++;
            for (auto& [objective, all] : scores) if (!p.objective || *p.objective == objective) all.erase(p.owner);
            return true;
        }
        case in::SET_PLAYER_TEAM: {
            auto p = packet::SetPlayerTeam::read(r, reg);
            using P = packet::SetPlayerTeam;
            if (p.method != P::Add && !teams.count(p.name)) return true;
            revision++;
            if (p.method == P::Remove) {
                if (const auto it = teams.find(p.name); it != teams.end()) {
                    for (const std::string& name : it->second.members) teamOfMember.erase(name);
                    teams.erase(it);
                }
                return true;
            }
            Team& t = teams[p.name];
            if (p.parameters) {
                auto& a = *p.parameters;
                t.displayName = std::move(a.displayName), t.prefix = std::move(a.prefix), t.suffix = std::move(a.suffix);
                t.nameTags = a.nameTagVisibility, t.collision = a.collisionRule, t.color = a.color, t.seeInvisible = (a.options & 2) != 0;
            }
            for (auto& name : p.players) {
                if (p.method == P::Leave) {
                    if (t.members.erase(name)) teamOfMember.erase(name);
                    continue;
                }
                if (const std::string* before = teamName(name)) teams[*before].members.erase(name);  // 한 팀에만 든다
                teamOfMember[name] = p.name;
                t.members.insert(std::move(name));
            }
            return true;
        }
        default: return false;
    }
}

const Scoreboard::Team* Scoreboard::teamOf(const std::string& member) const {
    const std::string* name = teamName(member);
    const auto it = name ? teams.find(*name) : teams.end();
    return it == teams.end() ? nullptr : &it->second;
}

const std::string* Scoreboard::teamName(const std::string& member) const {
    const auto it = teamOfMember.find(member);
    return it == teamOfMember.end() ? nullptr : &it->second;
}

Component Scoreboard::decorate(const Team* team, Component name) {
    if (!team) return name;
    Component out = Component::literal("");
    if (team->prefix) out.extra.push_back(Component::fromNbt(team->prefix));
    out.extra.push_back(std::move(name));
    if (team->suffix) out.extra.push_back(Component::fromNbt(team->suffix));
    if (team->color) out.style.color = rgb(*team->color);
    return out;
}

std::uint32_t Scoreboard::rgb(int c) {
    if (c == 6) return 0xFFAA00;  // 금색만 규칙에서 벗어난다
    const std::uint32_t base = c & 8 ? 0x55 : 0;
    return (base + (c & 4 ? 0xAA : 0)) << 16 | (base + (c & 2 ? 0xAA : 0)) << 8 | (base + (c & 1 ? 0xAA : 0));
}

}  // namespace mc
