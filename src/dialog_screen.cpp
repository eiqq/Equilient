#include "dialog_screen.h"
#include "chat_link.h"
#include "gen/packet_ids.h"
#include "item_tooltip.h"
#include "menu_screens.h"
#include "widgets.h"

#include <algorithm>
#include <cmath>
#include <fstream>

namespace mc {
namespace {

using Ptr = std::unique_ptr<Screen>;
using Tag = Nbt;
using C = Component;
const std::string registry = "minecraft:dialog";

const Tag& field(const Tag& data, std::string_view key) {
    const Tag* found = data.find(key);
    if (!found) throw ProtocolError("대화 상자에 필드가 없음: " + std::string(key));
    return *found;
}
C label(const Tag& data, std::string_view key) { return C::fromNbt(field(data, key)); }
C externalTitle(const Tag& data) { return label(data, data.find("external_title") ? "external_title" : "title"); }
Tag stringTag(std::string text) {
    Tag result;
    result.type = Tag::String;
    result.text = std::move(text);
    return result;
}
const Tag& resolve(const Registries& reg, const Tag& data) {
    if (data.type != Tag::String) return data;
    if (const auto* dialog = reg.value(registry, reg.id(registry, data.text))) return *dialog;
    throw ProtocolError("모르는 대화 상자: " + data.text);
}
int dimension(const Tag& data, int fallback = 150, const char* key = "width", int max = 1024) {
    int size = data.i32(key, fallback);
    if (size <= 0 || size > max) throw ProtocolError("대화 상자 크기 범위 초과");
    return size;
}
std::string kind(const Tag& data) { return fullId(data.string("type")); }

#if MC >= 260400
bool hasEmail(std::string_view text) {  // EMAIL_PREDICATE: \S*\w@\w\S*\.\S+
    const auto space = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    const auto word = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
    for (std::size_t i = 1; i + 1 < text.size(); ++i) if (text[i] == '@' && word(text[i - 1]) && word(text[i + 1]))
        for (std::size_t j = i + 2; j + 1 < text.size() && !space(text[j]); ++j) if (text[j] == '.' && !space(text[j + 1])) return true;
    return false;
}
#endif

// 템플릿은 따옴표를 추가하지 않고 양쪽 따옴표를 모두 이스케이프한다.
std::string escapeText(std::string_view s) {
    std::string out;
    constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned char ch : s) {
        switch (ch) {
            case '"': case '\'': case '\\': out += '\\'; out += char(ch); break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            case '\r': out += "\\r"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (ch < 32) { out += "\\x"; out += hex[ch / 16]; out += hex[ch % 16]; }
                else out += char(ch);
        }
    }
    return out;
}

std::string scaledText(float value) {
    if (value >= -2147483648.0f && value < 2147483648.0f && float(int(value)) == value) return std::to_string(int(value));
    if (value == 2147483648.0f) return "2147483647";
    return javaText(value);
}

struct Range {
    float start, end, initial, step;
    explicit Range(const Tag& data)
        : start(float(field(data, "start").number())), end(float(field(data, "end").number())),
          initial(float(data.number("initial", (start + end) / 2))), step(float(data.number("step"))) {}
    float normalize(float v) const { return start == end ? .5f : (v - start) / (end - start); }
    float scaled(double fraction) const {
        float v = start + float(fraction) * (end - start);
        if (step <= 0) return v;
        // 간격의 기준은 범위 끝이 아니라 최초 선택값이다.
        double delta = double((v - initial) / step);
        if (std::isnan(delta)) delta = 0;
        int steps = int(std::clamp(std::floor(delta + .5), -2147483648.0, 2147483647.0));
        float pos = normalize(initial + float(steps) * step);
        if (pos < 0 || pos > 1) steps -= (steps > 0) - (steps < 0);
        return initial + float(steps) * step;
    }
};

struct Input {
    const Tag* data;
    Widget* widget;
    std::string name;
    Tag value(bool substitute) const {
        if (auto* edit = dynamic_cast<EditBox*>(widget)) return stringTag(substitute ? escapeText(edit->value()) : edit->value());
        Tag out;
        if (auto* checkbox = dynamic_cast<Checkbox*>(widget)) {
            if (substitute) return stringTag(checkbox->selected ? data->string("on_true", "true") : data->string("on_false", "false"));
            out.type = Tag::Byte;
            out.integer = checkbox->selected;
        } else if (auto* slider = dynamic_cast<Slider*>(widget)) {
            float number = Range(*data).scaled(slider->value);
            if (substitute) return stringTag(scaledText(number));
            out.type = Tag::Float;
            out.real = double(number) + 0.0;
        } else {
            auto& cycle = static_cast<CycleButton&>(*widget);
            const auto& option = field(*data, "options").list.at(std::size_t(cycle.index));
            return stringTag(option.type == Tag::String ? option.text : option.string("id"));
        }
        return out;
    }
};

std::string expand(const std::string& text, const std::vector<Input>& inputs) {
    std::string out;
    std::size_t pos = 0;
    for (;;) {
        auto at = text.find("$(", pos);
        out.append(text, pos, at - pos);
        if (at == std::string::npos) break;
        pos = text.find(')', at + 2);
        if (pos == std::string::npos) throw ProtocolError("닫히지 않은 대화 상자 변수");
        auto name = std::string_view(text).substr(at + 2, pos - at - 2);
        for (auto it = inputs.rbegin(); it != inputs.rend(); ++it)
            if (it->name == name) { out += it->value(true).text; break; }
        ++pos;
        if (out.size() > 6000000) throw ProtocolError("대화 상자 명령이 너무 김");
    }
    if (utf16(out).size() > 2000000) throw ProtocolError("대화 상자 명령이 너무 김");
    return out;
}

Style clickEvent(const Tag& action, std::string name, const std::vector<Input>& inputs) {
    auto event = std::make_shared<Tag>(action);
    if (name == "dynamic/custom") {
        Tag payload;
        if (const auto* data = action.find("additions")) payload = *data;
        payload.type = Tag::Compound;
        for (const auto& input : inputs) {
            auto& fields = payload.fields;
            auto it = std::find_if(fields.begin(), fields.end(), [&](const auto& pair) { return pair.first == input.name; });
            if (it != fields.end()) it->second = input.value(false);
            else fields.emplace_back(input.name, input.value(false));
        }
        event->fields.emplace_back("payload", std::move(payload));
        name = "custom";
    }
    event->fields.emplace_back("action", stringTag(std::move(name)));
    Style style;
    style.clickEvent = std::move(event);
    return style;
}

std::vector<int> orderedTag(const Registries& reg, const DialogOptions& options, const std::string& name) {
    auto it = options.tags.find(fullId(name));
    if (it != options.tags.end()) return it->second;
    if (auto* ids = reg.tag(registry, name)) return {ids->begin(), ids->end()};
    return {};
}

void updateTags(Reader in, DialogOptions& options) {
    for (int n = wire::count(in); n > 0; --n) {
        bool dialog = wire::id(in) == registry;
        if (dialog) options.tags.clear();
        for (int m = wire::count(in); m > 0; --m) {
            auto key = wire::id(in);
            auto* ids = dialog ? &options.tags[key] : nullptr;
            for (int k = wire::count(in); k > 0; --k) {
                int id = in.varint();
                if (ids) ids->push_back(id);
            }
        }
    }
}

bool allowedUrl(const std::string& url) {
    // OS에 넘기기 전에 서버가 보낸 주소의 프로토콜을 제한한다.
    auto pos = url.find(':');
    if ((pos != 4 && pos != 5) || pos + 1 >= url.size()) return false;
    auto scheme = url.substr(0, pos);
    for (auto& c : scheme) if ('A' <= c && c <= 'Z') c = char(c + 32);
    if (scheme != "http" && scheme != "https") return false;
    for (unsigned char c : url) if (c <= 32 || c == 127 || std::string_view("\\\"<>^`{}|").find(char(c)) != std::string_view::npos) return false;
    constexpr std::string_view hex = "0123456789abcdefABCDEF";
    for (auto i = url.find('%'); i != std::string::npos; i = url.find('%', i + 3))
        if (i + 2 >= url.size() || hex.find(url[i + 1]) == hex.npos || hex.find(url[i + 2]) == hex.npos) return false;
    return true;
}

void updateLinks(Reader in, DialogOptions& options) {
    static const auto labels = [] {
        std::vector<std::string> values;
        std::ifstream stream("data/menu_links.tsv");
        int id;
        std::string key;
        while (stream >> id >> key) {
            if (id != int(values.size())) throw ProtocolError("서버 링크 번호표가 잘못됨");
            values.push_back(key);
        }
        return values;
    }();
    options.links.clear();
    options.bugReport.clear();
    for (int n = wire::count(in); n > 0; --n) {
        C text;
        bool report = false;
        if (in.boolean()) {
            int id = in.varint();
            report = id == 0;
            if (labels.empty()) throw ProtocolError("서버 링크 번호표를 열 수 없음");
            text = C::translatable(labels[id < 0 || id >= int(labels.size()) ? 0 : id]);
        } else text = C::fromNbt(readTag(in));
        auto url = in.utf();
        if (allowedUrl(url)) {
            if (report && options.bugReport.empty()) options.bugReport = url;
            options.links.push_back({std::move(text), std::move(url)});
        }
    }
}

class Waiting final : public WidgetScreen {
    Button* back;
    int ticks = 0;
    bool inWorld;
    TextLabel title;
    const Component* screenTitle() const override { return &title.message; }
public:
    Ptr previous;
    Waiting(ScreenHost& owner, Ptr prev, bool world)
        : WidgetScreen(owner), inWorld(world), title(owner, {}, C::translatable("gui.waitingForResponse.title")), previous(std::move(prev)) {
        back = &add<Button>({}, C{}, [this] { close(); });
        escapeCloses = back->visible = back->active = false;
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        title.box = {std::max(0, w - title.box.w) / 2, 12, title.box.w, 9};
        back->box = {std::max(0, w - 200) / 2, std::min(63, h - 20), 200, 20};
    }
    void tick() override {
        if (back->active || ticks++ % 20 != 0) return;
        int seconds = (ticks - 1) / 20;
        back->visible = seconds >= 1;
        if (seconds == 5) {
            back->message = C::translatable("gui.back");
            back->active = escapeCloses = true;
        } else if (seconds) back->message = C::translatable("gui.waitingForResponse.button.inactive", {C::literal(std::to_string(5 - seconds))});
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        menus::background(host, g, inWorld);
        title.draw(g, x, y, partial);
        drawWidgets(g, x, y, partial);
    }
    void close() override { if (host.open) host.open(std::move(previous)); }
};

class BodyText final : public TextLabel {
    struct ItemHint { GuiRect area; Style style; };
    std::vector<ItemHint> hints;
    bool advanced;
public:
    BodyText(ScreenHost& owner, GuiRect bounds, C text, bool showAdvanced, std::function<void(const Tag*)> action)
        : TextLabel(owner, bounds, std::move(text), true, true), advanced(showAdvanced) {
        showBorder = fillBackground = false;
        onClick = [action = std::move(action)](const Style& style, bool) {
            if (!style.clickEvent) return false;
            action(style.clickEvent.get());
            return true;
        };
        if (!host.font || !host.language) return;
        auto parts = flatten(message, *host.language);
        // 공유 위젯의 일반 풍선 도움말에 아이템 해석을 보탠다.
        auto rows = host.font->split(parts, box.w - 8);
        int maxWidth = 0, top = padding;
        for (const auto& row : rows) {
            int pixels = host.font->width(row);
            maxWidth = std::max(maxWidth, pixels);
            int left = box.w / 2 - pixels / 2;
            for (const auto& run : row) {
                int right = left + host.font->width(StyledText{run});
                const auto& hover = run.style.hoverEvent;
                if (hover && (hover->string("action") == "show_item" || (advanced && hover->string("action") == "show_entity")))
                    hints.push_back({{left, top, right - left, 9}, run.style});
                left = right;
            }
            top += 9;
        }
        box.h = 8 + 9 * int(host.font->splitLines(std::move(parts), std::min(maxWidth, box.w - 8)).size());
    }
    void render(GuiGraphics& g, int x, int y, float partial) override {
        TextLabel::render(g, x, y, partial);
        if (!hovered) return;
        for (const auto& hint : hints) {
            int u = x - box.x, v = y - box.y;
            auto area = hint.area;
            if (u < area.x || u >= area.right() || v < area.y || v >= area.bottom()) continue;
            chatHover(g, hint.style, x, y, [&](const ItemStack& stack) {
                std::vector<StyledText> result;
                for (const auto& line : itemTooltip(stack, advanced, &host.game.registries)) result.push_back(visualOrder(flatten(line, g.language)));
                return result;
            }, advanced);
        }
    }
};

class BodyItem final : public Widget {
    ItemStack stack;
    bool decorations, showTooltip, advanced;
public:
    BodyItem(ScreenHost& owner, GuiRect bounds, const Tag& data, bool showAdvanced)
        : Widget(owner, bounds), stack(itemFromNbt(field(data, "item"))),
          decorations(data.i32("show_decorations", 1) != 0), showTooltip(data.i32("show_tooltip", 1) != 0), advanced(showAdvanced) {}
    void render(GuiGraphics& g, int x, int y, float partial) override {
        g.item(stack, box.x, box.y);
        if (decorations) g.itemDecorations(stack, box.x, box.y, host.play.inventory.cooldownPercent(stack, partial));
        if (focused) g.outline(box.x, box.y, box.w, box.h, 0xffffffff);
        if (showTooltip && hovered) drawItemTooltip(g, stack, x, y, advanced, &host.game.registries);
    }
};

class BodyScroll final : public ScrollArea {
public:
    explicit BodyScroll(ScreenHost& owner) : ScrollArea(owner, {}) {
        border = false;
        scrollRate = 10;
    }
    using ScrollArea::drawScrollbar;
    bool draggingBar() const { return scrolling; }
};

enum class After { Close, Stay, Wait };

class Dialog final : public WidgetScreen {
    struct Cell { int x, y, rowWidth; };
    Tag data;
    DialogOptions options;
    TextLabel title;
    const Component* screenTitle() const override { return &title.message; }
    const Tag* cancel = nullptr;
    After after = After::Close;
    std::vector<Input> inputs;
    BodyScroll scroll;
    std::vector<Cell> cells;
    int bodyWidth = 0, bodyHeight = 0;
    int footerWidth = 0, footerHeight = 33;
    Button* warning = nullptr;
    Ptr overlay;
    bool dismiss = false;
    void init();
    void addBody(const Tag& entry);
    void addInput(const Tag& entry);
    void addActions(const std::string& type);
    void addFooter(const Tag* button);
    void finishRow(std::size_t start, int w, int h);
    Button& actionButton(const Tag* button);
    void positionBody();
    void setScroll(double value);
    void run(const Tag* action, After next);
    void finish(After next);
    void command(std::string text, After next);
    void url(const std::string& address, After next);
    void modal(Ptr child, bool warn = false);
    bool overlayEvent(bool result);
public:
    Ptr previous;
    bool warningOpen = false, cleared = false;
    Dialog(ScreenHost& owner, const Tag& value, DialogOptions config, Ptr prev)
        : WidgetScreen(owner), data(value), options(std::move(config)), title(owner, {}, label(data, "title")), scroll(owner), previous(std::move(prev)) {
        escapeCloses = data.i32("can_close_with_escape", 1) != 0;
        auto behavior = data.string("after_action", "close");
        if (behavior == "none") after = After::Stay;
        else if (behavior == "wait_for_response") after = After::Wait;
        else if (behavior != "close") throw ProtocolError("모르는 대화 상자 동작");
        if (after == After::Stay && data.i32("pause", 1)) throw ProtocolError("멈춘 대화 상자를 계속 열 수 없음");
    }
    bool showingDialog() const { return !overlay || warningOpen; }
    void refresh(const DialogOptions& updated) {
        options.links = updated.links;
        options.tags = updated.tags;
    }
    void layout(int, int) override;
    void draw(GuiGraphics&, int, int, float) override;
    void tick() override { if (overlay) overlay->tick(); }
    void close() override { run(cancel, After::Close); }
    void moved(double x, double y) override { if (overlay) overlay->moved(x, y); else WidgetScreen::moved(x, y); }
    bool pressed(const MousePress&) override;
    bool released(const MousePress&) override;
    bool dragged(const MousePress&, double, double) override;
    bool scrolled(double, double, double, double) override;
    bool key(const KeyPress&) override;
    bool keyUp(const KeyPress& e) override { return overlay ? overlay->keyUp(e) : WidgetScreen::keyUp(e); }
    bool typed(std::uint32_t c) override { return overlay ? overlay->typed(c) : WidgetScreen::typed(c); }
    void preedit(const std::optional<Preedit>& e) override { if (overlay) overlay->preedit(e); else WidgetScreen::preedit(e); }
    std::optional<GuiRect> textArea() const override { return overlay ? overlay->textArea() : WidgetScreen::textArea(); }
};

void Dialog::finishRow(std::size_t start, int w, int h) {
    if (start) bodyHeight += 10;
    for (auto i = start; i < children.size(); ++i) {
        const auto& box = children[i]->box;
        cells.push_back({box.x, bodyHeight + box.y, w});
    }
    bodyWidth = std::max(bodyWidth, w);
    bodyHeight += h;
}

void Dialog::addBody(const Tag& entry) {
    auto first = children.size();
    auto text = [&](const Tag& part, int x) -> BodyText& {
        bool wrapped = part.find("contents") != nullptr;
        auto contents = C::fromNbt(wrapped ? field(part, "contents") : part);
        return add<BodyText>({x, 0, wrapped ? dimension(part, 200) : 200, 0}, std::move(contents), options.advancedTooltips,
                             [this](const Tag* event) { run(event, after); });
    };
    if (kind(entry) == "minecraft:plain_message") {
        auto& widget = text(entry, 0);
        finishRow(first, widget.box.w, widget.box.h);
    } else if (kind(entry) == "minecraft:item") {
        auto& item = add<BodyItem>({0, 0, dimension(entry, 16, "width", 256), dimension(entry, 16, "height", 256)}, entry, options.advancedTooltips);
        int w = item.box.w, h = item.box.h;
        if (const auto* description = entry.find("description")) {
            auto& body = text(*description, w + 2);
            w += body.box.w + 2;
            h = std::max(h, body.box.h);
            item.box.y = (h - item.box.h + 1) / 2;
            body.box.y = (h - body.box.h + 1) / 2;
        }
        finishRow(first, w, h);
    } else throw ProtocolError("모르는 대화 상자 본문");
}

void Dialog::addInput(const Tag& entry) {
    auto first = children.size();
    auto type = kind(entry);
    auto caption = label(entry, "label");
    bool visible = entry.i32("label_visible", 1) != 0;
    int w = dimension(entry, 200);
    GuiRect box{0, 0, w, 20};
    if (type == "minecraft:boolean") {
        box.w = 21 + widgets::width(host, caption);
        add<Checkbox>(box, std::move(caption), entry.i32("initial") != 0);
    } else if (type == "minecraft:single_option") {
        std::vector<C> values;
        int initial = -1;
        for (const auto& option : field(entry, "options").list) {
            if (option.i32("initial")) {
                if (initial >= 0) throw ProtocolError("초기 선택지가 여럿임");
                initial = int(values.size());
            }
            if (option.find("display")) values.push_back(label(option, "display"));
            else values.push_back(C::literal(option.type == Tag::String ? option.text : option.string("id")));
        }
        if (values.empty()) throw ProtocolError("대화 상자에 선택지가 없음");
        add<CycleButton>(box, std::move(caption), std::move(values), std::max(0, initial)).valueOnly = !visible;
    } else if (type == "minecraft:number_range") {
        Range range(entry);
        if ((entry.find("step") && range.step <= 0) || (entry.find("initial") &&
            (range.initial < std::min(range.start, range.end) || range.initial > std::max(range.start, range.end))))
            throw ProtocolError("대화 상자 범위 설정이 잘못됨");
        auto& slider = add<Slider>(box, C{}, range.normalize(range.initial));
        auto format = entry.string("label_format", "options.generic_value");
        slider.onChange = [range, caption, format, &slider](double v) {
            slider.message = C::translatable(format, {caption, C::literal(scaledText(range.scaled(v)))});
        };
        slider.onChange(slider.value);
    } else if (type == "minecraft:text") {
        if (visible) {
            add<TextLabel>({0, 0, widgets::width(host, caption), 9}, caption);
            box.y = 13;
        }
        EditBox* edit;
        if (const Tag* multi = entry.find("multiline")) {
            int lines = multi->i32("max_lines");
            if (multi->find("max_lines") && lines <= 0) throw ProtocolError("대화 상자 줄 수 제한이 잘못됨");
            int h = std::min(512, 8 + 9 * std::clamp(lines ? lines : 4, 1, 57));
            box.h = dimension(*multi, h, "height", 512);
            auto& control = add<MultiLineEditBox>(box);
            control.maxLines = lines;
            edit = &control;
        } else edit = &add<EditBox>(box, std::move(caption));
        auto initial = entry.string("initial");
        int limit = entry.i32("max_length", 32);
        if (limit <= 0 || int(utf16(initial).size()) > limit) throw ProtocolError("대화 상자 글자 수 제한이 잘못됨");
        edit->setMaxLength(limit);
        edit->setValue(initial);
#if MC >= 260400
        edit->responder = [edit](const std::string& text) {  // InputControlHandlers.checkForSignsOfPII: 한 번 걸리면 지워도 그대로다
            if (!hasEmail(text)) return;
            edit->color = 0xffff0000;
            edit->tooltip = C::translatable("menu.custom_screen_info.input.tooltip");
            edit->tooltip->style.color = 0xff5555;
        };
#endif
    } else throw ProtocolError("모르는 대화 상자 입력");
    auto* control = children.back().get();
    inputs.push_back({&entry, control, field(entry, "key").text});
    finishRow(first, std::max(control->box.w, children[first]->box.w), control->box.bottom());
}

Button& Dialog::actionButton(const Tag* button) {
    auto* action = button ? button->find("action") : nullptr;
    auto message = button ? label(*button, "label") : C::translatable("gui.ok");
    auto& result = add<Button>({0, 0, button ? dimension(*button) : 150, 20}, std::move(message), [this, action] { run(action, after); });
    if (button && button->find("tooltip")) result.tooltip = label(*button, "tooltip");
    return result;
}

void Dialog::addActions(const std::string& type) {
    auto start = children.size();
    int columns = data.i32("columns", 2);
    if (columns <= 0) throw ProtocolError("대화 상자 열 수가 잘못됨");
    if (type == "minecraft:multi_action") {
        for (const auto& button : field(data, "actions").list) actionButton(&button);
    } else {
        GuiRect box{0, 0, dimension(data, 150, "button_width"), 20};
        if (type == "minecraft:server_links") {
            for (const auto& link : options.links)
                add<Button>(box, link.label, [this, address = link.url] { url(address, after); });
        } else if (type == "minecraft:dialog_list") {
            const auto& dialogs = field(data, "dialogs");
            auto addDialog = [&](const Tag& ref) {
                const auto& child = resolve(host.game.registries, ref);
                add<Button>(box, externalTitle(child), [this, ref] {
                    if (host.open) host.open(dialogScreen(host, ref, options, std::move(previous)));
                });
            };
            if (dialogs.type == Tag::List) {
                for (const auto& ref : dialogs.list) addDialog(ref);
            } else if (dialogs.type == Tag::String && dialogs.text.rfind('#', 0) == 0) {
                for (int id : orderedTag(host.game.registries, options, dialogs.text.substr(1)))
                    addDialog(stringTag(host.game.registries.name(registry, id)));
            } else addDialog(dialogs);
        } else throw ProtocolError("모르는 대화 상자 종류");
    }
    // 마지막 불완전한 줄은 열 전체를 차지하는 가로 레이아웃이다.
    int count = int(children.size() - start);
    if (!count) { finishRow(start, 0, 0); return; }
    auto box = [&](int index) -> GuiRect& { return children[start + index]->box; };
    int rows = count / columns, firstShort = rows * columns;
    int shortWidth = -2;
    for (int i = firstShort; i < count; ++i) shortWidth += box(i).w + 2;
    int w = std::max(shortWidth, 0);
    if (rows) {
        std::vector<int> widths(columns);
        for (int i = 0; i < firstShort; ++i) widths[i % columns] = std::max(widths[i % columns], box(i).w);
        int divide = std::max(0, shortWidth - 2 * (columns - 1));
        int carry = 0;
        w = -2;
        for (int col = 0; col < columns; ++col) {
            carry += divide % columns;
            widths[col] = std::max(widths[col], divide / columns + int(carry >= columns));
            if (carry >= columns) carry -= columns;
            w += widths[col] + 2;
        }
        int x = 0;
        for (int i = 0; i < firstShort; ++i) {
            int cell = widths[i % columns];
            if (i % columns == 0) x = 0;
            box(i).x = x + (cell - box(i).w) / 2;
            box(i).y = i / columns * 22;
            x += cell + 2;
        }
    }
    int x = (w - shortWidth) / 2;
    for (int i = firstShort; i < count; ++i) {
        box(i).x = x;
        box(i).y = rows * 22;
        x += box(i).w + 2;
    }
    finishRow(start, w, box(count - 1).bottom());
}

void Dialog::addFooter(const Tag* button) {
    if (footerWidth) footerWidth += 8;
    auto& child = actionButton(button);
    child.box.x = footerWidth;
    footerWidth += child.box.w;
    cancel = button ? button->find("action") : nullptr;
}

void Dialog::init() {
    if (const auto* body = data.find("body")) {
        if (body->type == Tag::List) for (const auto& item : body->list) addBody(item);
        else addBody(*body);
    }
    if (const auto* controls = data.find("inputs")) for (const auto& input : controls->list) addInput(input);
    auto type = kind(data);
    if (type == "minecraft:notice") addFooter(data.find("action"));
    else if (type == "minecraft:confirmation") {
        addFooter(&field(data, "yes"));
        addFooter(&field(data, "no"));
    } else {
        addActions(type);
        if (const auto* exit = data.find("exit_action")) addFooter(exit);
        else footerHeight = 5;
    }
    warning = &add<Button>({0, 0, 20, 20}, C::translatable("menu.custom_screen_info.button_narration"), [this] {
        modal(menus::confirm(host, C::translatable("menu.custom_screen_info.title"), C::translatable("menu.custom_screen_info.contents"),
            [this](bool leave) {
                if (leave) {
                    if (options.disconnectWithReason) options.disconnectWithReason(C::translatable("menu.custom_screen_info.disconnect"));
                    else if (host.disconnect) host.disconnect();
                }
                else if (cleared) finish(After::Close);
                else dismiss = true;
            }, C::translatable("menu.disconnect"), C::translatable("gui.back"), 0, !options.configuration), true);
    });
    warning->kind = Button::Image;
    warning->sprite = "dialog/warning_button";
    warning->spriteHighlighted = "dialog/warning_button_highlighted";
    warning->spriteDisabled = "dialog/warning_button_disabled";
    warning->tabGroup = -10;
    warning->tooltip = C::translatable("menu.custom_screen_info.tooltip");
    if (options.keyboard) setFocus(warning, true, true);
}

void Dialog::positionBody() {
    int left = scroll.box.x + 10, top = scroll.box.y - int(scroll.scroll);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        auto& box = children[i]->box;
        const auto& cell = cells[i];
        box.x = left + (bodyWidth - cell.rowWidth) / 2 + cell.x;
        box.y = top + cell.y;
    }
}
void Dialog::setScroll(double value) {
    auto before = int(scroll.scroll);
    scroll.setScroll(value);
    if (int(scroll.scroll) != before) positionBody();
}
void Dialog::layout(int w, int h) {
    Screen::layout(w, h);
    if (!warning) init();
    title.box = {std::max(0, w - title.box.w - 30) / 2, 13, title.box.w, 9};
    warning->box.x = title.box.right() + 10;
    warning->box.y = 7;
    if (warning->box.right() > w || warning->box.bottom() > h) {
        warning->box.x = std::max(0, w - 40);
        warning->box.y = std::min(5, h);
    }
    int contentHeight = std::min(bodyHeight, std::max(0, h - 33 - footerHeight));
    scroll.box = {std::max(0, w - bodyWidth - 20) / 2, std::min(63, h - footerHeight - contentHeight), bodyWidth + 20, contentHeight};
    scroll.contentHeight = bodyHeight;
    scroll.scrollbarX = scroll.box.right() - 6;
    scroll.setScroll(scroll.scroll);
    positionBody();
    int x = std::max(0, w - footerWidth) / 2;
    for (auto i = cells.size(); i + 1 < children.size(); ++i) {
        auto& box = children[i]->box;
        box.x = x;
        box.y = h - footerHeight + 7;
        x += box.w + 8;
    }
    if (overlay) overlay->layout(w, h);
}

