#include "interaction.h"

#include <algorithm>

namespace mc {
namespace {

BlockPos offset(BlockPos p, const Nbt* v) {
    if (!v) return p;
    // JSON 에서는 목록, NbtOps 의 Vec3i 는 int 배열이다.
    auto at = [&](std::size_t i) {
        if (v->numbers.size() == 3) return int(v->numbers[i]);
        return v->list.size() == 3 ? v->list[i].i32() : 0;
    };
    return {p.x + at(0), p.y + at(1), p.z + at(2)};
}

}  // namespace

int Interaction::transformed(ItemStack& held, BlockPos p, int face, bool creative, InteractionEvent& feedback) const {
    const auto* key = held.component("minecraft:block_transformer");
    if (!key || held.empty()) return -1;
    const auto lookup = [&](const std::string& registry, const std::string& id) {
        return g.registries.value(registry, g.registries.id(registry, id));
    };
    const auto* transforms = lookup("minecraft:block_transformer", key->text);
    if (!transforms) return -1;
    const auto test = [&](const auto& self, const Nbt& node) -> bool {
        const auto type = fullId(node.string("type"));
        if (type == "minecraft:true") return true;
        if (type == "minecraft:all_of" || type == "minecraft:any_of") {
            const auto* list = node.find("predicates");
            if (!list) return false;
            const bool all = type == "minecraft:all_of";
            for (const auto& child : list->list) if (self(self, child) != all) return !all;
            return all;
        }
        const BlockPos at = offset(p, node.find("offset"));
        const auto& f = g.blocks[g.world.block(at.x, at.y, at.z)];
        if (type == "minecraft:matching_block_tag") return g.registries.tagged("minecraft:block", node.string("tag"), f.block);
        if (type == "minecraft:matching_blocks") {
            const auto* set = node.find("blocks");
            return set && matches(*set, f.block);
        }
        if (type == "minecraft:solid") return f.is(BlockFacts::Solid);
        if (type == "minecraft:replaceable") return f.is(BlockFacts::Replaceable);
        if (type == "minecraft:has_sturdy_face") {
            const auto dir = node.string("direction");
            for (int i = 0; i < 6; i++) if (dir == wire::enumName("Direction", i)) return (f.sturdy & (1 << i)) != 0;
        }
        return false;
    };
    const auto block = [&](const Nbt& node) {
        const auto id = node.type == Nbt::String ? node.text : node.string("id");
        const int index = g.registries.id("minecraft:block", id);
        if (index < 0 || index >= int(g.blocks.types.size())) return -1;
        int result = g.blocks.types[std::size_t(index)].defaultState;
        if (const auto* props = node.find("properties"))
            for (const auto& [name, value] : props->fields) result = property(result, name, value.text);
        return result;
    };
    const auto provider = [&](const auto& self, const Nbt* node, int depth) -> int {
        if (!node || depth > 64) return -1;  // 서버가 준 레지스트리 참조가 순환할 수 있다
        if (node->type == Nbt::String) {
            const auto* ref = lookup("minecraft:worldgen/block_state_provider", node->text);
            if (!ref) ref = lookup("minecraft:block_state_provider", node->text);
            return self(self, ref, depth + 1);
        }
        if (node->find("id")) return block(*node);
        const auto type = fullId(node->string("type"));
        if (type == "minecraft:simple") {
            const auto* target = node->find("state");
            return target ? block(*target) : -1;
        }
        if (type == "minecraft:rule_based") {
            if (const auto* rules = node->find("rules")) for (const auto& rule : rules->list) {
                const auto* predicate = rule.find("if_true");
                if (!predicate || !test(test, *predicate)) continue;
                const int target = self(self, rule.find("then"), depth + 1);
                if (target >= 0) return target;
            }
            return self(self, node->find("fallback"), depth + 1);
        }
        if (type == "minecraft:copy_properties") {
            int result = self(self, node->find("source"), depth + 1);
            if (result < 0) return -1;
            // 변환 뒤에도 두 블록이 공유하는 방향·물 참 등의 속성은 유지한다.
            const auto& props = states[std::size_t(g.world.block(p.x, p.y, p.z))].props;
            for (std::size_t i = 0; i < props.size();) {
                const auto eq = props.find('=', i);
                if (eq == props.npos) break;
                const auto end = props.find(',', eq);
                result = property(result, props.substr(i, eq - i), props.substr(eq + 1, end - eq - 1));
                if (end == props.npos) break;
                i = end + 1;
            }
            return result;
        }
        return -1;
    };
    const auto& side = wire::enumName("Direction", face);
    for (const auto& transform : transforms->list) {
        const auto* denied = transform.find("disallowed_faces");
        if (denied && std::any_of(denied->list.begin(), denied->list.end(), [&](const Nbt& v) { return side == v.text; })) continue;
        const int result = provider(provider, transform.find("block_state_provider"), 0);
        if (result < 0) continue;
        feedback.transform = &transform;
        const auto* limit=held.component("minecraft:max_stack_size");
        const auto* damage=held.component("minecraft:damage");
        if (!creative && (!limit || limit->i32()>1) && (!damage || damage->i32()==0) && transform.i32("consume_on_use",1)) --held.count;
        return transform.i32("update_from_neighbors",1)?refreshedState(p,result):result;
    }
    return -1;
}

}  // namespace mc
