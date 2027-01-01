#include "lobby_screens.h"
#include "addons/addon_api.h"
#include "app_name.h"
#include "random.h"
#include "server_ping.h"
#include "widgets.h"
#include "words.h"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <limits>
#include <sstream>

namespace mc {
namespace {
using Color = GuiGraphics::Color;
constexpr Color white = 0xffffffff, gray = 0xff808080;
constexpr auto unknownIcon = "minecraft:textures/misc/unknown_server.png";
Component tr(const char* id) { return Component::translatable(id); }
StyledText plainText(const std::string& s) { return visualOrder({{{},utf16(s)}}); }
std::int64_t now(ScreenHost& h) { return h.millis ? h.millis() : 0; }

std::string chooseSplash(const LobbyHooks& hooks, const Resources* resources, LegacyRandom& random) {
    if (hooks.splash) return *hooks.splash;
    auto clock = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &clock);
    switch ((local.tm_mon + 1) * 100 + local.tm_mday) {
        case 1224: return "Merry X-mas!";
        case 101: return "Happy new year!";
        case 1031: return "OOoooOOOoooo! Spooky!";
    }
    if (!resources) return {};
    auto file = resources->read("minecraft:texts/splashes.txt");
    if (!file) return {};
    std::istringstream input(*file);
    std::vector<std::string> splashes;
    for (std::string line; std::getline(input, line);) {
        const auto first = line.find_first_not_of(" \t\r\f\v");
        line = first == line.npos ? "" : line.substr(first, line.find_last_not_of(" \t\r\f\v") - first + 1);
        std::uint32_t hash = 0;
        for (auto c : utf16(line)) hash = hash * 31 + c;
        if (hash != 125780783) splashes.push_back(std::move(line));
    }
    if (splashes.empty()) return {};
    if (!hooks.username.empty() && random.nextInt(int(splashes.size())) == 42) {
        std::string name = hooks.username;
        for (char& c : name) if (c >= 'a' && c <= 'z') c -= 32;
        return name + " IS YOU";
    }
    return splashes[random.nextInt(int(splashes.size()))];
}

enum class Page { Title, Warning, Servers, Direct, New, Edit, Delete, Connecting };

struct Lobby {
    ScreenHost& host;
    LobbyHooks hooks;
    std::optional<Component> splash;
    bool egg = false;
    bool supplied = false, checked = false;
    int selected = -1;
    double scroll = 0;
    std::function<Component()> status;
    std::function<void()> cancel;
    bool back = false;
    std::string adding;  // 서버 추가를 열 때 적어 둘 주소

    Lobby(ScreenHost& h, LobbyHooks init) : host(h), hooks(std::move(init)), supplied(bool(hooks.servers)) {}
    ServerList& servers() {
        if (!hooks.servers) {
            hooks.servers = std::make_shared<ServerList>();
            hooks.servers->load(hooks.serversFile);
        }
        return *hooks.servers;
    }
    void save() const {
        if (hooks.options.save) hooks.options.save();
        else host.options.save();
    }
    void background(GuiGraphics& g) {
        if (host.panorama) host.panorama(g);
        g.blit("minecraft:textures/gui/title/background/panorama_overlay.png", 0, 0, g.width(), g.height(), 0, 1, 0, 1);
    }
};

struct RowCache {
    std::string icon = unknownIcon;
    bool uploaded = false, valid = false, iconDirty = true;
    StyledText name, status;
    std::vector<StyledText> lines;
    int width = 0;
};

class LobbyScreen final : public WidgetScreen {
    std::shared_ptr<Lobby> lobby;
    Page page;
    EditBox *name = nullptr, *address = nullptr;
    Button *submit = nullptr, *edit = nullptr, *remove = nullptr;
    SelectionList* list = nullptr;
    ServerData draft;
    ServerPing pinger;
    ServerList preview;
    std::string previewAddress;
    std::int64_t previewDue = 0;
    int previewY = 0;
    LanDiscovery lan;
    std::vector<RowCache> rows;
    // 애드온이 차례를 정했을 때만 (screen.server_sort, server_recent): 줄마다 어느 서버인가. 음수면 목록에 없는, 직접 연결로 들어갔던 서버(direct)의 -1-번호. 비었으면 저장된 차례
    std::vector<int> order;
    ServerList direct;
    ServerPing directPinger;
    std::vector<RowCache> directRows;
    int picked = -1;              // 창의 크기가 바뀔 때 고르고 있던 줄. 저장된 차례로 셀 수 없는 것 때문에
    bool settled = true;          // 사람 수나 핑의 차례를 답이 온 뒤에 다시 맞췄다
    std::int64_t openedAt = 0;
    int rowWidth = 305;
    std::vector<StyledText> lines;
    StyledText splashText, scanningLabel, formTitle, nameLabel, ipLabel;
    std::optional<std::int64_t> fadeStart;
    int splashWidth = 0;
    bool stopped = false;