void Dialog::draw(GuiGraphics& g, int x, int y, float partial) {
    if (overlay) { overlay->draw(g, x, y, partial); return; }
    menus::background(host, g, !options.configuration);
    title.draw(g, x, y, partial);
    auto area = scroll.box;
    if (area.h > 0) {
        g.enableScissor(area.x, area.y, area.right(), area.bottom());
        for (std::size_t i = 0; i < cells.size(); ++i) children[i]->draw(g, x, y, partial);
        if (focused()) focused()->drawPreedit(g);
        g.disableScissor();
        scroll.drawScrollbar(g);
    }
    for (auto i = cells.size(); i < children.size(); ++i) children[i]->draw(g, x, y, partial);
}

bool Dialog::pressed(const MousePress& e) {
    options.keyboard = false;
    if (overlay) return overlayEvent(overlay->pressed(e));
    if (scroll.contains(e.x, e.y)) {
        if (e.x >= scroll.scrollbarX && scroll.pressed(e)) return true;
        WidgetScreen::pressed(e);
        return true;
    }
    // 화면 밖으로 밀린 자식이 머리글·바닥글의 클릭을 가로채지 않게 한다.
    for (auto i = cells.size(); i < children.size(); ++i) {
        auto& button = *children[i];
        if (!button.contains(e.x, e.y)) continue;
        if (button.pressed(e)) setFocus(&button);
        return true;
    }
    return false;
}
bool Dialog::released(const MousePress& e) {
    if (overlay) return overlayEvent(overlay->released(e));
    if (scroll.draggingBar()) return scroll.released(e);
    return WidgetScreen::released(e);
}
bool Dialog::dragged(const MousePress& e, double dx, double dy) {
    if (overlay) return overlay->dragged(e, dx, dy);
    if (!scroll.draggingBar()) return WidgetScreen::dragged(e, dx, dy);
    scroll.dragged(e, dx, dy);
    positionBody();
    return true;
}
bool Dialog::scrolled(double x, double y, double dx, double dy) {
    if (overlay) return overlay->scrolled(x, y, dx, dy);
    if (!scroll.contains(x, y)) return false;
    setScroll(scroll.scroll - 10 * dy);
    return true;
}
bool Dialog::key(const KeyPress& e) {
    if (e.key == 43 || (e.key >= 79 && e.key <= 82)) options.keyboard = true;
    if (overlay) return overlayEvent(overlay->key(e));
    auto* before = focused();
    bool result = WidgetScreen::key(e);
    if (!focused() || before == focused()) return result;
    for (std::size_t i = 0; i < cells.size(); ++i) if (children[i].get() == focused()) {
        auto box = focused()->box;
        if (box.y < scroll.box.y) setScroll(scroll.scroll + box.y - scroll.box.y - 10);
        else if (box.bottom() > scroll.box.bottom()) setScroll(scroll.scroll + box.bottom() - scroll.box.bottom() + 10);
        break;
    }
    return result;
}

