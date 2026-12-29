#include "edit_screens.h"
#include "chat_link.h"
#include "widgets.h"
#include "item_tooltip.h"
#include "gen/packet_ids.h"
#include <algorithm>

namespace mc::edit {
namespace {

using Pages = std::vector<std::string>;
constexpr auto writableKey = "minecraft:writable_book_content";

const Nbt& unwrapped(const Nbt& n) {
    return n.fields.size() == 1 && n.fields.front().first.empty() ? n.fields.front().second : n;
}
template<class Add> void readPages(const Nbt* content, bool filtered, Add add) {
    const auto* pages = content ? content->find("pages") : nullptr;
    if (!pages) return;
    for (const auto& page : pages->list) {
        const auto& value = unwrapped(page);
        const auto* text = filtered ? value.find("filtered") : nullptr;
        if (!text) text = value.find("raw");
        add(text ? *text : value);
    }
}

void bookBackground(ScreenHost& host, GuiGraphics& g, int left) {
    g.nextStratum();
    host.transparentBackground(g);
    g.blit("minecraft:textures/gui/book.png", left, 2, left + 192, 194, 0, .75f, 0, .75f);
    g.nextStratum();
}

class PageArrow final : public Button {
    bool audible;
    void turn(InputMods mods) {
        if (audible && host.sound) host.sound("minecraft:item.book.page_turn", .25f, 1);
        activate(mods);
    }
public:
    PageArrow(ScreenHost& h, GuiRect area, bool forward, bool sound, std::function<void()> callback)
        : Button(h, area, {}, std::move(callback)), audible(sound) {
        kind = Image;
        sprite = forward ? "widget/page_forward" : "widget/page_backward";
        spriteHighlighted = sprite + "_highlighted";
    }
    bool pressed(const MousePress& e) override {
        if (e.button == 1 && enabled() && contains(e.x, e.y)) turn(e.mods);
        return false;  // 쪽을 넘겨도 쓰던 글칸에 포커스를 둔다.
    }
    bool key(const KeyPress& e) override {
        if (!enabled() || (e.code != 13 && e.code != 32 && e.code != 1073741912)) return false;
        turn(e.mods);
        return true;
    }
};

class Book : public WidgetScreen {
    bool inGameUi() const override { return true; }
protected:
    int page = 0, left = 0, indicatorX = 0;
    StyledText indicator;
    Button *forward = nullptr, *back = nullptr;

    using WidgetScreen::WidgetScreen;
    virtual void turn(int step) = 0;

    void controls(bool editing, bool audible) {
        auto arrow = [&](bool next) {
            return &add<PageArrow>({left + (next ? 116 : 43), 159, 23, 13}, next, audible, [this, next] { turn(next ? 1 : -1); });
        };
        if (editing) back = arrow(false);
        forward = arrow(true);
        if (!editing) back = arrow(false);
    }
    void update(int count, bool editing = false) {
        back->visible = page > 0;
        forward->visible = editing ? MC < 260400 || page < 99 : page + 1 < count;
        auto value = Component::translatable("book.pageIndicator", {Component::literal(std::to_string(page + 1)),
                                                                    Component::literal(std::to_string(std::max(count, 1)))});
        value.style.color = value.style.shadowColor = 0;
        indicator = visualOrder(flatten(value, *host.language));
        indicatorX = left + 148 - host.font->width(indicator);
    }

public:
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        left = (w - 192) / 2;
    }
    bool key(const KeyPress& e) override {
        if (e.code == 1073741899 || e.code == 1073741902) {
            turn(e.code == 1073741899 ? -1 : 1);
            return true;
        }
        return WidgetScreen::key(e);
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        bookBackground(host, g, left);
        drawWidgets(g, x, y, partial);
        g.text(indicator, indicatorX, 18, 0xffffffff);
    }
};

class ReaderScreen final : public Book {
    bool filtered;
    ChatSession* chat;
    int container;
    int lastState = -1, lastPage = -1;
    std::vector<Component> pages;
    std::vector<StyledText> lines;
    struct Region {
        int x0, x1, y;
        const Style* style;
    };
    std::vector<Region> regions;

