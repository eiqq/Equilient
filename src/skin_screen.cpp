#include "skin_screen.h"
#include "connection.h"
#include "gui_pictures.h"
#include "instances.h"
#include "skin_image.h"
#include "words.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

namespace mc {
namespace {

Component say(const std::string& text) { return Component::literal(text); }
Component say(const char* english, const char* hangul) { return Component::literal(phrase(english, hangul)); }

void figure(GuiGraphics& g, const std::string& texture, bool slim) {  // 정면에서 본 몸. 16 x 32 칸, 그림의 한 점이 한 칸이다
    const int arm = slim ? 3 : 4;
    const struct { int x, y, w, h, u, v, overU, overV; } parts[] = {{4, 0, 8, 8, 8, 8, 40, 8}, {4, 8, 8, 12, 20, 20, 20, 36}, {4 - arm, 8, arm, 12, 44, 20, 44, 36}, {12, 8, arm, 12, 36, 52, 52, 52}, {4, 20, 4, 12, 4, 20, 4, 36}, {8, 20, 4, 12, 20, 52, 4, 52}};
    for (const auto& p : parts) for (const auto& [u, v] : {std::pair{p.u, p.v}, {p.overU, p.overV}})
        g.blit(texture, p.x, p.y, p.x + p.w, p.y + p.h, float(u) / 64, float(u + p.w) / 64, float(v) / 64, float(v + p.h) / 64);
}

class SkinScreen final : public WidgetScreen {
    struct Room {  // 모장과 폴더에서 가져온 것
        wardrobe::Look look;
        std::optional<Image> worn;  // 지금 입은 그림. 기본 스킨이거나 받지 못했으면 없다
        std::vector<wardrobe::Kept> shelf;
        std::string trouble;
    };
    struct Tile {  // 스킨 표의 한 칸
        int at = -1;  // shelf 의 차례. -1 게임에 든 기본 스킨, -2 보관함에 없는 지금 스킨
        std::string name, texture;
        bool slim = false, up = false;  // up: 그림을 올렸다
    };
    enum Tab { Shelf, Capes };
    SkinHooks hooks;
    const Uuid id;
    const std::string name;
    std::unique_ptr<login::SignIn> renewing;  // 하루가 지난 토큰을 다시 받는 중
    std::future<Room> work;                   // 모장과 주고받는 중. 화면이 먼저 사라지면 결과는 버려진다 (background)
    bool changing = false;                    // work 가 바꾸는 일인가 묻는 일인가
    std::optional<Room> room;                 // 아직 모르면 없다
    std::vector<Tile> tiles;
    int worn = 0, chosen = 0;                 // tiles 의 차례
    bool slim = false, wornSlim = false;      // 고른 팔 · 지금 입은 팔
    std::string assigned;                     // 스킨을 올리지 않은 계정에 모장이 정해 준 기본 스킨과 그 팔
    bool assignedSlim = false;
    Tab tab = Shelf, laid = Shelf;            // laid: 지난번에 짠 탭
    bool reveal = false;                      // 고른 칸이 보이게 굴린다
    std::filesystem::file_time_type stamp{};  // 보관함 폴더를 읽은 때
    int ticks = 0;
    int cape = 0;                             // 0 이면 없음, 아니면 look.capes 의 차례 + 1
    SelectionList* grid = nullptr;
    Button *wear = nullptr, *fit = nullptr, *drop = nullptr;
    std::string told;
    std::uint32_t color = 0xffe0e0e0;
    std::vector<StyledText> lines;
    GuiRect mirror{}, side{};
    int toldY = 0;
    float turnX = -5, turnY = 30;
    bool turning = false;

