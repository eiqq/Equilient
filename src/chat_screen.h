#pragma once
#include "chat_link.h"
#include "hud.h"
#include "widgets.h"

namespace mc {

// 접속마다 ChatSession과 Hud를 유지하고 채팅을 열 때마다 화면만 만든다.
class ChatScreen : public WidgetScreen {
public:
    addons::Panel panel() const override { return {"chat", sleeping}; }
    Portal inPortal() const override { return Portal::Keep; }
    const Component* screenTitle() const override { static const auto title = Component::translatable("chat_screen.title"); return &title; }
    ChatScreen(ScreenHost&, ChatSession&, Hud&, std::string initial = {}, bool sleeping = false);
    void layout(int w, int h) override;
    void tick() override;
    void draw(GuiGraphics&, int, int, float) override;
    void drawEditor(GuiGraphics&, int, int, float);
    void close() override;
    void closed() override;
    bool key(const KeyPress&) override;
    bool keyUp(const KeyPress&) override;
    bool pressed(const MousePress&) override;
    bool dragged(const MousePress&, double, double) override;
    bool released(const MousePress&) override;
    bool scrolled(double, double, double, double) override;
    void insertText(const std::string& text, bool replace = false);
    void moveInHistory(int dir);
    void wokeUp();
    EditBox& editor() { return *input; }
    bool suggestionsVisible() const { return !choices.empty(); }
    void setRestrictions(bool messages, bool commands);
    void readOptions();
    std::uint64_t lineAt(int x, int y) const { return hud.serialAt(hit(x,y).row); }
    struct Row { std::uint64_t serial; int part; const StyledText* text; float x, y, w, h, scale; };
    std::vector<Row> rows() const;  // 보이는 글줄과 그 자리 (GUI 좌표). 위에서부터
    int page() const;               // 한 쪽에 드는 줄의 수
    bool tellsKey(const KeyPress&) const override;
    bool completes() const;  // Tab 이 자동 완성의 것이다
    bool autoSuggestions = true, saveDrafts = false, advancedTooltips = false;
    HudInput::ChatOptions chat;
    float backgroundOpacity = .5f;
    // 현재 보이는 맨 아래 줄이 0. 수명은 다음 HUD 갱신 전까지.
    std::function<const StyledText*(int row)> visibleLine;
    std::function<std::vector<StyledText>(const ItemStack&)> itemTooltip;
    std::function<void()> openRestrictions, acceptQueued;
private:
    ChatSession& session;
    Hud& hud;
    HudInput view;
    EditBox* input = nullptr;
    std::string initialText, historyBuffer;
    bool sleeping, draft = false, messagesAllowed = true, commandsAllowed = true;
    bool shift = false, allowSuggestions = false, keepSuggestions = false, cycling = false;
    enum class Exit { Interrupted, Closed, Done } exitReason = Exit::Interrupted;
    int historyPos = 0;
    unsigned revision = 0;
    std::vector<StyledText> usage;
    int usageX = 0, usageWidth = 0;
    std::vector<Commands::Suggestion> choices;
    GuiRect popup;
    std::u16string original;
    int start = 0, end = 0, current = 0, offset = 0, lastX = 0, lastY = 0;
    void refresh();
    void sync();
    void show();
    void addSuggestions();
    void select(int);
    void cycle(int);
    void complete();
    std::string applied() const;
    void drawSuggestions(GuiGraphics&, int, int);
    bool overPopup(int, int) const;
    struct Hit { const Style *click = nullptr, *hover = nullptr; bool queue = false, restriction = false, clipped = false; int row = -1; };
    Hit hit(int x, int y) const;
};
}  // namespace mc
