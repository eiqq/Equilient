#include "interaction.h"

#include <algorithm>
#include <charconv>

namespace mc {
namespace {

std::string_view prop(std::string_view all, std::string_view key) {
    while (!all.empty()) {
        const auto end = all.find(',');
        const auto pair = all.substr(0, end);
        const auto eq = pair.find('=');
        if (eq != pair.npos && pair.substr(0, eq) == key) return pair.substr(eq + 1);
        if (end == all.npos) break;
        all.remove_prefix(end + 1);
    }
    return {};
}

std::string canonical(std::string_view current, std::string_view requested) {
    if (current.empty() || requested.empty()) return {};
    if (current.front() < '0' || current.front() > '9') return std::string(requested);
    // IntegerProperty 는 문자열로 받은 +01 도 정수 1로 읽는다.
    if (requested.front() == '+') {
        requested.remove_prefix(1);
        if (requested.empty() || requested.front() == '-') return {};
    }
    int number = 0;
    const auto end = requested.data() + requested.size();
    const auto r = std::from_chars(requested.data(), end, number);
    return r.ec == std::errc{} && r.ptr == end ? std::to_string(number) : std::string{};
}

int rankOf(std::string_view key, std::string_view value, int state) {
    // boolean 과 Direction 은 상태 번호 순서와 compareTo 순서가 다르다.
    if (value == "true" || value == "false") return value == "true" ? 1 : 0;
    if (key == "facing" || key == "vertical_direction") {
        for (int i = 0; i < 6; i++) if (value == wire::enumName("Direction", i)) return i;
    }
    return state;
}

bool containsTag(const Nbt& expected, const Nbt& actual) {
    if (expected.type != actual.type) return false;
    if (expected.type == Nbt::Compound) {
        for (const auto& [key, child] : expected.fields) {
            const auto* field = actual.find(key);
            if (!field || !containsTag(child, *field)) return false;
        }
        return true;
    }
    if (expected.type == Nbt::List) {
        if (expected.list.empty()) return actual.list.empty();
        if (actual.list.size() < expected.list.size()) return false;
        for (const auto& want : expected.list)
            if (std::none_of(actual.list.begin(), actual.list.end(), [&](const Nbt& v) { return containsTag(want, v); })) return false;
        return true;
    }
    return expected.integer == actual.integer && expected.real == actual.real && expected.text == actual.text && expected.numbers == actual.numbers;
}

bool blockTag(const Game& game, BlockPos pos, const Nbt& expected) {
    const auto* entity = game.world.blockEntity(pos);
    if (!entity) return false;
    // 청크 전송 시 빠진 위치와 종류는 saveWithFullMetadata 에 다시 붙는다.
    Nbt actual = entity->data, field;
    actual.type = Nbt::Compound;
    field.type = Nbt::Int;
    field.integer = pos.x, actual.fields.emplace_back("x", field);
    field.integer = pos.y, actual.fields.emplace_back("y", field);
    field.integer = pos.z, actual.fields.emplace_back("z", field);
    field.type = Nbt::String, field.integer = 0;
    field.text = game.registries.name("minecraft:block_entity_type", entity->type);
    actual.fields.emplace_back("id", std::move(field));
    if (expected.type != Nbt::String) return containsTag(expected, actual);
    try { return containsTag(parseSnbt(expected.text), actual); }
    catch (const std::runtime_error&) { return false; }
}

}  // namespace

bool Interaction::matches(const Nbt& set, int block) const {
    if (set.type == Nbt::List) return std::any_of(set.list.begin(), set.list.end(), [&](const Nbt& id) { return matches(id, block); });
    if (set.type != Nbt::String || set.text.empty()) return false;
    if (set.text.front() == '#') return g.registries.tagged("minecraft:block", std::string_view(set.text).substr(1), block);
    return g.registries.id("minecraft:block", set.text) == block;
}

int Interaction::property(int state, const std::string& key, const std::string& value) const {
    if (state < 0 || state >= int(states.size())) return state;
    const auto& before = states[std::size_t(state)].props;
    const auto current = prop(before, key);
    const auto next = canonical(current, value);
    if (next.empty() || current == next) return state;
    auto changed = before;
    changed.replace(std::size_t(current.data() - before.data()), current.size(), next);
    const auto& type = g.blocks.type(state);
    for (int i = type.firstState; i < type.firstState + type.states; i++)
        if (states[std::size_t(i)].props == changed) return i;
    return state;
}

bool Interaction::adventure(const ItemStack& stack, BlockPos pos, bool destroy) const {
    if (mayBuild()) return true;
    const auto* predicates = stack.component(destroy ? "minecraft:can_break" : "minecraft:can_place_on");
    if (!predicates || stack.empty()) return false;
    const int state = g.world.block(pos.x, pos.y, pos.z);
    const auto& props = states[std::size_t(state)].props;
    auto test = [&](const Nbt& predicate) {
        if (predicate.type != Nbt::Compound) return false;
        if (const auto* set = predicate.find("blocks"); set && !matches(*set, g.blocks[state].block)) return false;
        if (const auto* condition = predicate.find("state")) {
            for (const auto& [key, matcher] : condition->fields) {
                const auto current = prop(props, key);
                if (current.empty()) return false;
                if (matcher.type == Nbt::String) {
                    if (canonical(current, matcher.text) != current) return false;
                    continue;
                }
                if (matcher.type != Nbt::Compound) return false;
                for (const auto& [limit, bound] : matcher.fields) {
                    const auto requested = canonical(current, bound.text);
                    if (current == requested) continue;
                    const int other = property(state, key, requested);
                    if (other == state) return false;
                    const int a = rankOf(key, current, state), b = rankOf(key, requested, other);
                    if ((limit == "min" && a < b) || (limit == "max" && a > b)) return false;
                }
            }
        }
        // BlockInWorld 오버로드는 구성요소 검사 없이 NBT 까지만 본다.
        const auto* nbt = predicate.find("nbt");
        return !nbt || blockTag(g, pos, *nbt);
    };
    if (predicates->type == Nbt::List) return std::any_of(predicates->list.begin(), predicates->list.end(), test);
    return test(*predicates);
}

}  // namespace mc
