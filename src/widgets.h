#pragma once
#include "screen.h"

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
    float alpha = 1;
    int tabGroup = 0, tooltipDelay = 0;
    std::optional<Component> tooltip;
    bool contains(double x, double y) const;
    virtual bool hitTest(double x, double y) const { return contains(x,y); }
    bool enabled() const { return active && visible; }
    bool highlighted() const { return hovered || focused; }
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
    void clickSound();
    std::int64_t now() const { return host.millis ? host.millis() : 0; }
private:
    std::optional<std::int64_t> hoverTime;
};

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
    void initialFocus() override;
protected:
    std::vector<std::unique_ptr<Widget>> children;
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
    void insertText(const std::string&);
    void moveCursorTo(int position, bool extend = false);
    void setHighlightPos(int);
    void setFocused(bool) override;
    bool pressed(const MousePress&) override;
    bool dragged(const MousePress&, double, double) override;
    bool key(const KeyPress&) override;
    bool typed(std::uint32_t) override;
    void preedit(const std::optional<Preedit>&) override;
    void drawPreedit(GuiGraphics&) override;
    std::optional<GuiRect> textArea() const override;
    void render(GuiGraphics&, int, int, float) override;
protected:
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
    bool background = true, inWorld = true, separators = true, showSelection = true;
    std::function<void(GuiGraphics&,int,GuiRect,int,int,float)> drawRow;
    std::function<void(int)> onSelect;
    std::function<bool(int,const MousePress&)> onClick;
    void setCount(int);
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
std::string utf8(std::u16string_view);
GuiRect align(GuiRect area, int w, int h, float x = .5f, float y = .5f);
GuiRect grid(GuiRect area, int index, int columns, int w, int h, int gapX = 4, int gapY = 4);
void scrollingText(GuiGraphics&, const Component&, GuiRect, std::uint32_t color, std::int64_t millis, int margin = 2);
void highlight(GuiGraphics&, int x0, int y0, int x1, int y1, bool invert = true);
}
}  // namespace mc
