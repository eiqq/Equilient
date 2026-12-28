#pragma once
// 아이템 한 칸. 구성요소(data component)는 바닐라가 저장할 때 쓰는 모양(영구 코덱)의 NBT 로 들고 있는다.
// 그래야 기본값, 서버가 준 변경, 리소스팩의 조건식(items/*.json)이 모두 같은 모양이 된다.
#include "nbt.h"
#include "quick_hash.h"

#include <algorithm>
#include <stdexcept>

namespace mc {

// 구성요소 이름 -> 값. std::map 처럼 이름 순서지만 한 줄로 이어 두고, 찾을 때는 해시만 훑는다 (엔티티마다 프레임마다 여러 번 찾는다).
// map 과 다른 점 하나: 새로 넣거나 지우면 전에 받아 둔 참조와 반복자를 쓸 수 없다
class Components {
public:
    using value_type = std::pair<std::string, Nbt>;
    using iterator = std::vector<value_type>::iterator;
    using const_iterator = std::vector<value_type>::const_iterator;

    iterator begin() { return items.begin(); }
    iterator end() { return items.end(); }
    const_iterator begin() const { return items.begin(); }
    const_iterator end() const { return items.end(); }
    std::size_t size() const { return items.size(); }
    bool empty() const { return items.empty(); }
    void clear() { items.clear(), hashes.clear(); }

    iterator find(std::string_view name) { return items.begin() + std::ptrdiff_t(index(name)); }
    const_iterator find(std::string_view name) const { return items.begin() + std::ptrdiff_t(index(name)); }
    std::size_t count(std::string_view name) const { return index(name) != items.size(); }
    const Nbt& at(std::string_view name) const {
        const std::size_t i = index(name);
        if (i == items.size()) throw std::out_of_range("구성요소 없음 " + std::string(name));
        return items[i].second;
    }
    Nbt& operator[](std::string_view name) { return emplace(name, Nbt()).first->second; }
    std::pair<iterator, bool> emplace(std::string_view name, Nbt value) {  // 있으면 그대로 둔다
        if (const std::size_t i = index(name); i != items.size()) return {items.begin() + std::ptrdiff_t(i), false};
        const auto at = std::lower_bound(items.begin(), items.end(), name, [](const value_type& a, std::string_view b) { return a.first < b; }) - items.begin();
        hashes.insert(hashes.begin() + at, quickHash(name));
        return {items.emplace(items.begin() + at, std::string(name), std::move(value)), true};
    }
    template <class It> void insert(It first, It last) { for (; first != last; ++first) emplace(first->first, first->second); }
    iterator erase(const_iterator it) { return hashes.erase(hashes.begin() + (it - items.cbegin())), items.erase(it); }
    std::size_t erase(std::string_view name) {
        const auto it = find(name);
        return it == items.end() ? 0 : (erase(it), 1);
    }

private:
    std::vector<value_type> items;
    std::vector<std::uint32_t> hashes;
    std::size_t index(std::string_view name) const {  // 없으면 size()
        const std::uint32_t h = quickHash(name);
        for (std::size_t i = 0; i < hashes.size(); i++)
            if (hashes[i] == h && items[i].first == name) return i;
        return items.size();
    }
};

struct ItemStack {
    std::string item;       // "minecraft:diamond_sword", 빈 칸이면 ""
    int count = 0;
    Components components;  // "minecraft:custom_model_data" -> 값. 기본값에 서버의 변경을 합친 것
    int popTime = 0;        // 슬롯을 옮겨도 묶음과 함께 움직인다.

    bool empty() const { return item.empty() || count <= 0; }
    const Nbt* component(std::string_view name) const {
        const auto it = components.find(name);
        return it == components.end() ? nullptr : &it->second;
    }
    bool nextDamageWillBreak() const {
        const auto *limit = component("minecraft:max_damage"), *damage = component("minecraft:damage");
        return limit && damage && !component("minecraft:unbreakable") && damage->i32() >= limit->i32() - 1;
    }
};

}  // namespace mc
