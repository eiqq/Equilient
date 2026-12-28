#pragma once
#include "screen.h"

namespace mc {

// 목록과 표시 설정은 화면을 닫아도 접속 중에 유지된다.
class RecipeBook {
public:
    RecipeBook();
    ~RecipeBook();
    void reset();
    void handle(ScreenHost&, const Packet&);  // 플레이 패킷. Inventory::handle도 따로 호출한다.
    void readTags(Reader);  // 설정 단계의 update_tags. 재료를 돌려 보여 줄 순서를 보존한다.
    void readTags(ScreenHost&, Reader);
    std::function<void(const ItemStack&,const ItemStack&)> notify;  // 조합법 알림의 작업대와 결과
    const std::vector<ItemStack>& stonecutter(const ItemStack& input) const;
    const std::vector<int>* bannerTag(const std::string& fullId) const;
    bool isOpen(int type) const;
    bool filtering(int type) const;
    int size() const;

private:
    friend class RecipePanel;
    struct Impl;
    std::shared_ptr<Impl> impl;
};
RecipeBook& recipeBook(ScreenHost&);

class RecipePanel final : public Screen {
public:
    explicit RecipePanel(ScreenHost&);
    RecipePanel(ScreenHost&, RecipeBook&);
    ~RecipePanel() override;
    void layout(int width, int height) override;
    void tick() override;
    int left() const;
    bool covered() const;
    bool outside(double x, double y) const;
    void slotClicked(int index);
    void drawButton(GuiGraphics&, int mouseX, int mouseY);
    void drawGhost(GuiGraphics&, const std::vector<GuiRect>& slots, float partial = 0);  // 슬롯과 같은 좌표계
    void draw(GuiGraphics&, int mouseX, int mouseY, float partial) override;
    void tooltip(GuiGraphics&, int mouseX, int mouseY, int hoveredSlot);
    bool pressed(const MousePress&) override;
    bool dragged(const MousePress&, double dx, double dy) override;
    bool key(const KeyPress&) override;
    bool keyUp(const KeyPress&) override;
    bool typed(std::uint32_t codepoint) override;
    void preedit(const std::optional<Preedit>&) override;
    std::optional<GuiRect> textArea() const override;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace mc