    void load(const ItemStack& stack) {
        pages.clear();
        const auto* written = stack.component("minecraft:written_book_content");
        readPages(written ? written : stack.component(writableKey), filtered, [&](const Nbt& tag) {
            pages.push_back(written ? Component::fromNbt(tag) : Component::literal(tag.text));
        });
    }
    void updatePage() {
        page = std::clamp(page, 0, std::max(0, int(pages.size()) - 1));
        update(int(pages.size()));
        lines.clear();
        regions.clear();
        if (pages.empty()) return;
        Style paper;
        paper.color = paper.shadowColor = 0;
        auto& value = pages[page];
        value.style = value.style.over(paper);
        lines = host.font->split(flatten(value, *host.language), 114);
        if (lines.size() > 14) lines.resize(14);
        int y = 32;
        for (const auto& line : lines) {
            StyledText prefix;
            for (std::size_t i = 0; i < line.size(); ++i) {
                const auto& style = line[i].style;
                if (!style.clickEvent && !style.hoverEvent) continue;
                // 팩 글꼴에는 소수 폭이 있어 구간별로 반올림하면 경계가 어긋난다.
                while (prefix.size() < i) prefix.push_back(line[prefix.size()]);
                const int x = left + 36 + host.font->width(prefix);
                prefix.push_back(line[i]);
                regions.push_back({x, left + 36 + host.font->width(prefix), y, &style});
            }
            y += 9;
        }
    }
    const Style* at(int x, int y) const {
        for (const auto& r : regions) if (x >= r.x0 && x < r.x1 && y >= r.y && y < r.y + 9) return r.style;
        return nullptr;
    }
    void button(int id) {
        if (host.send) host.send(packets::play_out::CONTAINER_BUTTON_CLICK, Writer().varint(container).varint(id));
    }
    void turn(int step) override {
        if (container) button(step > 0 ? 2 : 1);
        else if (page + step >= 0 && page + step < int(pages.size())) {
            page += step;
            updatePage();
        }
    }
    void closeContainer() {
        if (container && host.play.inventory.containerId() == container && host.send) host.play.inventory.close(host.send);
    }
public:
    ReaderScreen(ScreenHost& h, const ItemStack* book, bool filter, ChatSession* session)
        : Book(h), filtered(filter), chat(session), container(book ? 0 : h.play.inventory.containerId()) {
        if (book) load(*book);
    }

