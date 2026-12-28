#pragma once
#include "screen.h"

namespace mc {
class ChatSession;
class Commands;
namespace edit {

struct Sign {
    BlockPos pos{};
    bool front = true, hanging = false, wall = false;
    std::string wood = "oak";
    std::array<std::string, 4> lines;
    std::uint32_t color = 0xff000000;
    std::function<void(GuiGraphics&)> picture;  // 글자 중심으로 이동한 뒤 호출. 없으면 팩의 표지판 그림
    std::function<void(int, const std::string&)> changed;
};
std::unique_ptr<Screen> sign(ScreenHost&, Sign);
std::unique_ptr<Screen> sign(ScreenHost&, BlockPos, bool front, bool filtered = false);
std::unique_ptr<Screen> bookView(ScreenHost&, const ItemStack&, bool filtered = false, ChatSession* chat = nullptr);
std::unique_ptr<Screen> lectern(ScreenHost&, bool filtered = false, ChatSession* chat = nullptr);
std::unique_ptr<Screen> bookEdit(ScreenHost&, int hand = 0, bool filtered = false);

// 블록 엔티티의 저장 NBT. 명령 블록 모드는 순서대로 연쇄, 반복, 반응형.
std::unique_ptr<Screen> commandBlock(ScreenHost&, BlockPos, const Nbt&, int mode = 2, bool conditional = false, Commands* = nullptr);
std::unique_ptr<Screen> commandMinecart(ScreenHost&, int entity, const Nbt&, Commands* = nullptr);
std::unique_ptr<Screen> structureBlock(ScreenHost&, BlockPos, const Nbt&);
std::unique_ptr<Screen> jigsawBlock(ScreenHost&, BlockPos, const Nbt&, bool vertical = false);
std::unique_ptr<Screen> testBlock(ScreenHost&, BlockPos, const Nbt&);
std::unique_ptr<Screen> testInstanceBlock(ScreenHost&, BlockPos, const Nbt&);

// Game과 Inventory 적용 뒤, 일반 컨테이너 창을 열기 전에 호출한다.
bool handle(ScreenHost&, const Packet&, bool filtered = false, ChatSession* chat = nullptr);
// 쓰는 책은 OPEN_BOOK을 기다리지 않고 사용한 손의 책을 바로 연다.
bool handle(ScreenHost&, const InteractionEvent&, bool filtered = false);
void openEditor(ScreenHost&, const InteractionEvent&, Commands&);
// 열린 화면의 독서대, 명령 블록, 테스트 설명을 갱신한다.
bool handle(Screen&, const Packet&);

}  // namespace edit
}  // namespace mc
