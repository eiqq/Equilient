#include "interaction.h"

#include <algorithm>

namespace mc {
namespace {

void exchange(Inventory& inv, ItemStack& held, ItemStack result, bool creative) {
    if (!creative && --held.count == 0) {
        held = std::move(result);
        return;
    }
    auto matches = [&](const ItemStack& s) {
        if (s.empty() || s.item != result.item || s.components.size() != result.components.size()) return false;
        for (const auto& [name, value] : result.components) {
            const auto* other = s.component(name);
            if (!other || snbt(*other) != snbt(value)) return false;
        }
        return true;
    };
    // 크리에이티브는 같은 양동이가 하나라도 있으면 더 받지 않는다.
    if (creative) for (int i = 0; i < 43; ++i) if (matches(inv.item(i))) return;
    inv.putBack(std::move(result));
}

bool evaporates(const Game& game, BlockPos pos) {
    auto attribute = [](const Nbt* entry, int fallback) {
        const auto* attrs = entry ? entry->find("attributes") : nullptr;
        return attrs ? attrs->i32("minecraft:gameplay/water_evaporates", fallback) : fallback;
    };
    const int dim = attribute(game.registries.value("minecraft:dimension_type", game.world.dimension().type), 0);
    return attribute(game.registries.value("minecraft:worldgen/biome", game.world.biome(pos.x, pos.y, pos.z)), dim) != 0;
}

}  // namespace

void Interaction::exchangeItem(int hand, ItemStack result, bool creative) {
    exchange(inventory,inventory.hand(hand),std::move(result),creative);
}

Interaction::Result Interaction::bucket(int hand, bool creative, bool sneak, InteractionEvent& feedback) {
    auto& held=inventory.hand(hand);
    const auto& item=items[itemId(held)];
    const int liquid=item.liquid;
    const auto hit=itemRay(liquid?RayFluid::None:RayFluid::SourceOnly);
    if (hit.type!=HitResult::Block) return Pass;
    if (!adventure(held,hit.pos,false)) return Fail;
    const auto at=[&](BlockPos p) { return g.world.block(p.x,p.y,p.z); };
    const int clicked=at(hit.pos);
    const auto& rule=liquidRules[clicked];
    if (!liquid) {
        if (!rule.filled || ((rule.flags&16) && g.gameMode!=1)) return Fail;
        feedback.use=Use::BucketFill;
        feedback.sound=blocks[g.blocks[clicked].block].pickupSound;
        predict(hit.pos,rule.drain);
        // 물을 빼자마자 받침을 잃으면 그 다음 예측까지 같은 순번에 묶인다.
        if (rule.drain && !survivesDrain(hit.pos,clicked)) predict(hit.pos,0);
        exchangeItem(hand,newItemStack(items[rule.filled].name),creative);
        return Swing;
    }
    const auto& d=kSteps[hit.face];
    BlockPos adjacent{hit.pos.x+d[0],hit.pos.y+d[1],hit.pos.z+d[2]};
    feedback.sound=item.emptySound;
    feedback.use=item.emptySound>=0?Use::BucketMob:liquid==1?Use::BucketWater:Use::BucketLava;
    feedback.pos=adjacent;
    if (liquid!=3) {
        const bool water=liquid==1;
        BlockPos p=water && (rule.flags&4)?hit.pos:adjacent;
        for (int attempt=0;;attempt++,p=adjacent) {
            int old=at(p);
            const auto& target=liquidRules[old];
            const int flags=target.flags;
            bool fill=water && ((flags&8) || ((flags&16) && g.gameMode==1));
            if (!g.blocks[old].is(BlockFacts::Air) && (!(flags&liquid) && !fill || (sneak && !attempt))) {
                if (attempt) return Fail;
                continue;
            }
            const int source=g.blocks.defaultState(water?"minecraft:water":"minecraft:lava");
            feedback.pos=p;
#if MC >= 260400  // 물 태그가 아니라 물이고, 세계의 높이 밖이면 아무 일도 없다
            const auto& dim=g.world.dimension();
            if (water && evaporates(g,p)) {
                if (p.y<dim.minY || p.y>=dim.minY+dim.height) return Fail;
                feedback.use=Use::Evaporate;
            }
#else
            if (RayContext::water(g,g.blocks[source]) && evaporates(g,p)) feedback.use=Use::Evaporate;
#endif
            else {
                if (water && (flags&4)) {
                    if (target.fill) predict(p,target.fill);
                } else {
                    predict(p,source);
                    if (at(p)!=source && !g.blocks[old].is(BlockFacts::FluidSource)) return Fail;
                }
            }
            break;
        }
    }
    if (!creative) exchangeItem(hand,newItemStack("minecraft:bucket"),false);
    return Swing;
}

}  // namespace mc