void Dialog::modal(Ptr child, bool warn) {
    setFocus(nullptr);
    warningOpen = warn;
    overlay = std::move(child);
    overlay->layout(width, height);
    if (options.keyboard) overlay->key({43, 9});
}
bool Dialog::overlayEvent(bool result) {
    // 확인 콜백에서 자기 자신을 지우면 아직 실행 중인 버튼이 무효가 된다.
    if (dismiss) {
        overlay->closed();
        overlay.reset();
        dismiss = warningOpen = false;
    }
    return result;
}
void Dialog::finish(After next) {
    // 같은 화면을 다시 여는 동작도 포커스를 해제해 Enter 재전송을 막는다.
    if (next == After::Stay) {
        setFocus(nullptr);
        dismiss = bool(overlay);
        return;
    }
    if (!host.open) return;
    if (next == After::Close) host.open(std::move(previous));
    else host.open(std::make_unique<Waiting>(host, std::move(previous), !options.configuration));
}

void Dialog::command(std::string text, After next) {
    if (options.configuration) return;
    if (!text.empty() && text.front() == '/') text.erase(0, 1);
    if (host.localCommand(text)) return;
    auto check = options.commands ? options.commands->check(host.game, text) : Commands::Check{};
    auto accept = [this, text, next] {
        if (host.send) host.send(packets::play_out::CHAT_COMMAND, Writer().utf(text));
        finish(next);
    };
    if (check.valid && !check.message && !check.restricted) { accept(); return; }
    bool sign = check.valid && check.message;
    bool suggest = sign && next == After::Close && !previous && options.suggestCommand;
    auto reason = !check.valid ? "parse_errors" : sign ? "signature_required" : "permissions_required";
    auto key = !sign ? "multiplayer.confirm_command.run_command" : suggest ? "multiplayer.confirm_command.suggest_command" : "chat.copy";
    auto highlighted = C::literal(text);
    highlighted.style.color = 0xffff55;
    modal(menus::confirm(host, C::translatable("multiplayer.confirm_command.title"),
        C::translatable(std::string("multiplayer.confirm_command.") + reason, {highlighted}),
        [this, next, text, accept, sign, suggest](bool yes) {
            if (!yes) dismiss = true;
            else if (!sign) accept();
            else if (suggest) options.suggestCommand(text);
            else {
                if (host.copy) host.copy("/" + text);
                finish(next);
            }
        }, C::translatable(key), C::translatable("gui.back")));
}

