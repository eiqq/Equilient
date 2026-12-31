#pragma once
#include "screen.h"

namespace mc {
class RecipeBook;
class Widget;
struct FocusNode;
std::unique_ptr<Screen> containerScreen(ScreenHost&);
void containerPacket(ScreenHost&, const Packet&);
std::unique_ptr<Screen> creativeScreen(ScreenHost&);
bool isCreativeScreen(const Screen*);
bool setCreativeSlot(ScreenHost&, int index, ItemStack stack);
void creativeHotbar(ScreenHost&, int index, bool load);

namespace containers {
struct Bindings {
    const KeyBinds& keys;
    int key;
    bool matches(int i) const { return key && i >= 0 && keys[i].key == key; }
    bool inventory() const { static const int i = keys.find("key.inventory"); return matches(i); }
    bool chat() const { static const int i = keys.find("key.chat"); return matches(i); }
    bool pick() const { static const int i = keys.find("key.pickItem"); return matches(i); }
    bool drop() const { static const int i = keys.find("key.drop"); return matches(i); }
#if MC >= 260400
    bool repeat() const { static const int i = keys.find("key.repeatRecipeOrTrade"); return matches(i); }
#endif
    template<class Swap> bool swap(Swap click) const {
        static const int off = keys.find("key.swapOffhand");
        if (matches(off)) { click(40); return true; }
        static const auto bar = [this] {
            std::array<int,9> ids{};
            for (int i=0; i<9; ++i) ids[i] = keys.find("key.hotbar." + std::to_string(i+1));
            return ids;
        }();
        bool used = false;
        for (int i=0; i<9; ++i) if (matches(bar[i])) {
            click(i);
            used = true;
            if (key > 0 || MC >= 260400) break;  // 키보드는 첫 칸만, 마우스는 겹친 칸 전부 (26.4 는 마우스도 첫 칸만)
        }
        return used;
    }
};
#if MC >= 260400
// 두 가방 화면이 함께 쓰는 키보드 쪽 (AbstractContainerScreen)
struct ByKeys {
    bool twice = false;                              // 같은 칸에서 같은 키를 250ms 안에 또 눌렀다
    void press(int cell, int key, std::int64_t now);
    std::pair<int,int> carry(const Widget* focus, int mouseX, int mouseY, std::int64_t now);  // 든 아이템의 자리. 고른 위젯(비면 마우스)을 미끄러지듯 따라간다
private:
    int lastCell = -1, lastKey = 0;
    bool gliding = false;
    float x = 0, y = 0;
    std::int64_t pressed = 0, moved = 0;
};
#endif
struct EffectCache;
// 화면을 닫아도 도구 모음은 남는다. 접속이 바뀌면 호출자가 새 값으로 초기화한다.
struct Hooks {
    std::shared_ptr<EffectCache> effects;
    std::shared_ptr<RecipeBook> recipes;
    bool advanced = false;
    int level = 0;
    int mountEntity = -1;
    std::optional<bool> infinite;
    std::vector<int> tradePrice;
    int tradeTurn = 0;  // 거래 목록이 온 횟수. 오면 단추를 다시 만든다 (26.4)
    std::array<std::array<ItemStack,9>,9> hotbars;
    std::array<std::array<Nbt,9>,9> hotbarTags;  // 파일에 적힌 그대로. 이 서버가 모르는 아이템도 다른 줄을 저장할 때 잃지 않는다 (Hotbar.items)
    std::filesystem::path hotbarFile;
    bool barsLoaded = false;
    std::function<void(Component)> hotbarSaved;
    std::function<void(ScreenHost&, GuiGraphics&, const std::string&, GuiRect, float, float, float, float)> picture;
    std::function<std::optional<FontManager::Uv>(const std::string&)> bannerSprite;
    std::function<void(ItemContext&, const ItemStack&, float)> itemContext;
    std::function<int(const std::string&)> effectTicks;
    std::function<void(Writer&, const ItemStack&, const Registries&)> writeCreativeStack;
};
Hooks& hooks(ScreenHost&);
void menuPacket(ScreenHost&, const Packet&);
inline int level(ScreenHost& h) { return hooks(h).level; }
inline bool advanced(ScreenHost& h) { return h.options.advancedItemTooltips || hooks(h).advanced; }
inline bool operatorTab(ScreenHost& h) {
    return h.options.operatorItemsTab && h.game.permission >= 2 && hooks(h).infinite.value_or(h.game.gameMode == 1);
}
void picture(ScreenHost&, GuiGraphics&, const std::string& kind, GuiRect box, float scale, float x, float y, float partial);
void effects(ScreenHost&, GuiGraphics&, int x, int y, int mouseX, int mouseY);

struct Menu {
    explicit Menu(ScreenHost& h) : host(h), inv(h.play.inventory) {}
    ScreenHost& host;
    Inventory& inv;
    int left=0, top=0, w=176, h=166, titleX=8, titleY=6, labelX=8, labelY=72;
    bool showTitle=true, showLabel=true;
    std::vector<GuiRect> slots;
    std::unique_ptr<Screen> controls;

    void init();
    void background(GuiGraphics&, int mouseX, int mouseY, float partial);
    void foreground(GuiGraphics&, int mouseX, int mouseY, float partial);
    void labels(GuiGraphics&, const Component& title);
    bool slotOverlay(GuiGraphics&, int index);
    void tooltip(GuiGraphics&, int mouseX, int mouseY);
    bool active(int slot) const;
    std::string icon(int slot) const;
#if MC >= 260400
    std::function<void(Widget*)> wantFocus;            // 화면의 초점을 이 위젯으로. 비면 없앤다
    void focusNodes(std::vector<FocusNode>& out);       // 칸 말고 초점을 받을 것들
    void focused(Widget* now);                          // 키보드로 초점이 갔다: 두루마리를 그 자리까지 민다
    Widget* press(const MousePress&);                   // 눌린 위젯. 초점은 부른 쪽이 준다
    bool repeatTrade();
    void after(GuiGraphics&);                           // 든 아이템 다음에 그리는 것
    std::optional<Component> hint(int slot) const;      // 빈 칸을 가리킬 때의 설명. 찬 칸이면 아이템의 설명에 붙는 줄
    bool disabled(int slot) const;                      // 조합기의 막아 둔 칸
#endif
    bool beforeClick(int slot, int button, int action);
};
} // namespace containers
} // namespace mc