    const login::Player* player() const {
        const login::Player* p = hooks.accounts->active();
        return p && p->id == id ? p : nullptr;
    }
    void tell(std::string text, std::uint32_t c = 0xffe0e0e0) {
        told = std::move(text), color = c;
        if (width) lines = host.font->split(flatten(say(told), *host.language), side.w);
    }
    bool busy() const { return renewing || work.valid(); }
    int cloak() const {  // 지금 단 망토
        for (std::size_t i = 0; room && i < room->look.capes.size(); i++) if (room->look.capes[i].on) return int(i) + 1;
        return 0;
    }
    bool changed() const { return room && (chosen != worn || slim != wornSlim || cape != cloak()); }
    int shown() const { return !room ? 0 : tab == Capes ? int(room->look.capes.size()) + 1 : int(tiles.size()); }
    int marked() const { return !room ? -1 : tab == Capes ? cape : chosen; }

    static Room gather(wardrobe::Look look, const wardrobe::Fetch& fetch, const std::filesystem::path& folder) {
        Room out{std::move(look), {}, wardrobe::kept(folder), {}};
        if (!out.look.skin.empty()) try { out.worn = wardrobe::read(fetch(out.look.skin)); } catch (const std::exception&) {}  // 못 받으면 보관함의 것과 견주지 못할 뿐이다
        return out;
    }
    void ask() {  // 지금 모습을 묻는다. 토큰이 하루를 다 썼으면 먼저 새로 받는다
        const login::Player* p = player();
        if (!p) return hooks.back(std::nullopt);
        if (!p->fresh()) renewing = std::make_unique<login::SignIn>(hooks.client, p->refresh);
        else work = background([send = hooks.send, fetch = hooks.fetch, folder = hooks.folder, token = p->token] { return gather(wardrobe::look(send, token), fetch, folder); });
        tell(phrase("Checking your present skin...", "지금 스킨을 확인하는 중..."));
    }
    void arrange(const std::filesystem::path& pick = {}) {  // 표를 새로 짠다. pick: 골라 둘 파일. 없으면 지금 입은 것
        tiles.clear(), worn = -1, wornSlim = room->look.slim, reveal = true, stamp = touched();
        const PlayerSkin usual = hooks.dressed(id, wardrobe::textures({}, false, {}));
        assigned = usual.bodyId.substr(usual.bodyId.rfind('/') + 1), assigned = assigned.substr(0, assigned.find('.')), assignedSlim = usual.slim;
        int found = -1;
        for (std::size_t i = 0; i < room->shelf.size(); i++) {
            const auto& k = room->shelf[i];
            if (found < 0 && room->worn && wardrobe::same(k.image, *room->worn)) found = int(i);
            tiles.push_back({int(i), k.name, "equilient:skin/" + k.file.filename().u8string(), k.slim, false});
        }
        for (const char* n : wardrobe::kStandard) {  // 게임에 든 것은 처음부터 보관함에 있다 (제작자). 처음에 보이는 팔은 공식 런처를 따른다
            const std::string one = n;
            if (room->look.skin.empty() && one == assigned) worn = int(tiles.size()), wornSlim = assignedSlim;
            tiles.push_back({-1, std::string(1, char(one[0] - 32)) + one.substr(1), one, one != "steve" && one != "zuri" && one != "kai" && one != "ari", true});
        }
        if (room->worn) for (const auto& std_ : hooks.standard) if (wardrobe::same(std_.image, *room->worn)) worn = int(std::find_if(tiles.begin(), tiles.end(), [&](const Tile& t) { return t.at == -1 && t.texture == std_.name; }) - tiles.begin());
        if (worn < 0 && found >= 0) worn = found;
        else if (worn < 0) tiles.insert(tiles.begin(), Tile{-2, phrase("Present skin", "지금 스킨"), {}, room->look.slim, true}), worn = 0;
        chosen = worn;
        for (std::size_t i = 0; i < tiles.size(); i++) if (tiles[i].at >= 0 && room->shelf[std::size_t(tiles[i].at)].file == pick) chosen = int(i);
        slim = chosen == worn ? wornSlim : tiles[std::size_t(chosen)].slim;
    }
    std::filesystem::file_time_type touched() const {
        std::error_code none;
        const auto t = std::filesystem::last_write_time(hooks.folder, none);
        return none ? std::filesystem::file_time_type{} : t;
    }
    void reread() {  // 탐색기에서 넣거나 뺐다. 고르던 것은 그대로
        const Tile was = tiles[std::size_t(chosen)];
        const auto file = was.at >= 0 ? room->shelf[std::size_t(was.at)].file : std::filesystem::path();
        const bool arm = slim;
        room->shelf = wardrobe::kept(hooks.folder), arrange(file);
        if (was.at == -1) chosen = int(std::find_if(tiles.begin(), tiles.end(), [&](const Tile& t) { return t.at == -1 && t.texture == was.texture; }) - tiles.begin());
        const Tile& now = tiles[std::size_t(chosen)];
        if ((was.at < 0 && now.at == was.at) || (now.at >= 0 && !file.empty() && room->shelf[std::size_t(now.at)].file == file)) slim = arm;
        else tell(phrase("This is what you wear now.", "지금 입고 있는 스킨입니다."));  // 고르던 것이 없어져 입은 것으로 돌아왔다
        layout(width, height);
    }
    void choose(int i) {
        if (i < 0 || busy() || !room) return;
        chosen = i, slim = i == worn ? wornSlim : tiles[std::size_t(i)].slim, tell(i == worn ? phrase("This is what you wear now.", "지금 입고 있는 스킨입니다.") : tiles[std::size_t(i)].name), freshen();
    }
    void freshen() {  // 고른 것에 따라 단추만 바꾼다. 화면을 다시 짜면 표를 끌던 손이 끊긴다
        const bool ready = room && !busy();
        wear->active = room ? ready && changed() : !busy();
        if (fit) fit->active = ready, static_cast<CycleButton*>(fit)->index = slim;
        if (drop) drop->active = ready && tiles[std::size_t(chosen)].at >= 0 && chosen != worn;  // 입고 있는 것은 빼지 않는다
    }
    void take(const std::vector<std::filesystem::path>& files) {  // 보관함에 넣고 마지막 것을 입어 본다
        if (busy() || !room) return;
        auto shelf = wardrobe::kept(hooks.folder);
        const std::size_t before = shelf.size();
        std::filesystem::path at;
        std::string wrong;
        for (const auto& file : files) try {
            std::error_code none;
            if (!std::filesystem::is_regular_file(file, none)) throw wardrobe::Trouble(phrase("That is not a file.", "파일이 아닙니다."));
            if (std::filesystem::file_size(file, none) > 1 << 20 || none) throw wardrobe::Trouble(phrase("That file is too big for a skin.", "스킨으로 쓰기에는 너무 큰 파일입니다."));
            std::ifstream in(file, std::ios::binary);
            const Bytes png(std::istreambuf_iterator<char>(in), {});
            Image image = wardrobe::read(png);
            const bool arm = wardrobe::thin(image);
            at = wardrobe::keep(png, arm, hooks.folder, file.stem().u8string(), false, &shelf);
            if (std::none_of(shelf.begin(), shelf.end(), [&](const auto& k) { return k.file == at; })) shelf.push_back({at, {}, arm, std::move(image)});
        } catch (const wardrobe::Trouble& e) { if (wrong.empty()) wrong = e.what();
        } catch (const std::exception&) { if (wrong.empty()) wrong = phrase("The file could not be copied.", "파일을 보관함에 넣지 못했습니다."); }
        if (!at.empty()) room->shelf = wardrobe::kept(hooks.folder), tab = Shelf, arrange(at);
        if (!wrong.empty()) tell(wrong, 0xffff5555);
        else tell(shelf.size() != before ? phrase("Added. Press Apply to wear it.", "보관함에 넣었습니다. 적용을 눌러야 입습니다.") : chosen == worn ? phrase("This is what you wear now.", "지금 입고 있는 스킨입니다.") : phrase("You already have this one. Press Apply to wear it.", "이미 보관함에 있습니다. 적용을 눌러야 입습니다."));
        layout(width, height);
    }
    void discard() {
        const Tile& t = tiles[std::size_t(chosen)];
        if (busy() || t.at < 0 || chosen == worn) return;
        const bool gone = Instances::recycle(room->shelf[std::size_t(t.at)].file);
        room->shelf = wardrobe::kept(hooks.folder), arrange();
        gone ? tell(phrase("Moved to the Recycle Bin.", "휴지통으로 옮겼습니다.")) : tell(phrase("It could not be removed.", "빼지 못했습니다."), 0xffff5555);
        layout(width, height);
    }
    void apply() {
        const login::Player* p = player();
        if (!p || busy() || !changed()) return;
        if (!p->fresh()) return ask(), layout(width, height);  // 이 화면을 하루 가까이 열어 두었다. 새로 받고 다시 고르게 한다
        const Tile& t = tiles[std::size_t(chosen)];
        wardrobe::Change c;
        std::optional<wardrobe::Kept> one;
        if (t.at >= 0) one = room->shelf[std::size_t(t.at)];
        if (const bool other = chosen != worn || slim != wornSlim; t.at == -1 && other) {  // 기본 스킨은 팔마다 그림이 따로다. 모장이 정해 준 그것이면 올린 것을 지우기만 한다
            const auto it = std::find_if(hooks.standard.begin(), hooks.standard.end(), [&](const auto& s) { return s.name == t.texture && s.slim == slim; });
            if (t.texture == assigned && slim == assignedSlim) c.bare = true;
            else if (it != hooks.standard.end()) c.png = it->png, c.slim = slim;
            else return tell(phrase("The game has no picture for this skin.", "게임 파일에 이 스킨의 그림이 없습니다."), 0xffff5555);
        } else if (other) c.slim = slim;  // 건드리지 않은 팔은 말하지 않는다. 그사이 다른 곳에서 바뀌었을 수 있다
        if (one && chosen != worn) {
            std::ifstream in(one->file, std::ios::binary);
            c.png = Bytes(std::istreambuf_iterator<char>(in), {});
            bool held = false;
            try { held = wardrobe::same(wardrobe::read(*c.png), one->image); } catch (const std::exception&) {}
            if (!held) return reread(), tell(phrase("That file was changed or removed meanwhile. Please choose again.", "그사이 파일이 바뀌었거나 없어졌습니다. 다시 골라 주세요."), 0xffff5555);  // 보이는 것과 다른 것을 올리지 않는다
        }
        c.seen = room->look.skin;
        if (cape != cloak()) c.cape = cape ? room->look.capes[std::size_t(cape) - 1].id : std::string();
        *hooks.busy = changing = true, tell(phrase("Changing...", "바꾸는 중..."));
        work = background([send = hooks.send, fetch = hooks.fetch, token = p->token, c = std::move(c), one = std::move(one), folder = hooks.folder, name = name, standard = hooks.standard] {
            wardrobe::Outcome done = wardrobe::apply(send, fetch, token, c, folder, name, standard);
            if (one && c.slim && *c.slim != one->slim) try { wardrobe::arms(*one, *c.slim); } catch (const std::exception&) {}  // 다음에도 이 팔로. 못 적어도 입은 것은 입은 것이다
            Room out = gather(std::move(done.look), fetch, folder);
            return out.trouble = std::move(done.trouble), out;
        });
        layout(width, height);
    }
    std::string cloth(int i) const { return i ? hooks.cloth(room->look.capes[std::size_t(i) - 1].url) : std::string(); }
    PlayerSkin look(const Tile& t, bool thin, const std::string& cloak) const {  // 이 칸의 것을 입은 모습
        PlayerSkin out = hooks.dressed(id, wardrobe::textures(t.at == -2 ? room->look.skin : std::string(), thin, cloak));
        if (t.at != -2) out.body = nullptr, out.bodyId = t.at >= 0 ? t.texture : std::string("minecraft:textures/entity/player/") + (thin ? "slim/" : "wide/") + t.texture + ".png";
        return out.slim = thin, out;
    }
    void raise(Tile& t) { if (!std::exchange(t.up, true)) hooks.texture(t.texture, modernSkin(room->shelf[std::size_t(t.at)].image)); }
    void label(GuiGraphics& g, GuiRect r, const std::string& text, bool on) const {
        const Component c = say(on ? phrase("Worn", "입는 중") : text.c_str());
        const int w = widgets::width(host, c);
        g.enableScissor(r.x + 2, std::max(r.y, grid->box.y), r.right() - 2, std::min(r.bottom(), grid->box.bottom()));
        g.text(c, w > r.w - 6 ? r.x + 3 : r.x + (r.w - w) / 2, r.bottom() - 11, on ? 0xff55ff55 : 0xffa0a0a0);
        g.disableScissor();
    }
    void drawSkin(GuiGraphics& g, int i, GuiRect r) {
        Tile& t = tiles[std::size_t(i)];
        raise(t);
        const PlayerSkin p = look(t, i == chosen ? slim : i == worn ? wornSlim : t.slim, {});
        const float size = std::round(1.35f * float(g.guiScale())) / float(g.guiScale());  // 그림의 한 점이 화면의 점 몇 개에 딱 맞게
        g.push(), g.translate(float(r.x) + (float(r.w) - 16 * size) / 2, float(r.y + 4)), g.scale(size, size);
        figure(g, p.bodyId, p.slim);
        g.pop();
        label(g, r, t.name, i == worn);
    }
    void drawCape(GuiGraphics& g, int i, GuiRect r) {
        const int x = r.x + r.w / 2 - 12, y = r.y + 7;
        if (const std::string t = cloth(i); !t.empty()) g.blit(t, x, y, x + 24, y + 38, 1.f / 64, 11.f / 64, 1.f / 32, 17.f / 32);  // 망토의 바깥면
        else g.outline(x, y, 24, 38, 0xff505050), g.text(say(i ? "..." : "x"), x + (i ? 9 : 10), y + 15, 0xff707070);
        label(g, r, i ? room->look.capes[std::size_t(i) - 1].name : phrase("None", "없음"), i == cloak());
    }

public:
    SkinScreen(ScreenHost& h, SkinHooks init) : WidgetScreen(h), hooks(std::move(init)), id(hooks.accounts->active()->id), name(hooks.accounts->active()->name) { ask(); }