    void layout(int w, int h) override {
        Book::layout(w, h);
        const bool take = container && (host.game.gameMode == 0 || host.game.gameMode == 1);
        add<Button>({(w - 200) / 2, 196, take ? 98 : 200, 20}, Component::translatable("gui.done"), [this] { close(); });
        if (take) add<Button>({w / 2 + 2, 196, 98, 20}, Component::translatable("lectern.take_book"), [this] { button(3); });
        controls(false, !container);
        if (!sync(true)) updatePage();
    }
    bool sync(bool force) {
        auto& inv = host.play.inventory;
        if (!container || container != inv.containerId() || !inv.size()) return false;
        if (force || lastState != inv.stateId()) {
            load(inv.slot(0));
            lastState = inv.stateId();
        } else if (lastPage == inv.data(0)) return false;
        page = lastPage = inv.data(0);
        updatePage();
        return true;
    }
    void tick() override { sync(false); }
    void close() override {
        closeContainer();
        WidgetScreen::close();
    }
    bool pressed(const MousePress& e) override {
        if (e.button == 1) if (const auto* style = at(int(e.x), int(e.y))) if (style->clickEvent) {
            bool exitBook = false;
            if (style->clickEvent->string("action") == "run_command") {
                closeContainer();
                if (chat) {
                    auto command = style->clickEvent->string("command");
                    if (!command.empty() && command.front() == '/') command.erase(0, 1);
                    const auto check = chat->commands.check(host.game, command);
                    exitBook = check.valid && !check.restricted && !check.message;
                }
            }
            const int result = chatClick(host, *style, false, {}, chat);
            if (result == 0 && exitBook) WidgetScreen::close();
            if (result > 0 && result - 1 != page) {
                if (container) button(int(99u + unsigned(result)));
                else {
                    page = result - 1;
                    updatePage();
                }
            }
            return true;
        }
        return Book::pressed(e);
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        Book::draw(g, x, y, partial);
        int top = 32;
        for (const auto& line : lines) {
            g.text(line, left + 36, top, 0xffffffff);
            top += 9;
        }
        if (const auto* style = at(x, y)) chatHover(g, *style, x, y, [this](const ItemStack& item) {
            std::vector<StyledText> result;
            for (const auto& component : itemTooltip(item, false, &host.game.registries, host.game.gameMode == 1))
                result.push_back(visualOrder(flatten(component, *host.language)));
            return result;
        });
    }
};

struct Draft {
    int hand;
    Pages pages;
    int page = 0;
    std::string title;
    void save(ScreenHost& h, bool signing) {
        auto& inventory = h.play.inventory;
        Writer out;
        out.varint(hand ? 40 : inventory.selected());
        // 서명 시에는 맨 뒤 빈 쪽까지 남긴다.
        if (!signing) {
            while (!pages.empty() && pages.back().empty()) pages.pop_back();
            auto& stack = inventory.hand(hand);
            if (!stack.empty()) {
                Nbt content, list;
                content.type = Nbt::Compound;
                list.type = Nbt::List;
                for (const auto& value : pages) {
                    Nbt raw, entry;
                    raw.type = Nbt::String;
                    raw.text = value;
                    entry.type = Nbt::Compound;
                    entry.fields.emplace_back("raw", std::move(raw));
                    list.list.push_back(std::move(entry));
                }
                if (!pages.empty()) content.fields.emplace_back("pages", std::move(list));
                stack.components[writableKey] = std::move(content);
            }
        }
        out.varint(int(pages.size()));
        for (const auto& value : pages) out.utf(value);
        out.boolean(signing);
        if (signing) {
            std::string_view value(title);
            while (!value.empty() && std::uint8_t(value.front()) <= 32) value.remove_prefix(1);
            while (!value.empty() && std::uint8_t(value.back()) <= 32) value.remove_suffix(1);
            out.utf(value);
        }
        if (h.send) h.send(packets::play_out::EDIT_BOOK, out);
    }
};

bool blankTitle(const std::string& value) {
    for (auto c : utf32(value)) {
        if ((c >= 9 && c <= 13) || (c >= 28 && c <= 32) || c == 0xa0 || c == 0x1680 || c == 0x3000 ||
            (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f) continue;
        return false;
    }
    return true;
}

class TitleEditor final : public WidgetScreen {
    bool inGameUi() const override { return true; }
    std::shared_ptr<Draft> draft;
    EditBox* title = nullptr;
    StyledText header, author;
    std::vector<StyledText> warning;
    void finalize() {
        draft->title = title->value();
        draft->save(host, true);
        close();
    }
    void cancel();

public:
    TitleEditor(ScreenHost& h, std::shared_ptr<Draft> book) : WidgetScreen(h), draft(std::move(book)) {}
    void layout(int w, int h) override {
        Screen::layout(w, h);
        if (title) draft->title = title->value();
        clearWidgets();
        title = &add<EditBox>({(w - 114) / 2 - 3, 50, 114, 20}, Component::translatable("book.sign.titlebox"));
        title->setMaxLength(15);
        title->bordered = title->textShadow = false;
        title->centered = true;
        title->color = 0xff000000;
        auto& ok = add<Button>({w / 2 - 100, 196, 98, 20}, Component::translatable("book.finalizeButton"), [this] { finalize(); });
        ok.active = false;
        title->responder = [&ok](const std::string& value) { ok.active = !blankTitle(value); };
        title->setValue(draft->title);
        add<Button>({w / 2 + 2, 196, 98, 20}, Component::translatable("gui.cancel"), [this] { cancel(); });
        setFocus(title);
        const auto& players = host.game.players;
        const auto owner = players.find(host.game.myUuid);
        auto name = Component::translatable("book.byAuthor", {Component::literal(owner == players.end() ? "" : owner->second.profile.string("name"))});
        name.style.color = 0x555555;
        author = visualOrder(flatten(name, *host.language));
        header = visualOrder(flatten(Component::translatable("book.editTitle"), *host.language));
        warning.clear();
    }
    bool key(const KeyPress& e) override {
        if (title->focused && !title->value().empty() && (e.code == 13 || e.code == 1073741912)) {
            finalize();
            return true;
        }
        return WidgetScreen::key(e);
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        int left = (width - 192) / 2;
        bookBackground(host, g, left);
        drawWidgets(g, x, y, partial);
        left += 36;
        g.text(header, left + (114 - g.font.width(header)) / 2, 34, 0xff000000, false);
        g.text(author, left + (114 - g.font.width(author)) / 2, 60, 0xff000000, false);
        if (warning.empty()) warning = g.font.split(flatten(Component::translatable("book.finalizeWarning"), g.language), 114);
        int top = 82;
        for (const auto& line : warning) {
            g.text(line, left, top, 0xff000000, false);
            top += 9;
        }
        title->drawPreedit(g);
    }
};

class PaperField final : public MultiLineEditBox {
public:
    using MultiLineEditBox::MultiLineEditBox;
    void render(GuiGraphics& g, int x, int y, float partial) override {
        // 공용 글칸에는 커서색 설정이 없다. 종이에서는 검은색 커서를 쓴다.
        const auto start = focusTime;
        const bool visibleCursor = focused && (now() - start) / 300 % 2 == 0;
        focusTime = now() - 450;
        MultiLineEditBox::render(g, x, y, partial);
        focusTime = start;
        if (!visibleCursor || caret.y + 9 - scroll < box.y || caret.y - scroll > box.bottom()) return;
        g.enableScissor(box.x + 1, box.y + 1, box.right() - 1, box.bottom() - 1);
        g.push();
        g.translate(0, -float(scroll));
        if (pos == length()) g.text("_", caret.x, caret.y, color, false);
        else g.fill(caret.x, caret.y - 1, caret.x + 1, caret.y + 10, color);
        g.pop();
        g.disableScissor();
    }
};

class BookEditor final : public Book {
    std::shared_ptr<Draft> draft;
    MultiLineEditBox* field = nullptr;

    void turn(int step) override {
        auto& pages = draft->pages;
        if (step < 0 && !page) return;
        if (page + step == int(pages.size()) && pages.size() < 100) pages.emplace_back();
        page = draft->page = std::min(page + step, int(pages.size()) - 1);
        field->maxLines = 0;  // 이미 적힌 글은 새 팩으로 넘쳐도 지우지 않는다.
        field->setValue(pages[page]);
        field->maxLines = 14;
        update(int(pages.size()), true);
    }
public:
    BookEditor(ScreenHost& h, std::shared_ptr<Draft> book) : Book(h), draft(std::move(book)) { page = draft->page; }
    void layout(int w, int h) override {
        Book::layout(w, h);
        field = &add<PaperField>({(w - 114) / 2 - 8, 28, 122, 134});
        field->bordered = field->showLimit = field->textShadow = false;
        field->color = 0xff000000;
        field->setMaxLength(1024);
        field->responder = [this](const std::string& text) { draft->pages[page] = text; };
        controls(true, true);
        turn(0);
        add<Button>({w / 2 - 100, 196, 98, 20}, Component::translatable("book.signButton"), [this] {
            host.open(std::make_unique<TitleEditor>(host, draft));
        });
        add<Button>({w / 2 + 2, 196, 98, 20}, Component::translatable("gui.done"), [this] {
            close();
            draft->save(host, false);
        });
        setFocus(field);
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        Book::draw(g, x, y, partial);
        field->drawPreedit(g);
    }
};

void TitleEditor::cancel() {
    draft->title = title->value();
    host.open(std::make_unique<BookEditor>(host, draft));
}

}  // namespace

std::unique_ptr<Screen> bookView(ScreenHost& h, const ItemStack& item, bool filtered, ChatSession* chat) {
    return std::make_unique<ReaderScreen>(h, &item, filtered, chat);
}
std::unique_ptr<Screen> lectern(ScreenHost& h, bool filtered, ChatSession* chat) {
    return std::make_unique<ReaderScreen>(h, nullptr, filtered, chat);
}
std::unique_ptr<Screen> bookEdit(ScreenHost& h, int hand, bool filtered) {
    auto draft = std::make_shared<Draft>();
    draft->hand = hand;
    readPages(h.play.inventory.hand(hand).component(writableKey), filtered, [&](const Nbt& tag) { draft->pages.push_back(tag.text); });
    if (draft->pages.empty()) draft->pages.emplace_back();
    return std::make_unique<BookEditor>(h, std::move(draft));
}

bool handle(ScreenHost& h, const InteractionEvent& event, bool filtered) {
    if (event.kind != InteractionEvent::ItemUsed || !h.open) return false;
    const auto& stack = h.play.inventory.hand(event.hand);
    if (stack.item != "minecraft:writable_book" || !stack.component(writableKey)) return false;
    h.open(bookEdit(h, event.hand, filtered));
    return true;
}

bool handle(ScreenHost& h, const Packet& packet, bool filtered, ChatSession* chat) {
    using namespace packets::play_in;
    Reader r(packet.body);
    std::unique_ptr<Screen> screen;
    switch (packet.id) {
        case OPEN_SIGN_EDITOR: {
            auto pos = World::unpacked(r.i64());
            screen = sign(h, pos, r.varint() == 1, filtered);
            break;
        }
        case OPEN_BOOK: {
            const auto& stack = h.play.inventory.hand(r.varint() == 1);
            if (stack.component(writableKey) || stack.component("minecraft:written_book_content"))
                screen = bookView(h, stack, filtered, chat);
            break;
        }
        case OPEN_SCREEN:
            if (h.play.inventory.type() != "minecraft:lectern" || h.play.inventory.containerId() != r.varint()) return false;
            screen = lectern(h, filtered, chat);
            break;
        default: return false;
    }
    if (screen && h.open) h.open(std::move(screen));
    return true;
}

bool updateLectern(Screen& screen, const Packet& packet) {
    using namespace packets::play_in;
    if (packet.id != CONTAINER_SET_CONTENT && packet.id != CONTAINER_SET_DATA && packet.id != CONTAINER_SET_SLOT) return false;
    auto* book = dynamic_cast<ReaderScreen*>(&screen);
    return book && book->sync(packet.id != CONTAINER_SET_DATA);
}

}  // namespace mc::edit