void Dialog::url(const std::string& address, After next) {
    if (!host.options.chatLinks || !allowedUrl(address)) return;
    if (!host.options.chatLinksPrompt) {  // 묻지 않는 설정이면 상자는 그대로 둔다 (Screen.clickUrlAction)
        if (host.browse) host.browse(address);
        return;
    }
    modal(menus::confirmLink(host, address, false, [this, address, next](bool yes) {
        if (yes && host.browse) host.browse(address);
        finish(next);
    }, !options.configuration));
}

void Dialog::run(const Tag* action, After next) {
    if (!action) { finish(next); return; }
    auto name = action->string("action");
    if (name.empty()) {
        auto id = splitId(action->string("type"));
        if (id.first != "minecraft") throw ProtocolError("모르는 대화 상자 동작");
        name = id.second;
    }
    if (name == "show_dialog") {
        if (host.open) host.open(dialogScreen(host, field(*action, "dialog"), options, std::move(previous)));
        return;
    }
    if (name == "run_command" || name == "dynamic/run_command") {
        command(name == "run_command" ? action->string("command") : expand(action->string("template"), inputs), next);
        return;
    }
    if (name == "open_url") { url(action->string("url"), next); return; }
    if (name != "custom" && name != "dynamic/custom" && name != "copy_to_clipboard" && name != "suggest_command" && name != "change_page")
        throw ProtocolError("모르는 대화 상자 동작");
    auto event = clickEvent(*action, name, inputs);
    auto insert = [this, next](const std::string& value, bool) {
        if (options.insertText && next == After::Close && previous) options.insertText(*previous, value);
    };
    if (options.configuration) {
        ScreenHost config = host;
        config.send = [this](int, const Writer& body) {
            if (options.sendConfiguration) options.sendConfiguration(packets::configuration_out::CUSTOM_CLICK_ACTION, body);
        };
        chatClick(config, event, false, insert);
    } else chatClick(host, event, false, insert);
    if (next != After::Stay || name == "custom" || name == "dynamic/custom") finish(next);
}

}  // namespace