    int scale(int w, int h) const override { return hooks.scale(w, h); }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        const std::size_t held = std::size_t(std::find_if(children.begin(), children.end(), [this](const auto& c) { return c.get() == focused(); }) - children.begin());  // 방금 쓴 칸에 머문다
        const double scrolled = grid ? grid->scroll : 0;
        const bool turned = std::exchange(laid, tab) != tab;  // 탭마다 칸의 차례가 다르다
        clearWidgets(), grid = nullptr, fit = drop = nullptr;
        const int total = std::min(w - 24, 520), x = (w - total) / 2, low = h - 30, top = 44;
        mirror = {x, top, std::clamp(total * 3 / 10, 84, 150), low - 8 - top}, side = {mirror.right() + 10, top, total - mirror.w - 10, low - 8 - top};
        const bool ready = room && !busy();
        const int half = (side.w - 4) / 2;
        const auto page = [&](const Component& text, Tab which) {
            Button& b = add<Button>({side.x + int(which) * (half + 4), top, half, 20}, text, [this, which] {
                if (std::exchange(tab, which) != which) grid->scroll = 0, layout(width, height);
            });
            if (tab == which) b.highlight = true;
        };
        const auto counted = [](const char* text, std::size_t n) { return say(text + (n ? " (" + std::to_string(n) + ")" : std::string())); };
        page(say("Skins", "스킨 보관함"), Shelf), page(counted(phrase("Capes", "망토"), room ? room->look.capes.size() : 0), Capes);

