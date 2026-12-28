#pragma once
#include "screen.h"

namespace mc {
class RecipeBook;
std::unique_ptr<Screen> containerScreen(ScreenHost&);
void containerPacket(ScreenHost&, const Packet&);
std::unique_ptr<Screen> creativeScreen(ScreenHost&);
bool isCreativeScreen(const Screen*);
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
            if (key > 0) break;  // 키보드는 첫 칸만, 마우스는 겹친 칸 전부
        }
        return used;
    }
};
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
    std::array<std::array<ItemStack,9>,9> hotbars;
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
    bool beforeClick(int slot, int button, int action);
};
} // namespace containers
} // namespace mc
