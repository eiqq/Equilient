#pragma once
#include "screen.h"
#include <climits>

namespace mc {

// add<Button>({x,y,w,h}, 문구, [this] {...})로 추가. 화면에서 지우기 전까지 주소가 유지된다.
class Widget {
public:
    Widget(ScreenHost& owner, GuiRect bounds, Component label = {});
    virtual ~Widget() = default;
    ScreenHost& host;
    GuiRect box;
    Component message;
    bool visible = true, active = true, hovered = false, focused = false, focusable = true;
    static inline std::uint64_t made = 0;
    const std::uint64_t serial = ++made;  // Screen::serial 처럼. 지운 위젯의 주소에 새것이 놓이기도 한다
    std::string scriptName;               // 애드온이 찾는 이름. 비었으면 글의 번역 키다
    bool hidden = false, barred = false;  // 애드온이 감추었다 · 껐다. visible 과 active 는 게임이 다시 정하므로 따로 둔다
    bool byHand = false;                  // 창 밖까지 바꾼다. 애드온은 플레이어가 시킨 때만 누를 수 있다
    float alpha = 1;
    int tabGroup = 0, tooltipDelay = 0;
    std::optional<Component> tooltip;
    bool contains(double x, double y) const;
    virtual bool hitTest(double x, double y) const { return contains(x,y); }
    bool enabled() const { return active && visible && !hidden && !barred; }
    virtual Component caption() const { return message; }  // 그려지는 글
#if MC >= 260400
    bool highlighted() const { return host.byKeys() ? focused : hovered; }  // isHighlighted
    bool byKeys() const { return host.byKeys(); }
#else
    bool highlighted() const { return hovered || focused; }
    bool byKeys() const { return keyboardFocus; }
#endif
    virtual bool capturesInput() const { return false; }
    virtual void setFocused(bool value);
    virtual void draw(GuiGraphics&, int mouseX, int mouseY, float partial);
    virtual void render(GuiGraphics&, int, int, float) {}
    virtual bool pressed(const MousePress&);
    virtual bool released(const MousePress& e) { return e.button == 1; }
    virtual bool dragged(const MousePress& e, double, double) { return e.button == 1; }
    virtual bool scrolled(double, double, double, double) { return false; }
    virtual bool key(const KeyPress&) { return false; }
    virtual bool keyUp(const KeyPress&) { return false; }
    virtual bool typed(std::uint32_t) { return false; }
    virtual void preedit(const std::optional<Preedit>&) {}
    virtual void drawPreedit(GuiGraphics&) {}
    virtual std::optional<GuiRect> textArea() const { return {}; }
    bool keyboardFocus = false, tabFocus = false;
protected:
    virtual void clickSound();
    std::int64_t now() const { return host.millis ? host.millis() : 0; }
private:
    std::optional<std::int64_t> hoverTime;
};

#if MC >= 260400
// 초점을 옮기는 규칙 (ContainerEventHandler.nextFocusPath, AbstractContainerWidget). 화면이 지금의 위젯들을 나무로 적어 넘긴다
struct FocusNode {
    Widget* leaf = nullptr;            // 비면 묶음
    GuiRect box{};                     // 묶음의 자리
    int tab = 0;                       // Tab 의 차례 (getTabOrderGroup)
    bool inside = true;                // Tab 이 안을 돈다 (allowTabNavigationInside). 아니면 들어올 때마다 첫째이고, 다음 Tab 은 밖으로 나간다
    int content = 0;                   // 두루마리의 전체 높이. 0 이면 box 의 높이
    bool active = true;
    Widget* entry = nullptr;           // 밖에서 들어오면 이것부터 (TabNavigationBar 의 지금 탭)
    bool trap = false;                 // 화살표로는 나가지 못한다 (OverlayRecipeComponent)
    std::vector<FocusNode> children{};
    bool holds(const Widget* w) const;
};
Widget* nextFocus(const FocusNode& root, Widget* focused, int code, bool back);  // code: SDL_Keycode (9 = Tab, 화살표)
#endif

class WidgetScreen : public Screen {
public:
    using Screen::Screen;
    template<class T, class... Args> T& add(GuiRect box, Args&&... args) {
        auto child = std::make_unique<T>(host, box, std::forward<Args>(args)...);
        T& result = *child;
        addWidget(std::move(child));
        return result;
    }
    Widget& addWidget(std::unique_ptr<Widget> child);
    void clearWidgets();
    void removeWidget(Widget* child);
    std::vector<Widget*> widgets() override;
    Widget* focused() const { return focus; }
    void setFocus(Widget* child, bool keyboard = false, bool tab = false);
    virtual void close();
    bool escapeCloses = true;
    void draw(GuiGraphics&, int, int, float) override;
    void drawWidgets(GuiGraphics&, int, int, float);
    void moved(double, double) override;
    bool pressed(const MousePress&) override;
    bool released(const MousePress&) override;
    bool dragged(const MousePress&, double, double) override;
    bool scrolled(double, double, double, double) override;
    bool key(const KeyPress&) override;
    bool keyUp(const KeyPress&) override;
    bool typed(std::uint32_t) override;
    void preedit(const std::optional<Preedit>&) override;
    std::optional<GuiRect> textArea() const override;
    bool inputCaptured() const override { return focus && focus->capturesInput(); }
    void initialFocus() override;
protected:
    std::vector<std::unique_ptr<Widget>> children;
#if MC >= 260400
    virtual FocusNode focusTree();  // 묶음이 있는 화면은 스스로 적는다
#endif
private:
    Widget* focus = nullptr;
    Widget* pressing = nullptr;  // 지금 눌리고 있는 것. 그 콜백이 위젯을 없애면 비운다
    bool dragging = false;
    Widget* nextFocus(int key, bool reverse);
};

class Button : public Widget {
public:
    Button(ScreenHost&, GuiRect, Component label, std::function<void()> press = {});
    enum Kind { Normal, Image, Icon, Link };
    Kind kind = Normal;
    std::string sprite, spriteHighlighted, spriteDisabled, spriteDisabledHighlighted;
    int iconWidth = 16, iconHeight = 16;
    int iconOffsetX = 0, iconOffsetY = 0;
    bool iconOnly = false;
    std::optional<bool> highlight;
    std::function<void()> onPress;
    std::function<void(InputMods)> onPressWithMods;
    void showKey(int index, bool selecting);
    virtual void activate(InputMods);
    bool pressed(const MousePress&) override;
    bool key(const KeyPress&) override;
    void render(GuiGraphics&, int, int, float) override;
};
class Checkbox : public Button {
public:
    Checkbox(ScreenHost&, GuiRect, Component label, bool checked = false, std::function<void(bool)> change = {});
    bool selected;
    std::function<void(bool)> onChange;
    void activate(InputMods) override;
    void render(GuiGraphics&, int, int, float) override;
private:
    std::vector<StyledText> lines;
};
class CycleButton : public Button {
public:
    CycleButton(ScreenHost&, GuiRect, Component label, std::vector<Component> choices, int initial = 0, std::function<void(int)> change = {});
    std::vector<Component> values;
    int index;
    bool valueOnly = false;
    std::function<void(int)> onChange;
    void activate(InputMods) override;
    bool scrolled(double, double, double, double) override;
    void render(GuiGraphics&, int, int, float) override;
    Component caption() const override;
};
class Slider : public Widget {
public:
    Slider(ScreenHost&, GuiRect, Component label, double initial = 0, std::function<void(double)> change = {});
    double value;
    bool adjusting = false, dragging = false;
    std::function<void(double)> onChange;
    void setFocused(bool) override;
    bool pressed(const MousePress&) override;
    bool released(const MousePress&) override;
    bool dragged(const MousePress&, double, double) override;
    bool key(const KeyPress&) override;
    void render(GuiGraphics&, int, int, float) override;
private:
    void update(double);
};

// 값은 UTF-8, 위치와 길이는 패킷·자바와 같은 UTF-16 단위다.
class EditBox : public Widget {
public:
    bool masked = false;
    EditBox(ScreenHost&, GuiRect, Component label = {});
    bool bordered = true, editable = true, centered = false, textShadow = true, canLoseFocus = true, invertHighlight = true;
    std::uint32_t color = 0xffe0e0e0, disabledColor = 0xff707070;
    std::optional<Component> hint;
    std::optional<std::string> suggestion;
    std::function<void(const std::string&)> responder;
    std::function<bool(const std::string&)> filter;
    std::function<StyledText(const std::string&, int)> formatter;
    const std::string& value() const { return content; }
    int cursor() const { return pos; }
    int anchor() const { return mark; }
    int displayPos() const { return first; }
    int length() const { return int(chars.size()); }
    int maxLength() const { return limit; }
    int innerWidth() const { return box.w - (bordered ? 8 : 0); }
    int screenX(int index) const;
    std::string selectedText() const;
    void setMaxLength(int);
    void setValue(const std::string&);
    virtual void insertText(const std::string&);
    void moveCursorTo(int position, bool extend = false);
    void setHighlightPos(int);
    void setFocused(bool) override;
    bool pressed(const MousePress&) override;
    bool dragged(const MousePress&, double, double) override;
    bool key(const KeyPress&) override;
    bool typed(std::uint32_t) override;
    void preedit(const std::optional<Preedit>&) override;
    void commit() { if (composition) insertText(std::exchange(composition, std::nullopt)->text); }  // 조합 중인 글자를 칸에 넣는다. 바닐라 화면은 버린다
    void drawPreedit(GuiGraphics&) override;
    std::optional<GuiRect> textArea() const override;
    void render(GuiGraphics&, int, int, float) override;
    bool writing() const { return focused && editing; }  // isInEditMode: 26.4 는 화살표로 온 칸에서 Enter 나 Space 를 눌러야 쓴다
    bool capturesInput() const override { return enabled() && writing() && (editable || multi); }
    void edit();                                         // setCanChangeValue(true)
    int maxPixels = INT_MAX;                             // 글의 폭 (26.4 setMaxWidth)
protected:
    bool editing = true;
    std::u16string chars;
    int pos = 0, mark = 0, first = 0, limit = 32;
    std::int64_t focusTime = 0;
    std::int64_t preeditTime = 0;
    GuiRect caret{};
    GuiRect imeArea{};
    std::optional<Preedit> composition;
    bool multi = false;
    virtual bool accepts(const std::u16string&) const { return true; }
    int word(int from, int dir) const;
    virtual void changed();
    virtual void reveal(int index);
private:
    std::string content;
    std::u16string mask;
    std::u16string_view display() const { return masked ? mask : chars; }
    mutable int cachedEnd = 0, cachedWidth = -1, cachedFirst = -1;
    int clicked(double x) const;
    int textX() const;
    int displayedEnd() const;
    bool replace(std::u16string, int);
};

class MultiLineEditBox : public EditBox {
public:
    MultiLineEditBox(ScreenHost&, GuiRect, Component placeholder = {});
    int maxLines = 0;
    double scroll = 0;
    bool showLimit = true;
    bool hitTest(double x, double y) const override;
    bool pressed(const MousePress&) override;
    bool dragged(const MousePress&, double, double) override;
    bool scrolled(double, double, double, double) override;
    bool key(const KeyPress&) override;
    void render(GuiGraphics&, int, int, float) override;
protected:
    void changed() override;
    bool accepts(const std::u16string&) const override;
    void reveal(int index) override;
private:
    std::vector<std::pair<int,int>> rows;
    int wrapWidth = -1;
    void wrap();
    int line(int at) const;
    void seek(double x, double y, bool extend);
    bool scrolling = false;
};

class TextLabel : public Widget {
public:
    TextLabel(ScreenHost&, GuiRect, Component label, bool wrap = false, bool canFocus = false);
    bool wrapped, shadow = true, showBorder = false;
    float alignment = 0.5f;
    int lineHeight = 9, maxRows = 0;
    std::uint32_t color = 0xffffffff;
    void render(GuiGraphics&, int, int, float) override;
    int padding = 0;
    bool fillBackground = false;
    bool pressed(const MousePress&) override;
    bool key(const KeyPress&) override;
    std::function<bool(const Style&, bool)> onClick;
    const Style* styleAt(Font&, int x, int y, bool (*wanted)(const Style&)) const;  // 화면의 그 자리에 그려진 글자의 모양
private:
    std::vector<StyledText> lines;
    std::vector<int> widths;
    Component cached;
    const Font* face = nullptr;
    const Language* lang = nullptr;
    int wrapWidth = -1;
    bool wasWrapped = false;
    int cachedMaxRows = 0;
    void refresh(Font&, const Language&);
    int lineX(int i) const;
};

class ScrollArea : public Widget {
public:
    ScrollArea(ScreenHost&, GuiRect, int contentHeight = 0);
    bool hitTest(double x, double y) const override;
    int contentHeight, scrollbarX = -1;
    double scroll = 0, scrollRate = 9;
    bool border = true;
    std::function<void(GuiGraphics&,int,int,float)> drawContents;
    double maxScroll() const;
    void setScroll(double);
    bool pressed(const MousePress&) override;
    bool dragged(const MousePress&, double, double) override;
    bool released(const MousePress&) override;
    bool scrolled(double, double, double, double) override;
    bool key(const KeyPress&) override;
    void render(GuiGraphics&, int, int, float) override;
protected:
    bool scrolling = false;
    void drawScrollbar(GuiGraphics&, int mouseX = -1, int mouseY = -1);
};
class SelectionList : public ScrollArea {
public:
    SelectionList(ScreenHost&, GuiRect, int count, int rowHeight, int rowWidth = 220);
    int count, rowHeight, rowWidth, selected = -1, hoveredRow = -1, headerHeight = 0;
    static constexpr int kGap = 8;
    int columns = 1;  // 한 줄에 여럿. 바닐라의 목록은 모두 하나다. 둘 이상은 서버 목록에서만 (screen.server_columns)
    bool background = true, inWorld = true, separators = true, showSelection = true;
    std::function<void(GuiGraphics&,int,GuiRect,int,int,float)> drawRow;
    std::function<void(int)> onSelect;
    std::function<bool(int,const MousePress&)> onClick;
    void setCount(int);
    int fullHeight() const { return headerHeight + (count + columns - 1) / columns * rowHeight + 4; }
    void select(int index);
    void ensureVisible(int index);
    GuiRect rowBox(int index) const;
    int rowAt(double x, double y) const;
    void setFocused(bool) override;
    bool pressed(const MousePress&) override;
    bool key(const KeyPress&) override;
    void render(GuiGraphics&, int, int, float) override;
};
class TabBar : public Widget {
public:
    TabBar(ScreenHost&, GuiRect, std::vector<Component> labels, int initial = 0, std::function<void(int)> change = {});
    bool hitTest(double x, double y) const override;
    std::vector<Component> tabs;
    int selected;
    std::function<void(int)> onChange;
    bool pressed(const MousePress&) override;
    bool key(const KeyPress&) override;
    void render(GuiGraphics&, int, int, float) override;
private:
    GuiRect tabBox(int index) const;
    void choose(int);
};

namespace widgets {
int width(ScreenHost&, const Component&);
void tooltip(GuiGraphics&, const Widget&, int mouseX, int mouseY);  // 위젯의 설명 (tooltip 이 있을 때만)
std::string utf8(std::u16string_view);
GuiRect align(GuiRect area, int w, int h, float x = .5f, float y = .5f);
GuiRect grid(GuiRect area, int index, int columns, int w, int h, int gapX = 4, int gapY = 4);
void scrollingText(GuiGraphics&, const Component&, GuiRect, std::uint32_t color, std::int64_t millis, int margin = 2);
void highlight(GuiGraphics&, int x0, int y0, int x1, int y1, bool invert = true);
}
}  // namespace mc