bool waitingForDialog(const Screen& screen) { return dynamic_cast<const Waiting*>(&screen) != nullptr; }

std::optional<std::pair<Component, Nbt>> pauseDialog(const Registries& reg, const DialogOptions& options) {
    auto ids = orderedTag(reg, options, "pause_screen_additions");
    if (ids.empty() && options.links.empty()) return {};
    int id = ids.size() == 1 ? ids.front() : reg.id(registry, ids.empty() ? "server_links" : "custom_options");
    if (const auto* data = reg.value(registry, id)) return std::make_pair(externalTitle(*data), stringTag(reg.name(registry, id)));
    return {};
}

std::unique_ptr<Screen> dialogScreen(ScreenHost& host, const Nbt& data, DialogOptions options, Ptr previous) {
    if (options.configuring) options.configuration = options.configuring();
    options.advancedTooltips = host.options.advancedItemTooltips;
    // 새 상자는 기존 상자와 대기 화면을 대체한다. 경고를 읽고 있으면 그 뒤에 숨겨 둔다.
    if (auto* dialog = dynamic_cast<Dialog*>(previous.get()); dialog && dialog->showingDialog()) {
        if (dialog->warningOpen) {
            dialog->previous = dialogScreen(host, data, std::move(options), std::move(dialog->previous));
            dialog->cleared = true;
            return previous;
        }
        Ptr parent = std::move(dialog->previous);
        previous = std::move(parent);
    } else if (auto* waiting = dynamic_cast<Waiting*>(previous.get())) {
        Ptr parent = std::move(waiting->previous);
        previous = std::move(parent);
    }
    return std::make_unique<Dialog>(host, resolve(host.game.registries, data), std::move(options), std::move(previous));
}