    void open(Page p) { host.open(std::make_unique<LobbyScreen>(lobby, p)); }
    void options(OptionPage p) {
        auto hooks = lobby->hooks.options;
        hooks.back = [s = lobby] { s->host.open(std::make_unique<LobbyScreen>(s, Page::Title)); };
        if (!hooks.save) hooks.save = [s = lobby] { s->save(); };
        if (!hooks.credits) hooks.credits = lobby->hooks.credits;
        hooks.panorama = [s = lobby](GuiGraphics& g, float) { s->background(g); };
        host.open(optionScreen(host, p, std::move(hooks)));
    }
    void title() {
        const int x = width / 2, y = height / 4 + 48;
        if (!lobby->splash) {
            LegacyRandom random(lobby->hooks.seed.value_or(std::chrono::steady_clock::now().time_since_epoch().count()));
            lobby->egg = random.nextFloat() < .0001;
            lobby->splash = Component::literal(chooseSplash(lobby->hooks, host.resources, random));
            lobby->splash->style.color = 0xffff00;
        }
        splashText = visualOrder(flatten(*lobby->splash,*host.language));
        splashWidth = -1;
        add<Button>({x-100,y,200,20}, tr("menu.singleplayer")).active = false;
        auto& multiplayer = add<Button>({x-100,y+24,200,20}, tr("menu.multiplayer"), [this] {
            if (!lobby->supplied) lobby->hooks.servers.reset();
            lobby->selected = -1;
            lobby->scroll = 0;
            lobby->checked = false;
            open(host.options.skipMultiplayerWarning ? Page::Servers : Page::Warning);
        });
        if (lobby->hooks.blocked && *lobby->hooks.blocked) multiplayer.active = false, multiplayer.tooltip = **lobby->hooks.blocked;
        add<Button>({x-100,y+48,200,20}, tr("menu.online")).active = false;
        auto icon = [&](int dx, const char* id, const char* key, std::function<void()> action) -> Button& {
            auto& button = add<Button>({x+dx,y+72,20,20}, tr(key), std::move(action));
            button.kind = Button::Icon;
            button.iconOnly = true;
            button.sprite = id;
            button.iconWidth = button.iconHeight = 15;
            return button;
        };
        auto& friends = icon(-34,"friends/friends","gui.friends.open",{});
        friends.active = false;
        if constexpr (MC >= 260400) friends.iconWidth = friends.iconHeight = 16;
        icon(-10,"icon/language","options.language",[this] { options(OptionPage::Language); }).tooltip = tr("options.language.tooltip");
        icon(14,"icon/accessibility","options.accessibility",[this] { options(OptionPage::Accessibility); }).tooltip = tr("options.accessibility.tooltip");
        add<Button>({x-100,y+96,98,20}, tr("menu.options"), [this] { options(OptionPage::Main); });
        add<Button>({x+2,y+96,98,20}, tr("menu.quit"), lobby->hooks.quit);
        auto label = tr("title.credits");
        int w = widgets::width(host, label);
        add<Button>({width-w-2,height-10,w,10}, std::move(label), lobby->hooks.credits).kind = Button::Link;
        if (lobby->hooks.update && !lobby->hooks.update->empty()) {
            auto news = Component::literal(phrase("New " APP_NAME " update", "새 " APP_NAME " 업데이트"));  // 버전은 그대로 두고 파일만 바꿔 올리기도 하므로 번호는 적지 않는다
            news.style.color = 0xffff55;
            w = widgets::width(host, news);
            add<Button>({2,height-22,w,10}, std::move(news), [this] { host.browse(APP_PAGE "/releases/latest"); }).kind = Button::Link;
        }
        if (lobby->hooks.showUser) {
            auto who = Component::head(lobby->hooks.user);
            who.extra.push_back(Component::literal(" " + lobby->hooks.username));
            w = widgets::width(host, who);
            add<TextLabel>({width-w-6,6,w,9}, std::move(who));
        }
    }
    void drawTitle(GuiGraphics& g, int mx, int my, float t) {
        float alpha = 1;
        if (lobby->hooks.fade) {
            auto time = now(host);
            if (!fadeStart) fadeStart = time;
            alpha = std::clamp(float(time - *fadeStart) / 2000, .5f, 1.f) * 2 - 1;
            for (const auto& w : children) w->alpha = alpha;
            if (alpha == 1) lobby->hooks.fade = false;
        }
        lobby->background(g);
        drawWidgets(g, mx, my, t);
        int x = width / 2;
        Color color = (Color(alpha * 255) << 24) | 0xffffff;
        g.blit(lobby->egg ? "minecraft:textures/gui/title/minceraft.png" : "minecraft:textures/gui/title/minecraft.png",
               x-128,30,x+128,74,0,1,0,44.f/64,color);
        g.blit("minecraft:textures/gui/title/edition.png",x-64,67,x+64,81,0,1,0,14.f/16,color);
        if (!host.options.hideSplashTexts && !lobby->splash->text.empty()) {
            // 폭을 재는 순서도 글리프 페이지의 UV를 결정한다.
            if (splashWidth < 0) splashWidth = g.font.width(splashText);
            float phase = 1.8f - std::abs(mth::sin(float(now(host)%1000) / 1000 * (kPi * 2)) * .1f);
            float scale = phase * 100 / float(splashWidth + 32);
            g.push();
            g.translate(float(width) / 2 + 123, 69);
            g.rotate(-.34906585f);
            g.scale(scale,scale);
            g.text(splashText, -splashWidth/2, -8, color);
            g.pop();
        }
        g.text(plainText(lobby->hooks.version),2,height-10,color);
    }
    void heading(int y,Component text) {
        int w = widgets::width(host,text);
        add<TextLabel>({(width-w)/2,y,w,9},std::move(text));
    }
    void warning() {
        auto titleText = tr("multiplayerWarning.header");
        titleText.style.bold = true;
        const int titleWidth = widgets::width(host,titleText);
        // 체크 상자의 기본 폭을 먼저 잰 뒤 본문 높이를 정한다.
        auto via = tr("multiplayerWarning.check");
        via.style.color = 0xe0e0e0;
        int cw = widgets::width(host, via) + 21;
        int w = std::max(9,width - 100);
        lines = host.font->split(flatten(tr("multiplayerWarning.message"), *host.language), w-8);
        int full = int(lines.size()) * 9 + 8, h = std::min(full, std::max(9, height - 100));
        int x = width / 2, y = (height - 94 - h) / 2;
        add<TextLabel>({(width-titleWidth)/2,y,titleWidth,9},std::move(titleText));
        auto& area = add<ScrollArea>({(width-w)/2,y+29,w,h},full);
        area.drawContents = [this, left = area.box.x+4, top = area.box.y+4](GuiGraphics& g, int,int,float) {
            int yy = top;
            for (const auto& line : lines) { g.text(line,left,yy,white); yy += 9; }
        };
        auto& check = add<Checkbox>({x-154+(308-cw)/2,y+49+h,cw,17},std::move(via),lobby->checked,
                                   [this](bool v) { lobby->checked = v; });
        add<Button>({x-154,y+74+h,150,20}, tr("gui.proceed"), [this,&check] {
            if (check.selected) {
                host.options.skipMultiplayerWarning = true;
                lobby->save();
            }
            open(Page::Servers);
        });
        add<Button>({x+4,y+74+h,150,20}, tr("gui.back"), [this] { close(); });
    }
    void confirmDelete() {
        auto titleText = tr("selectServer.deleteQuestion");
        const int titleWidth = widgets::width(host,titleText);
        auto message = Component::translatable("selectServer.deleteWarning",{Component::literal(draft.name)});
        int wrap = std::max(1,width-50);
        auto rowsOfText = host.font->split(flatten(message,*host.language),wrap);
        int n = std::min(15,int(rowsOfText.size())), h = n * 9, y = (height-61-h)/2;
        int textWidth = 0;
        for (int i = 0; i < n; ++i) textWidth = std::max(textWidth,host.font->width(rowsOfText[i]));
        // 전체 레이아웃과 각 행을 따로 가운데 맞춰야 홀수 폭에서 같은 픽셀이 된다.
        const int total = std::max({304,titleWidth,textWidth});
        auto left = [&](int w) { return (width-total)/2 + (total-w)/2; };
        add<TextLabel>({left(titleWidth),y,titleWidth,9},std::move(titleText));
        auto& warningLabel = add<TextLabel>({left(textWidth)+textWidth/2-wrap/2,y+17,wrap,h},std::move(message),true);
        warningLabel.maxRows = 15;
        warningLabel.alignment = .5f;
        add<Button>({left(304),y+41+h,150,20},tr("selectServer.deleteButton"),[this] {
            auto& servers = lobby->servers();
            if (lobby->hooks.recent) lobby->hooks.recent->forget(draft.ip);  // 지운 서버가 최근 서버로 다시 나오지 않게
            servers.visible.erase(servers.visible.begin()+lobby->selected);
            servers.save();
            lobby->selected = -1;
            close();
        });
        add<Button>({left(304)+154,y+41+h,150,20},tr("gui.cancel"),[this] { close(); });
    }
    void accept() {
        auto& servers = lobby->servers();
        draft.ip = address->value();
        draft.name = name ? name->value() : "";
        if (draft.name.empty()) {
            auto parts = flatten(tr("selectServer.defaultName"),*host.language);
            for (auto& part : parts) draft.name += widgets::utf8(part.text);
        }
        if (page == Page::Direct) {
            auto* server = servers.find(draft.ip);
            if (!server) {
                server = &servers.add(draft,true);
                servers.save();
            }
            if (lobby->hooks.join) lobby->hooks.join(*server);
            return;
        }
        if (page == Page::Edit) {
            auto& server = servers.visible[lobby->selected];
            server.name = draft.name;
            if (server.ip != draft.ip) server.ping = 0, server.online = -1;  // 다른 서버의 값으로 줄을 세우지 않는다
            server.ip = draft.ip;
            server.pack = draft.pack;
            server.state = ServerData::State::Initial;
        } else {
            if (auto* server = servers.unhide(draft.ip)) {
                server->name = draft.name;
                server->icon = draft.icon;
            } else servers.add(draft);
            lobby->selected = -1;
        }
        servers.save();
        close();
    }
    void form() {
        bool direct = page == Page::Direct;
        int left = width/2-100, y = height/4;
        formTitle = visualOrder(flatten(tr(direct ? "selectServer.direct" : page == Page::New ?
            "manageServer.add.title" : "manageServer.edit.title"),*host.language));
        if (!direct) {
            name = &add<EditBox>({left,66,200,20}, tr("manageServer.enterName"));
            nameLabel = visualOrder(flatten(name->message,*host.language));
            name->setValue(draft.name);
            name->hint = tr("selectServer.defaultName");
        }
        address = &add<EditBox>({left,direct ? 116 : 106,200,20}, tr("manageServer.enterIp"));
        ipLabel = visualOrder(flatten(address->message,*host.language));
        address->setMaxLength(128);
        address->setValue(draft.ip);
        if (!direct) {
            std::vector<Component> labels{tr("manageServer.resourcePack.enabled"), tr("manageServer.resourcePack.disabled"),
                                          tr("manageServer.resourcePack.prompt")};
            add<CycleButton>({left,y+72,200,20},tr("manageServer.resourcePack"),std::move(labels),int(draft.pack),
                [this](int i) { draft.pack = ServerData::Pack(i); });
        }
        y += direct ? 108 : 114;
        submit = &add<Button>({left,y,200,20},tr(direct ? "selectServer.select" : "gui.done"),[this] { accept(); });
        add<Button>({left,y+24,200,20},tr("gui.cancel"),[this] { close(); });
        previewY = y + 50;
        address->responder = [this](const std::string& ip) {
            submit->active = parseServerAddress(ip).has_value();
            if (addons::Controls::serverPreview || !previewAddress.empty()) schedulePreview(ip);
        };
        address->responder(address->value());
        setFocus(name ? name : address);
    }
    void schedulePreview(const std::string& ip) {
        if (ip == previewAddress && addons::Controls::serverPreview) return;
        pinger.cancel();
        releaseIcons();
        preview.visible.clear();
        previewDue = 0;
        previewAddress = addons::Controls::serverPreview ? ip : "";
        if (!previewAddress.empty() && submit->active && (ip.find_first_of(".:") != ip.npos || lobby->servers().find(ip)))
            previewDue = now(host) + 500;
    }
    void drawForm(GuiGraphics& g, int mx, int my, float t) {
        // 입력 순서와 그리기 순서가 다르다.
        for (auto& child : children) if (child.get()!=address && child.get()!=name) child->draw(g,mx,my,t);
        int x = width / 2;
        g.centeredText(formTitle,x,name ? 17 : 20,white);
        if (name) g.text(nameLabel,x-99,53,0xffa0a0a0);
        g.text(ipLabel,x-99,name ? 94 : 100,0xffa0a0a0);
        if (name) name->draw(g,mx,my,t);
        address->draw(g,mx,my,t);
        if (lobby->hooks.network && (addons::Controls::serverPreview || !previewAddress.empty())) {
            schedulePreview(address->value());
            if (previewY + 36 <= height && width >= 240 && previewDue && now(host) >= previewDue) {
                previewDue = 0;
                const auto* saved = lobby->servers().find(previewAddress);
                preview.visible.emplace_back(saved ? saved->name : "", previewAddress);
                rows.resize(1);
                pinger.start(preview.visible.front());
            }
            if (!preview.visible.empty() && previewY + 36 <= height && width >= 240) {
                auto& data = preview.visible.front();
                const int w = std::min(305,width);
                if (w != rowWidth || (name && data.name != name->value())) rows[0].valid = false;
                rowWidth = w;
                if (name) data.name = name->value();
                GuiRect box{x-w/2,previewY,w,36};
                g.enableScissor(box.x,box.y,box.right(),box.bottom());
                serverRow(g,0,data,box,mx,my);
                g.disableScissor();
            }
        }
        if (focused()) focused()->drawPreedit(g);
    }
    int saved() const { return int(lobby->servers().visible.size()); }
    int count() const { return order.empty() ? saved() : int(order.size()); }
    int which(int row) const { return order.empty() || row < 0 ? row : order[row]; }
    ServerData& entry(int row) { const int i = which(row); return i < 0 ? direct.visible[-1-i] : lobby->servers().visible[i]; }
    bool listed(int row) const { return row >= 0 && row < count() && which(row) >= 0; }
    void arrange() {  // 보여 주는 차례만 정한다. servers.dat 는 그대로다
        using C = addons::Controls;
        const auto& all = lobby->servers().visible;
        auto* recent = lobby->hooks.recent.get();
        order.clear();
        if (C::serverSort == C::Saved && !C::serverRecent) return;
        if (recent) recent->load();
        for (int i = 0; i < int(all.size()); ++i) order.push_back(i);
        const auto place = [&](int i) { return recent ? recent->place(all[i].ip) : 0; };
        const auto lower = [](std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; };
        const auto silent = [&](int i) { return all[i].state == ServerData::State::Unreachable || (!all[i].ping && all[i].online < 0); };  // 아직 답한 적이 없거나 닿지 않는다
        const auto delay = [&](int i) { return silent(i) ? std::numeric_limits<std::int64_t>::max() : all[i].ping; };
        std::stable_sort(order.begin(),order.end(),[&](int a,int b) {
            switch (C::serverSort) {
                case C::Recent: return place(a) < place(b);
                case C::Name: return lower(all[a].name) < lower(all[b].name);
                case C::Players: return (silent(a) ? -1 : all[a].online) > (silent(b) ? -1 : all[b].online);
                case C::Ping: return delay(a) < delay(b);
                default: return false;
            }
        });
        if (!recent || !C::serverRecent) return;
        std::vector<int> first;
        for (const auto& ip : recent->ips) {
            if (int(first.size()) >= C::serverRecent) break;
            const auto at = std::find_if(order.begin(),order.end(),[&](int i) { return all[i].ip == ip; });
            if (at != order.end()) { first.push_back(*at); order.erase(at); continue; }
            auto had = std::find_if(direct.visible.begin(),direct.visible.end(),[&](const ServerData& s) { return s.ip == ip; });
            if (had == direct.visible.end()) {
                const auto* hidden = lobby->servers().find(ip);
                direct.visible.push_back(hidden ? *hidden : ServerData({},ip));
                if (!host.options.hideServerAddress) direct.visible.back().name = ip;  // 직접 연결한 것의 이름은 모두 같다
                had = direct.visible.end()-1;
            }
            first.push_back(-1-int(had-direct.visible.begin()));
        }
        order.insert(order.begin(),first.begin(),first.end());
        directRows.resize(direct.visible.size());
    }
    void settle() {  // 답이 올 때마다 움직이면 잘못 누르기 쉽다. 다 왔거나 5초가 지나면 한 번만. 그사이에 골랐거나 굴렸으면 그대로 둔다
        if (settled || list->selected >= 0 || list->scroll > 0) return void(settled = true);
        const auto& all = lobby->servers().visible;
        const bool waiting = std::any_of(all.begin(),all.end(),[](const ServerData& s) { return s.state == ServerData::State::Initial || s.state == ServerData::State::Pinging; });
        if (waiting && now(host)-openedAt < 5000) return;
        settled = true;
        arrange();
        list->setCount(count()+1+int(lan.servers.size()));  // 그사이 다른 세션이 서버에 들어가 최근의 수가 달라졌을 수 있다
    }
    void join(int index) {
        if (index < 0 || index == count() || !lobby->hooks.join) return;
        if (index < count() && !listed(index)) {  // 직접 연결과 같은 길로: 팩과 강령에 답한 것이 거기 적힌다
            auto* server = lobby->servers().find(entry(index).ip);
            if (!server) server = &lobby->servers().add(ServerData(mc::plainText(tr("selectServer.defaultName"),*host.language),entry(index).ip),true), lobby->servers().save();
            return lobby->hooks.join(*server);
        }
        lobby->hooks.join(index < count() ? entry(index) : lan.servers[index-count()-1]);
    }
    void swapRows(int i, int to) {
        lobby->servers().swap(i,to);
        std::swap(rows[i],rows[to]);
        list->select(to);
        list->ensureVisible(to);
    }
    void refresh() {
        if (!lobby->supplied) lobby->servers().load(lobby->hooks.serversFile);
        else if (lobby->hooks.network) for (auto& entry : lobby->servers().visible) entry.state = ServerData::State::Initial;
        list->setScroll(0);
        lobby->selected = -1;
        lobby->scroll = 0;
        open(Page::Servers);
    }
    void releaseIcons() {
        if (lobby->hooks.icon) for (auto* all : {&rows,&directRows}) for (auto& row : *all) if (row.uploaded) lobby->hooks.icon(row.icon,nullptr);
        rows.clear(), directRows.clear();
    }
    void serverMenu() {
        int x = width/2, y = height-52;
        if (rows.empty() && !openedAt) {
            using C = addons::Controls;
            arrange(), openedAt = std::max<std::int64_t>(1,now(host));
            settled = !lobby->hooks.network || (C::serverSort != C::Players && C::serverSort != C::Ping);
            if (!settled) for (auto& data : lobby->servers().visible) if (data.state == ServerData::State::Initial) pinger.start(data);
        }
        rows.resize(saved());
        const int columns = std::clamp((width-32+SelectionList::kGap)/(240+SelectionList::kGap),1,addons::Controls::serverColumns);
        const int across = columns == 1 ? 305 : std::min(305,(width-32-(columns-1)*SelectionList::kGap)/columns);
        if (across != rowWidth) for (auto* all : {&rows,&directRows}) for (auto& row : *all) row.valid = false;  // 설명을 새 너비로 다시 나눈다
        rowWidth = across;
        scanningLabel = visualOrder(flatten(tr("lanServer.scanning"),*host.language));
        heading(12,tr("multiplayer.title"));
        list = &add<SelectionList>({0,33,width,height-93},count()+1+int(lan.servers.size()),36,rowWidth);
        list->columns = columns;
        list->setCount(list->count);
        list->inWorld = false;
        list->drawRow = [this](GuiGraphics& g,int i,GuiRect r,int mx,int my,float) {
            if (list->columns > 1) g.enableScissor(r.x,r.y,r.right(),r.bottom());  // 긴 글이 옆 카드로 넘어가지 않게
            drawRow(g,i,r,mx,my);
            if (list->columns > 1) g.disableScissor();
        };
        list->onClick = [this](int i,const MousePress& e) {
            if (i < count()) {
                auto r = list->rowBox(i);
                int dx = int(e.x)-r.x-2, dy = int(e.y)-r.y-2;
                if (dx >= 0 && dx < 32 && dy >= 0 && dy < 32) {
                    if (dx >= 16) { join(i); return false; }
                    if (!order.empty()) return true;  // 정렬한 목록에는 옮기는 화살표가 없다
                    int to = i + (dy < 16 ? -1 : 1);
                    if (to >= 0 && to < count()) { swapRows(i,to); return false; }
                }
            }
            if (e.twice) join(i);
            return true;
        };
        submit = &add<Button>({x-154,y,100,20},tr("selectServer.select"),[this] { join(list->selected); });
        add<Button>({x-50,y,100,20},tr("selectServer.direct"),[this] { open(Page::Direct); });
        add<Button>({x+54,y,100,20},tr("selectServer.add"),[this] {
            lobby->adding = list->selected >= 0 && list->selected < count() && !listed(list->selected) ? entry(list->selected).ip : "";  // 고른 것이 목록에 없는 최근 서버면 그것을 더한다
            open(Page::New);
        });
        edit = &add<Button>({x-154,y+24,74,20},tr("selectServer.edit"),[this] { open(Page::Edit); });
        remove = &add<Button>({x-76,y+24,74,20},tr("selectServer.delete"),[this] { open(Page::Delete); });
        add<Button>({x+2,y+24,74,20},tr("selectServer.refresh"),[this] { refresh(); });
        add<Button>({x+80,y+24,74,20},tr("gui.back"),[this] { close(); });
        list->onSelect = [this](int index) {
            lobby->selected = listed(index) ? which(index) : order.empty() ? index : -1;  // 고치고 지우는 쪽은 저장된 차례로 센다
            submit->active = index >= 0 && index != count();
            edit->active = remove->active = listed(index);
        };
        list->setScroll(lobby->scroll);
        list->select(order.empty() ? lobby->selected : lobby->selected < 0 ? std::exchange(picked,-1) : int(std::find(order.begin(),order.end(),lobby->selected)-order.begin()));
        list->onSelect(list->selected);
    }
    void drawRow(GuiGraphics& g,int i,GuiRect box,int mx,int my) {
        int x = box.x + 2, y = box.y + 2;
        if (i == count()) {
            static const StyledText dots[] = {plainText("O o o"),plainText("o O o"),plainText("o o O"),plainText("o O o")};
            g.centeredText(scanningLabel,box.x+box.w/2,y+2,white);
            g.centeredText(dots[std::uint64_t(now(host)/300)&3],box.x+box.w/2,y+17,gray);
            return;
        }
        if (i > count()) {
            auto& local = lan.servers[i-count()-1];
            g.text(tr("lanServer.title"),x+35,y+1,white);
            g.text(local.name,x+35,y+12,gray);
            if (host.options.hideServerAddress) g.text(tr("selectServer.hiddenAddress"),x+35,y+23,gray);
            else g.text(local.ip,x+35,y+23,gray);
            return;
        }
        auto& data = entry(i);
        if (data.state == ServerData::State::Initial && lobby->hooks.network) (listed(i) ? pinger : directPinger).start(data);
        serverRow(g,i,data,box,mx,my);
    }
    void serverRow(GuiGraphics& g,int i,ServerData& data,GuiRect box,int mx,int my) {
        int x = box.x + 2, y = box.y + 2;
        auto& cache = which(i) < 0 ? directRows[-1-which(i)] : rows[which(i)];
        if (!cache.valid) cache.name = (!list || which(i) < 0) && data.name.empty() ?
            (host.options.hideServerAddress ? visualOrder(flatten(tr("selectServer.hiddenAddress"),g.language)) : plainText(data.ip)) : plainText(data.name);
        if (list) g.text(cache.name,x+35,y+1,white);
        if (!cache.valid) cache.lines = g.font.split(flatten(data.motd,g.language),box.w-38);
        for (int k = 0; k < std::min(2,int(cache.lines.size())); ++k) g.text(cache.lines[k],x+35,y+12+k*9,gray);
        g.blit(cache.icon,x,y,x+32,y+32,0,1,0,1);
        int pingX = box.right()-17;
        g.sprite(data.pingSprite(i,now(host)),pingX,y,10,8);
        if (!cache.valid) {
            // 바뀐 그림은 지금 그린 다음 프레임부터 보인다.
            if (cache.iconDirty && lobby->hooks.icon) {
                cache.iconDirty = false;
                if (cache.uploaded) lobby->hooks.icon(cache.icon,nullptr);
                cache.uploaded = false;
                cache.icon = unknownIcon;
                if (!data.icon.empty()) {
                    if (auto image = data.decodeIcon()) {
                        cache.icon = data.iconTexture();
                        lobby->hooks.icon(cache.icon,&*image);
                        cache.uploaded = true;
                    } else {
                        data.icon.clear();
                        if (list && which(i) >= 0) lobby->servers().save();
                    }
                }
            }
            bool old = data.state == ServerData::State::Incompatible;
            auto label = old ? data.version : data.status;
            if (old) label.style.color = 0xff5555;
            cache.status = visualOrder(flatten(label,g.language));
            cache.width = g.font.width(cache.status);
            cache.valid = true;
        }
        int statusX = pingX-cache.width-5;
        g.text(cache.status,statusX,y+1,gray);
        if (!list && statusX > x+41) {
            g.enableScissor(x+35,y,statusX-6,y+10);
            g.text(cache.name,x+35,y+1,white);
            g.disableScissor();
        }
        if (addons::Controls::serverAddress && !host.options.hideServerAddress && (list ? which(i) >= 0 : !data.name.empty())) {
            const int from = x+35+g.font.width(cache.name)+6;
            if (statusX-6-from > 12) {
                g.enableScissor(from,y,statusX-6,y+10);
                g.text(data.ip,from,y+1,0xff707070);
                g.disableScissor();
            }
        }
        if (my >= y && my <= y+8) {
            if (mx >= pingX && mx <= pingX+10) g.deferTooltip({visualOrder(flatten(data.pingTooltip(),g.language))},mx,my);
            else if (mx >= statusX && mx <= statusX+cache.width && !data.playerList.empty()) {
                std::vector<StyledText> tip;
                for (auto& player : data.playerList) tip.push_back(visualOrder(flatten(player,g.language)));
                g.deferTooltip(std::move(tip),mx,my);
            }
        }
        if (list && list->hoveredRow == i) {
            g.fill(x,y,x+32,y+32,Color(-1601138544));
            bool left = mx >= x && mx < x+16 && my >= y && my < y+32;
            bool right = mx >= x+16 && mx < x+32 && my >= y && my < y+32;
            if (right || (left && order.empty() && (my < y+16 ? i > 0 : i+1 < count()))) g.cursor = 11;
            g.sprite(right ? "server_list/join_highlighted" : "server_list/join",x,y,32,32);
            if (!order.empty()) return;
            if (i > 0) g.sprite(left && my < y+16 ? "server_list/move_up_highlighted" : "server_list/move_up",x,y,32,32);
            if (i+1 < count()) g.sprite(left && my >= y+16 ? "server_list/move_down_highlighted" : "server_list/move_down",x,y,32,32);
        }
    }

public:
    addons::Panel panel() const override { return page == Page::Title ? addons::Panel{"title", true} : addons::Panel{}; }  // 주소와 계정이 있는 나머지는 애드온에 보이지 않는다
    LobbyScreen(std::shared_ptr<Lobby> state, Page p) : WidgetScreen(state->host), lobby(std::move(state)), page(p) {
        escapeCloses = p != Page::Title && p != Page::Connecting;
        if (p == Page::Edit || p == Page::Delete) draft = lobby->servers().visible.at(lobby->selected);
        if (p == Page::Direct) draft.ip = host.options.lastServer;
        if (p == Page::New) draft.ip = std::exchange(lobby->adding,{});
        if (p == Page::Servers && lobby->hooks.network) lan.start();
    }
    void layout(int w,int h) override {
        Screen::layout(w,h);
        if (address) draft.ip = address->value();
        if (name) draft.name = name->value();
        if (list) lobby->scroll = list->scroll, picked = list->selected;
        clearWidgets();
        switch (page) {
            case Page::Title: title(); break;
            case Page::Warning: warning(); break;
            case Page::Servers: serverMenu(); break;
            case Page::Direct: case Page::New: case Page::Edit: form(); break;
            case Page::Delete: confirmDelete(); break;
            case Page::Connecting:
                add<Button>({w/2-100,h/4+132,200,20},lobby->back ? Component::literal(phrase("Back to the last server","이전 서버로 돌아가기")) : tr("gui.cancel"),[this] {
                    if (lobby->cancel) lobby->cancel();
                    else open(Page::Servers);
                });
                break;
        }
    }
    void draw(GuiGraphics& g,int mx,int my,float t) override {
        g.nextStratum();
        if (page == Page::Title) {
            g.nextStratum();
            drawTitle(g,mx,my,t);
            return;
        }
        lobby->background(g);
        if (host.options.menuBackgroundBlurriness >= 1) g.blurBeforeThisStratum();
        g.blit("minecraft:textures/gui/menu_background.png",0,0,width,height,0,float(width)/32,0,float(height)/32);
        g.nextStratum();
        if (address) drawForm(g,mx,my,t);
        else drawWidgets(g,mx,my,t);
        if (page == Page::Connecting)
            g.centeredText(lobby->status ? lobby->status() : tr("connect.connecting"),width/2,height/2-50,white);
    }
    bool key(const KeyPress& e) override {
        if (page == Page::Direct && focused() == address && submit->active && (e.key == 40 || e.key == 88)) {
            accept();
            return true;
        }
        if (list && list == focused() && list->selected >= 0) {
            int i = list->selected;
            if (i != count() && (e.key == 40 || e.key == 44 || e.key == 88)) { join(i); return true; }
            if (i < count() && order.empty() && e.mods.shift() && ((e.key == 81 && i+1 < count()) || (e.key == 82 && i))) {
                swapRows(i,i+(e.key == 81 ? 1 : -1));
                return true;
            }
        }
        if (WidgetScreen::key(e)) return true;
        if (list && e.code == 1073741886) { refresh(); return true; }
        return false;
    }
    void tick() override {
        if (address && !preview.visible.empty()) {
            // 입력 중인 주소와 아이콘을 servers.dat에 남기지 않는다.
            pinger.poll(preview,[this](int, bool icon) { rows[0].valid = false; rows[0].iconDirty |= icon; },false);
        }
        if (!list || !lobby->hooks.network) return;
        directPinger.poll(direct,[this](int i,bool icon) {
            directRows[i].valid = false;
            directRows[i].iconDirty |= icon;
        },false);
        pinger.poll(lobby->servers(),[this](int i,bool icon) {
            rows[i].valid = false;
            rows[i].iconDirty |= icon;
        });
        settle();
        if (lan.poll()) list->setCount(count()+1+int(lan.servers.size()));
    }
    void close() override {
        if (escapeCloses) open(page == Page::Servers || page == Page::Warning ? Page::Title : Page::Servers);
    }
    void closed() override {
        if (stopped) return;
        stopped = true;
        if (address) pinger.cancel(), releaseIcons();
        if (list) {
            lobby->scroll = list->scroll;
            pinger.cancel(), directPinger.cancel();
            lan.stop();
            for (auto& server : lobby->servers().visible)
                if (server.state == ServerData::State::Pinging) server.state = ServerData::State::Initial;
            releaseIcons();
        }
        if (page == Page::Direct && address) {
            host.options.lastServer = address->value();
            lobby->save();
        }
    }
};
}  // namespace

std::unique_ptr<Screen> titleScreen(ScreenHost& h, LobbyHooks hooks) {
    return std::make_unique<LobbyScreen>(std::make_shared<Lobby>(h,std::move(hooks)),Page::Title);
}
std::unique_ptr<Screen> multiplayerScreen(ScreenHost& h, LobbyHooks hooks) {
    return std::make_unique<LobbyScreen>(std::make_shared<Lobby>(h,std::move(hooks)),Page::Servers);
}
std::unique_ptr<Screen> directJoinScreen(ScreenHost& h, LobbyHooks hooks) {
    return std::make_unique<LobbyScreen>(std::make_shared<Lobby>(h,std::move(hooks)),Page::Direct);
}
std::unique_ptr<Screen> connectingScreen(ScreenHost& h, std::function<Component()> status,
                                        std::function<void()> cancel, LobbyHooks hooks, bool back) {
    auto lobby = std::make_shared<Lobby>(h,std::move(hooks));
    lobby->back = back;
    lobby->status = std::move(status);
    lobby->cancel = std::move(cancel);
    return std::make_unique<LobbyScreen>(std::move(lobby),Page::Connecting);
}
}  // namespace mc
