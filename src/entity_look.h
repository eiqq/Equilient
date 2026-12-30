#pragma once
// 애드온의 entity.look 이 엔티티 하나에 시키는 것 (docs/ADDONS.md 의 How entities look). 규칙을 합치는 것은 addons/lua/script_entity.cpp 이고 그리는 쪽은 읽기만 한다
#include "component.h"

namespace mc {

struct EntityLook {
    // Hidden 부터 NoFire 까지는 켜지면 게임과 달라지는 쪽으로 적는다. 그래서 애드온이 여럿이면 하나만 켜도 켜진다
    enum Field { Hidden, NoName, NameAlways, NameThrough, NoCape, NoElytra, NoArmor, NoItems, NoArrows, NoShadow, NoFire, Outline, NameScale, Scale, Color, Opacity };
    unsigned known = 0, on = 0;             // 정한 칸, 그 가운데 켜진 것
    std::uint32_t outline = 0;              // 0xFFRRGGBB. 0 이면 끈다. kTeam 이면 게임이 고를 색 (팀의 색, 없으면 하양)
    std::uint32_t color = 0xffffffff;       // 몸의 색에 곱한다
    float nameScale = 1, scale = 1, opacity = 1;
    std::shared_ptr<const Component> name;  // 이름표의 글. 비었으면 게임의 이름
    std::uint64_t stamp = 0;                // 한 엔티티에서 내용이 바뀌면 바뀐다. 0 이면 아무것도 정하지 않았다

    static constexpr std::uint32_t kTeam = 1;
    bool knows(Field f) const { return known >> f & 1; }
    bool has(Field f) const { return on >> f & 1; }
};

}  // namespace mc
