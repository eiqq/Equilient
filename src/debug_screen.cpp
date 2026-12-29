#include "debug_screen.h"
#include "gen/packet_ids.h"
#include <algorithm>
#include <fstream>

namespace mc {
namespace {
using Status = DebugScreen::Status;
using Id = DebugScreen::Id;
constexpr int count = int(Id::Count);
constexpr const char* labels[] = {"never", "inOverlay", "alwaysOn"};
Status parseStatus(const std::string& s) {
    for (int i = 0; i < 3; ++i) if (s == labels[i]) return Status(i);
    throw JsonError("debug profile status");
}
struct DebugTable {
    struct Row {
        std::string name;
        int category;
        bool reduced;
        Status profiles[2];
    };
    int version, subscription;
    std::array<Row, count> rows;
    DebugTable() {
        std::ifstream in("data/debug_entries.tsv");
        in >> version >> subscription;
        for (auto& r : rows) {
            if (!(in >> r.name >> r.category >> r.reduced)) throw std::runtime_error("data/debug_entries.tsv");
            for (auto& p : r.profiles) {
                std::string value;
                in >> value;
                p = value == "-" ? Status::Never : parseStatus(value);
            }
        }
    }
};
const DebugTable& table() {
    static const DebugTable result;
    return result;
}
int indexOf(std::string_view name) {
    if (name.substr(0, 10) == "minecraft:") name.remove_prefix(10);
    const auto& rows = table().rows;
    auto it = std::lower_bound(rows.begin(), rows.end(), name, [](const auto& r, std::string_view s) { return r.name < s; });
    return it != rows.end() && it->name == name ? int(it - rows.begin()) : -1;
}
}

DebugScreen::DebugScreen(std::string path) : path_(std::move(path)) { load(); }
const std::string& DebugScreen::name(Id id) { return table().rows.at(int(id)).name; }
bool DebugScreen::allowed(Id id) const {
#if MC >= 260400
    if (id == Id::EnvironmentAttribute || id == Id::VisualizeEnvironmentAttribute) return false;  // 개발 판에서만 (canUseRestrictedDebugFeatures)
#endif
    return !reduced_ || table().rows.at(int(id)).reduced;
}
bool DebugScreen::enabled(std::string_view id) const { return enabled(indexOf(id)); }

void DebugScreen::rebuild() {
    ++revision_;
    mask_ = 0;
    for (int i = 0; i < count; ++i)
        if ((statuses_[i] == Status::AlwaysOn || (overlay_ && statuses_[i] == Status::InOverlay)) && allowed(Id(i)))
            mask_ |= 1ULL << i;
}

void DebugScreen::loadProfile(Profile profile) {
    profile_ = profile;
    extra_.clear();
    present_ = 0;
    const auto& rows = table().rows;
    for (int i = 0; i < count; ++i) {
        statuses_[i] = profile == Profile::Custom ? Status::Never : rows[i].profiles[int(profile)];
        if (statuses_[i] != Status::Never) present_ |= 1ULL << i;
    }
    rebuild();
}

void DebugScreen::load() {
    loadProfile(Profile::Default);
    if (path_.empty()) return;
    std::ifstream file(std::filesystem::u8path(path_), std::ios::binary);
    if (!file) return;
    std::string text{std::istreambuf_iterator<char>(file), {}};
    file.close();
    try {
        const auto json = Json::parse(text);
        json.fields();
        int version = json.integer("DataVersion", 4649);
        loadProfile(Profile::Custom);
        if (const auto* custom = json.find("custom")) {
            for (const auto& [key, value] : custom->fields()) {
                auto id = fullId(key);
                auto parts = splitId(id);
                if (!validNamespace(parts.first) || !validPath(parts.second)) throw JsonError("debug profile id");
                auto s = value.string();
                auto state = version < 4650 && s == "inF3" ? Status::InOverlay : parseStatus(s);
                if (version < 4763 && (key == "minecraft:looking_at_block" || key == "minecraft:looking_at_fluid")) {
                    id += "_state";
                    if (custom->find(id)) continue;
                }
                if (version < 5001 && key == "minecraft:post_effect") id += "s";
                int i = indexOf(id);
                if (i < 0) extra_.emplace_back(id, state);
                else {
                    statuses_[i] = state;
                    present_ |= 1ULL << i;
                }
            }
        }
        if (const auto* profile = json.find("profile")) {
            if (profile->string() == "default") loadProfile(Profile::Default);
            else if (profile->string() == "performance") loadProfile(Profile::Performance);
            else throw JsonError("debug profile");
        } else rebuild();
    } catch (const JsonError&) {
        loadProfile(Profile::Default);
        save();
    }
}

bool DebugScreen::save() const {
    if (path_.empty()) return false;
    std::ofstream out(std::filesystem::u8path(path_), std::ios::binary);
    if (profile_ == Profile::Custom) {
        out << "{\"custom\":{";
        bool first = true;
        auto entry = [&](const std::string& key, Status s) {
            if (!first) out << ',';
            first = false;
            out << '"' << key << "\":\"" << labels[int(s)] << '"';
        };
        for (int i = 0; i < count; ++i) if (present_ & (1ULL << i)) entry("minecraft:" + name(Id(i)), statuses_[i]);
        for (const auto& e : extra_) entry(e.first, e.second);
        out << '}';
    } else out << "{\"profile\":\"" << (profile_ == Profile::Default ? "default" : "performance") << '"';
    out << ",\"DataVersion\":" << table().version << '}';
    out.close();
    return !out.fail();
}

void DebugScreen::setStatus(Id id, Status s) {
    profile_ = Profile::Custom;
    statuses_.at(int(id)) = s;
    present_ |= 1ULL << int(id);
    rebuild();
    save();
}

bool DebugScreen::toggle(std::string_view id) {
    const int i = indexOf(id);
    if (i < 0) return false;
    const Status old = statuses_[i];
    // 처음 등록할 때와 명시적으로 끈 항목을 다시 켤 때의 동작이 다르다.
    bool active = old == Status::AlwaysOn || (overlay_ && old == Status::InOverlay);
    bool inOverlay = overlay_ && (present_ & (1ULL << i));
    setStatus(Id(i), active ? Status::Never : inOverlay ? Status::InOverlay : Status::AlwaysOn);
    return !active;
}
void DebugScreen::setReduced(bool reduced) {
    if (reduced_ != reduced) {
        reduced_ = reduced;
        rebuild();
    }
}
void DebugScreen::toggleOverlay() { overlay_ = !overlay_; rebuild(); }
void DebugScreen::toggleChart(Chart c) {
    chart_ = overlay_ && chart_ == c ? Chart::None : c;
    if (!overlay_ && chart_ != Chart::None) toggleOverlay();
}
#if MC >= 260400
void DebugScreen::toggleLightmap() {  // DebugScreenOverlay.toggleLightmapTexture
    const bool on = !enabled(Id::LightmapTexture);
    setStatus(Id::LightmapTexture, on ? Status::InOverlay : Status::Never);
    if (on && !overlay_) toggleOverlay();
}
#endif
void DebugScreen::toggleProfiler() {
    profiler_ = !overlay_ || !profiler_;
    if (!overlay_) toggleOverlay();
}

void DebugScreen::tick(ScreenHost& host) {
    if (!host.send) return;
    if (overlay_ && chart_ == Chart::Network) host.send(packets::play_out::PING_REQUEST, Writer().i64(host.millis()));
    bool tps = overlay_ && chart_ == Chart::Fps;
    if (tps == subscribed_) return;
    subscribed_ = tps;
    Writer body;
    body.varint(tps ? 1 : 0);
    if (tps) body.varint(table().subscription);
    host.send(packets::play_out::DEBUG_SUBSCRIPTION_REQUEST, body);
}

bool DebugScreen::handle(const Packet& p, std::int64_t millis) {
    if (p.id == packets::play_in::LOGIN) {
        reset();
        clearMarkers();
    } else if (p.id == packets::play_in::GAME_TEST_HIGHLIGHT_POS) {
        Reader r(p.body);
        const Int3 pos = wire::blockPos(r), rel = wire::blockPos(r);
        const auto label = std::to_string(rel[0]) + ", " + std::to_string(rel[1]) + ", " + std::to_string(rel[2]);
        Marker m{pos, millis + 10000, {{{}, utf32(label)}}, {}};
        auto old = std::find_if(markers_.begin(), markers_.end(), [&](const auto& v) { return v.pos == pos; });
        if (old == markers_.end()) markers_.push_back(std::move(m));
        else *old = std::move(m);
    } else if (p.id == packets::play_in::PONG_RESPONSE) {
        auto start = Reader(p.body).i64();
        logPing(std::int64_t(std::uint64_t(millis) - std::uint64_t(start)));
    } else if (p.id == packets::play_in::DEBUG_SAMPLE) {
        Reader r(p.body);
        if (r.varint() != 4) throw ProtocolError("DEBUG_SAMPLE dimensions");
        std::array<std::int64_t,4> sample{};
        for (auto& n : sample) n = r.i64();
        if (r.varint() != 0) throw ProtocolError("DEBUG_SAMPLE type");
        logTick(sample);
    } else return false;
    return true;
}

namespace {
Component tr(const char* key) { return Component::translatable(key); }

// 한 행 안의 세 단추가 좌우로 포커스를 주고받는다. 목록의 스크롤과 잘림은 공용 위젯에 맡긴다.
class DebugList final : public SelectionList {
    struct Row {
        Id id = Id::Count;
        StyledText label;
        int labelWidth = 0;
        std::array<std::unique_ptr<CycleButton>,3> buttons;
    };
    std::vector<Row> rows;
    int col = 0;
    DebugScreen& debug;
    std::uint64_t revision = 0;
    void activate(int i, int j) {
        auto& row = rows[i];
        debug.setStatus(row.id, Status(j));
        refresh(row);
        revision = debug.revision();
        if (changed) changed();
    }
    void refresh(Row& row) {
        if (row.id == Id::Count) return;
        for (int j = 0; j < 3; ++j) {
            auto& b = *row.buttons[j];
            b.index = int(debug.status(row.id) == Status(j));
            b.active = !b.index;
        }
    }
    void position(int i) {
        const auto r = rowBox(i);
        for (int j = 0; j < 3; ++j) rows[i].buttons[j]->box = {r.right() - 182 + j * 60, r.y + 2, 60, 16};
    }
    void rowDraw(GuiGraphics& g, int i, GuiRect r, int x, int y, float partial) {
        auto& row = rows[i];
        bool focus = focused && i == selected;
        if (row.id == Id::Count) {
            int left = r.x + r.w / 2 - row.labelWidth / 2;
            if (focus) {
                g.fill(left - 3, r.y + 2, left + row.labelWidth + 4, r.y + 19, 0xff000000);
                g.outline(left - 4, r.y + 2, row.labelWidth + 8, 17, 0xffffffff);
            }
            g.text(row.label, left, r.y + 6, 0xffffffff);
            return;
        }
        bool allowed = debug.allowed(row.id);
        g.text(row.label, r.x + 2, r.y + 7, allowed ? 0xffffffff : 0xff808080);
        if (!allowed && hoveredRow == i && x < r.right() - 182)
            g.deferTooltip({visualOrder(flatten(tr("debug.options.notAllowed.tooltip"),g.language))}, x,y);
        position(i);
        for (int j = 2; j >= 0; --j) {
            auto& button = *row.buttons[j];
            button.setFocused(focus && col == j);
            button.draw(g, x, y, partial);
        }
    }
public:
    std::function<void()> changed;
    DebugList(ScreenHost& h, GuiRect area, DebugScreen& d) : SelectionList(h, area, 0, 20, 350), debug(d) {
        showSelection = false;
        onClick = [this](int i, const MousePress& e) {
            sync();
            if (rows[i].id == Id::Count) return true;
            position(i);
            for (int j = 0; j < 3; ++j)
                if (rows[i].buttons[j]->pressed(e)) { col = j; return true; }
            return false;
        };
        drawRow = [this](GuiGraphics& g,int i, GuiRect r,int x,int y,float t) { rowDraw(g,i,r,x,y,t); };
    }
    // 화면이 열린 동안에도 F3+B, F3+G로 값이 바뀐다.
    void sync() {
        if (revision == debug.revision()) return;
        for (auto& row : rows) refresh(row);
        revision = debug.revision();
    }
    void search(const std::string& query) {
        select(-1);
        rows.clear();
        for (int category : {1,2}) {
            bool first = true;
            for (int i = 0; i < int(Id::Count); ++i) {
                const auto& data = table().rows[i];
                if (data.category != category || data.name.find(query) == std::string::npos) continue;
#if MC >= 260400
                if (Id(i) == Id::EnvironmentAttribute || Id(i) == Id::VisualizeEnvironmentAttribute) continue;
#endif
                if (first) {
                    first = false;
                    auto title = tr(category == 1 ? "debug.options.category.text" : "debug.options.category.renderer");
                    title.style.bold = title.style.underlined = true;
                    auto& group = rows.emplace_back();
                    group.label = visualOrder(flatten(title, *host.language));
                    group.labelWidth = host.font->width(group.label);
                }
                int index = int(rows.size());
                auto& row = rows.emplace_back();
                row.id = Id(i);
                Style style;
                if (!debug.allowed(row.id)) style.italic = true;
                row.label = visualOrder({{style, utf16(data.name)}});
                constexpr const char* names[] = {"options.off","debug.entry.overlay","debug.entry.always"};
                constexpr std::uint32_t colors[] = {0xffffff,0xffff55,0xdf5050};
                for (int j = 0; j < 3; ++j) {
                    auto off = tr(names[j]), on = off;
                    off.style.color = 0xbababa;
                    on.style.color = colors[j];
                    row.buttons[j] = std::make_unique<CycleButton>(host,GuiRect{},Component::literal(data.name),
                        std::vector<Component>{off,on},0,[this,index,j](int) { activate(index,j); });
                    row.buttons[j]->valueOnly = true;
                }
                refresh(row);
            }
        }
        setCount(int(rows.size()));
        revision = debug.revision();
    }
    bool key(const KeyPress& e) override {
        sync();
        if (selected >= 0 && rows[selected].id != Id::Count) {
            auto& buttons = rows[selected].buttons;
            if (buttons[col]->key(e)) return true;
            if (e.key == 79 || e.key == 80 || e.key == 43) {
                int step = e.key == 80 || (e.key == 43 && e.mods.shift()) ? -1 : 1;
                for (int j = col + step; j >= 0 && j < 3; j += step)
                    if (buttons[j]->active) { col = j; return true; }
                return false;
            }
        }
        if (e.key != 81 && e.key != 82) return false;
        if (!SelectionList::key(e)) return false;
        auto& row = rows[selected];
        if (row.id != Id::Count && !row.buttons[col]->active) col = col > 0 ? col - 1 : 1;
        return true;
    }
};
}  // namespace

struct DebugOptionsScreen::Impl {
    explicit Impl(DebugScreen& d) : debug(d) {}
    DebugScreen& debug;
    EditBox* search = nullptr;
    DebugList* list = nullptr;
    std::array<Button*,2> profiles{};
    CycleButton* scale = nullptr;
    std::array<int,3> headerOffset{};
    int headerWidth = 0;
    void refresh() {
        for (int i = 0; i < 2; ++i) profiles[i]->active = debug.profile() != DebugScreen::Profile(i);
    }
};

DebugOptionsScreen::DebugOptionsScreen(ScreenHost& h, DebugScreen& d) : WidgetScreen(h), impl(std::make_unique<Impl>(d)) {}
DebugOptionsScreen::~DebugOptionsScreen() = default;

void DebugOptionsScreen::layout(int w, int h) {
    auto& ui = *impl;
    if (ui.search) {
        ui.list->box = {0,61,w,h-94};
        ui.list->setScroll(ui.list->scroll);
        for (int i = 0; i < 3; ++i) children[i]->box.x = std::max(0,w-ui.headerWidth)/2 + ui.headerOffset[i];
        for (std::size_t i = 4; i < children.size(); ++i) {
            children[i]->box.x += std::max(0,w-422)/2 - std::max(0,width-422)/2;
            children[i]->box.y = h-26;
        }
        Screen::layout(w,h);
        return;
    }
    Screen::layout(w,h);
    // 처음 잰 순서가 글꼴 아틀라스에 남는다. 목록의 분류명이 제목보다 먼저다.
    auto list = std::make_unique<DebugList>(host,GuiRect{0,61,w,h-94},ui.debug);
    ui.list = list.get();
    ui.list->search("");
    auto title = tr("debug.options.title"), subtitle = tr("debug.options.warning"), hint = tr("debug.options.search");
    hint.style.color = 0xaaaaaa;
    hint.style.italic = true;
    subtitle.style.color = 0xdf5050;
    int tw = widgets::width(host,title), header = tw + 248, sw = 0;
    auto warning = host.font->split(flatten(subtitle,*host.language),350);
    for (const auto& line : warning) sw = std::max(sw,host.font->width(line));
    int hw = std::max(header,sw), x = std::max(0,w - hw)/2, y = std::max(0,62 - 28 - int(warning.size()) * 9)/2;
    int tx = x + (hw - header)/2 + 124;
    add<TextLabel>({tx,y+6,tw,9},title);
    ui.search = &add<EditBox>({tx+tw+8,y,116,20},hint);
    ui.search->hint = hint;
    add<TextLabel>({x+(hw-sw)/2,y+28,sw,int(warning.size())*9},subtitle,true).alignment = .5f;
    ui.headerWidth = hw;
    for (int i=0; i<3; ++i) ui.headerOffset[i] = children[i]->box.x - x;
    addWidget(std::move(list));
    ui.list->changed = [this] { impl->refresh(); };
    ui.search->responder = [this](const std::string& s) { impl->list->search(s); };
    const int left = std::max(0,w-422)/2, top = h-26;
    for (int i=0; i<2; ++i) {
        auto label = tr(i ? "debug.options.profile.performance" : "debug.options.profile.default");
        ui.profiles[i] = &add<Button>({left+124*i,top,120,20},label,[this,i] {
            impl->debug.loadProfile(DebugScreen::Profile(i));
            impl->debug.save();
            impl->list->sync();
            impl->refresh();
        });
    }
    ui.refresh();
    ui.scale = &add<CycleButton>({left+248,top,110,20},tr("options.guiScale"),
        std::vector<Component>{tr("options.debugGuiScale.unchanged"),tr("options.guiScale.auto")},
        host.options.debugGuiScale+1,[this](int i) {
            host.options.debugGuiScale = i-1;
            if (impl->debug.saveOptions) impl->debug.saveOptions();
        });
    ui.scale->tooltip = tr("options.debugGuiScale.tooltip");
    add<Button>({left+362,top,60,20},tr("gui.done"),[this] { close(); });
    setFocus(ui.search);
}
void DebugOptionsScreen::draw(GuiGraphics& g, int x, int y, float partial) {
    auto& ui = *impl;
    ui.list->sync();
    int maximum = std::max(1,std::min(width*g.guiScale()/320,height*g.guiScale()/240));
    if (host.options.forceUnicodeFont && maximum % 2) ++maximum;
    auto& values = ui.scale->values;
    if (int(values.size()) > maximum + 2) values.resize(maximum + 2);
    while (int(values.size()) < maximum + 2) values.push_back(Component::literal(std::to_string(values.size()-1)));
    g.nextStratum();
    if (ui.debug.behindOptions) ui.debug.behindOptions(g);
    if (host.options.menuBackgroundBlurriness > 0) g.blurBeforeThisStratum();
    g.blit("textures/gui/inworld_menu_background.png",0,0,width,height,0,width/32.f,0,height/32.f);
    g.nextStratum();
    WidgetScreen::draw(g,x,y,partial);
}
}  // namespace mc