std::unique_ptr<Screen> dialogPacket(ScreenHost& host, Ptr active, State phase, const Packet& packet, DialogOptions& options) {
    namespace play = packets::play_in;
    namespace config = packets::configuration_in;
    if (phase != State::Play && phase != State::Configuration) return active;
    bool cfg = phase == State::Configuration;
    Reader in(packet.body);
    if (packet.id == (cfg ? int(config::SERVER_LINKS) : int(play::SERVER_LINKS))) updateLinks(in, options);
    else if (packet.id == (cfg ? int(config::UPDATE_TAGS) : int(play::UPDATE_TAGS))) updateTags(in, options);
    else if (packet.id == (cfg ? int(config::SHOW_DIALOG) : int(play::SHOW_DIALOG))) {
        int id = cfg ? 0 : in.varint();
        if (id < 0) throw ProtocolError("대화 상자 번호가 음수임");
        auto ref = id == 0 ? readTag(in) : stringTag(host.game.registries.name(registry, id - 1));
        auto configOptions = options;
        configOptions.configuration = cfg;
        auto* current = dynamic_cast<Dialog*>(active.get());
        if (active && (!current || !current->warningOpen)) {
            if (auto* widgets = dynamic_cast<WidgetScreen*>(active.get())) widgets->setFocus(nullptr);
            active->closed();
        }
        return dialogScreen(host, ref, std::move(configOptions), std::move(active));
    } else if (packet.id == (cfg ? int(config::CLEAR_DIALOG) : int(play::CLEAR_DIALOG))) {
        if (auto* dialog = dynamic_cast<Dialog*>(active.get()); dialog && dialog->showingDialog()) {
            if (!dialog->warningOpen) return std::move(dialog->previous);
            if (dialog->cleared) {
                if (auto* hidden = dynamic_cast<Dialog*>(dialog->previous.get())) {
                    Ptr prev = std::move(hidden->previous);
                    dialog->previous = std::move(prev);
                }
            }
            dialog->cleared = true;
        }
        return active;
    } else return active;
    if (auto* dialog = dynamic_cast<Dialog*>(active.get())) dialog->refresh(options);
    return active;
}

}  // namespace mc