        toldY = low - 6 - 18;
        int floor = toldY - 5;
        if (tab == Shelf) {  // 좁으면 두 줄로
            const int across = side.w >= 300 ? 4 : 2, wide = (side.w - 4 * (across - 1)) / across, y = floor - (across == 4 ? 20 : 44);
            int n = 0;
            const auto place = [&] { const int i = n++; return GuiRect{side.x + i % across * (wide + 4), y + i / across * 24, wide, 20}; };
            add<Button>(place(), say("Add file...", "파일 추가..."), [this] { if (const auto file = hooks.chooseFile()) take({*file}); }).active = ready;
            fit = &add<CycleButton>(place(), say("Arms", "팔"), std::vector<Component>{say("Wide", "보통"), say("Slim", "얇게")}, slim, [this](int i) { slim = i != 0, freshen(); });
            drop = &add<Button>(place(), say("Remove", "빼기"), [this] { discard(); });
            add<Button>(place(), say("Open folder", "폴더 열기"), [this] { hooks.openFolder(); });
            floor = y - 5;
        }
        constexpr int kTile = 48, kTall = 68;
        const GuiRect box{side.x, top + 25, side.w, floor - top - 25};
        grid = &add<SelectionList>(box, shown(), kTall, kTile);
        grid->inWorld = false, grid->columns = std::max(1, (side.w - 16 + SelectionList::kGap) / (kTile + SelectionList::kGap)), grid->active = ready;
        grid->setCount(grid->count), grid->setScroll(scrolled), grid->selected = marked();
        grid->drawRow = [this](GuiGraphics& g, int i, GuiRect r, int, int, float) { tab == Capes ? drawCape(g, i, r) : drawSkin(g, i, r); };
        grid->onSelect = [this](int i) {
            if (i < 0) return void(grid->selected = marked());  // 늘 하나는 골라져 있다
            if (tab != Capes) return choose(i);
            cape = i, tell(i ? room->look.capes[std::size_t(i) - 1].name : phrase("No cape", "망토 없음")), freshen();
        };

        const int button = std::min(150, total / 2 - 2);
        if (std::exchange(reveal, false) && grid->selected >= 0) grid->ensureVisible(grid->selected);
        wear = &add<Button>({w / 2 - button - 2, low, button, 20}, room || busy() ? say("Apply", "적용") : say("Try again", "다시 시도"), [this] { room ? apply() : (ask(), layout(width, height)); });
        Button& leave = add<Button>({w / 2 + 2, low, button, 20}, say("Back", "뒤로"), [this] { close(); });
        leave.active = !changing;  // 바꾸는 도중에 나가면 되었는지 모르게 된다
        if (room) freshen();
        else wear->active = !busy(), fit ? void(fit->active = false) : void(), drop ? void(drop->active = false) : void();
        tell(told, color);
        setFocus(turned ? children[std::size_t(tab)].get() : held < children.size() && children[held]->active ? children[held].get() : &leave);
    }
    void draw(GuiGraphics& g, int mx, int my, float partial) override {
        g.nextStratum();
        hooks.background(g);
        if (host.options.menuBackgroundBlurriness >= 1) g.blurBeforeThisStratum();
        g.blit("minecraft:textures/gui/menu_background.png", 0, 0, width, height, 0, float(width) / 32, 0, float(height) / 32);
        g.nextStratum();
        g.centeredText(say("Skin and cape", "스킨과 망토"), width / 2, 14, 0xffffffff);
        g.centeredText(say(name), width / 2, 27, 0xffa0a0a0);
        g.fill(mirror.x, mirror.y, mirror.right(), mirror.bottom(), 0x60000000);
        const int tall = std::min(mirror.h - 8, mirror.w * 3 / 2);  // 팔을 벌린 너비까지 든다
        const GuiRect body{mirror.x, mirror.y + (mirror.h - tall) / 2, mirror.w, tall};
        if (room) raise(tiles[std::size_t(chosen)]), hooks.body(g, body, look(tiles[std::size_t(chosen)], slim, cape ? room->look.capes[std::size_t(cape) - 1].url : std::string()), turnX, turnY);
        else hooks.body(g, body, hooks.dressed(id, wardrobe::textures({}, false, {})), turnX, turnY);
        if (mx >= mirror.x && mx < mirror.right() && my >= mirror.y && my < mirror.bottom()) g.cursor = 11;
        drawWidgets(g, mx, my, partial);
        for (std::size_t i = 0; i < std::min<std::size_t>(lines.size(), 2); i++) g.text(lines[i], side.x, toldY + 9 * int(i), color);
    }
    void tick() override {
        if (renewing && renewing->done()) {
            const auto end = std::move(renewing);
            if (!end->player()) {
                if (end->why() == login::Why::Expired) return hooks.back(end->why());
                return tell(phrase("The sign-in service could not be reached. Please try again later.", "로그인 서비스에 연결하지 못했습니다. 잠시 뒤에 다시 해 주세요."), 0xffff5555), layout(width, height);
            }
            hooks.accounts->remember(*end->player()), ask();
            return layout(width, height);
        }
        if (room && !busy() && ++ticks % 20 == 0 && touched() != stamp) return reread();
        if (!work.valid() || work.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        const bool was = std::exchange(changing, *hooks.busy = false);
        try {
            Room got = work.get();
            const std::string trouble = got.trouble;
            room = std::move(got), cape = cloak(), arrange();
            if (was) {
                hooks.worn(id, wardrobe::textures(room->look.skin, room->look.slim, cape ? room->look.capes[std::size_t(cape) - 1].url : std::string()));
                trouble.empty() ? tell(phrase("Done. Servers you are on show it after you join again.", "바꿨습니다. 들어가 있는 서버에서는 다시 들어가야 보입니다."), 0xff55ff55) : tell(trouble, 0xffffff55);
            } else tell(phrase("Choose one and press Apply. You can also drop a skin file here.", "고른 다음 적용을 누르세요. 스킨 파일을 끌어다 놓아도 됩니다."));
        } catch (const std::exception& e) { tell(e.what(), 0xffff5555); }  // Trouble 의 글은 사람에게 보일 것이다
        layout(width, height);
    }
    void filesDropped(const std::vector<std::string>& files) override {
        std::vector<std::filesystem::path> all;
        for (const auto& f : files) all.push_back(std::filesystem::u8path(f));
        take(all);
    }
    bool key(const KeyPress& e) override {
        const bool did = WidgetScreen::key(e);
        if (grid && grid->selected >= 0 && grid->selected != marked()) grid->onSelect(grid->selected);  // 키보드로 표에 들어오면 테두리만 먼저 쳐진다. 테두리 친 것이 고른 것이다
        return did;
    }
    bool pressed(const MousePress& e) override {
        if (e.button == 1 && e.x >= mirror.x && e.x < mirror.right() && e.y >= mirror.y && e.y < mirror.bottom()) return turning = true;
        return WidgetScreen::pressed(e);
    }
    bool released(const MousePress& e) override {
        if (e.button == 1 && std::exchange(turning, false)) return true;
        return WidgetScreen::released(e);
    }
    bool dragged(const MousePress& e, double dx, double dy) override {
        if (!turning) return WidgetScreen::dragged(e, dx, dy);
        GuiPictures::dragSkin(turnX, turnY, dx, dy);
        return true;
    }
    void close() override { if (!changing) hooks.back(std::nullopt); }
};

}  // namespace

std::unique_ptr<Screen> skinScreen(ScreenHost& h, SkinHooks hooks) { return std::make_unique<SkinScreen>(h, std::move(hooks)); }

}  // namespace mc
