#include "launcher_screen.h"
#include "picture_file.h"
#include "app_name.h"
#include "json.h"
#include "version.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <fstream>
#include <future>
#include <iterator>
#include <set>

namespace mc {
namespace {

// 바닐라에 없는 화면이라 옮긴 말도 없다. 영어와 한국어를 나란히 적고, 톱니바퀴에서 고른 쪽을 보인다
Component say(const char* text) { return Component::literal(text); }
Component say(const char* english, const char* hangul) { return say(phrase(english, hangul)); }

Component reason(login::Why why) {
    using login::Why;
    switch (why) {
        case Why::Network: return say("Could not reach the Internet.", "인터넷에 연결하지 못했습니다.");
        case Why::Expired: return say("Your sign-in has expired. Please sign in again.", "로그인이 만료되었습니다. 다시 로그인해 주세요.");
        case Why::NoXbox: return say("This account has no Xbox profile. Sign in once at minecraft.net to create it.", "이 계정에는 Xbox 프로필이 없습니다. minecraft.net에서 한 번 로그인하면 만들어집니다.");
        case Why::Country: return say("Xbox Live is not available in your country.", "이 국가에서는 Xbox Live를 쓸 수 없습니다.");
        case Why::Adult: return say("This account needs adult verification at xbox.com.", "이 계정은 xbox.com에서 성인 인증을 해야 합니다.");
        case Why::Child: return say("This is a child account. An adult has to add it to a Microsoft family group.", "자녀 계정입니다. 보호자가 Microsoft 가족 그룹에 추가해야 합니다.");
        case Why::Banned: return say("This account is banned from Xbox.", "이 계정은 Xbox에서 정지되었습니다.");
        case Why::NotApproved: return say("Mojang has not approved sign-in for this client yet.", "Mojang이 아직 이 클라이언트의 로그인을 승인하지 않았습니다.");
        case Why::NotOwned: return say("This account does not own Minecraft: Java Edition.", "Minecraft: Java Edition을 구매하지 않은 계정입니다.");
        case Why::NoName: return say("This account has no player name yet. Choose one at minecraft.net first.", "이 계정에는 아직 플레이어 이름이 없습니다. 먼저 minecraft.net에서 정해 주세요.");
        default: return say("The sign-in service failed. Please try again later.", "로그인 서비스에 문제가 있습니다. 잠시 뒤에 다시 해 주세요.");
    }
}

constexpr const char* kIcons[] = {"mint", "core", "sunset", "violet", "equal", "half", "ink"};  // data/icon_*.png (개발 판은 src/icons/*.png)
constexpr const char* kPlain = "minecraft:textures/block/grass_block_side.png";

struct IconButton final : Button {
    std::string texture, value;  // value: Instance::icon
    bool chosen = false;
    using Button::Button;
    void render(GuiGraphics& g, int, int, float) override {
        g.fill(box.x, box.y, box.right(), box.bottom(), chosen ? 0xffffffff : highlighted() ? 0xffa0a0a0 : 0xff303030);
        g.fill(box.x + 1, box.y + 1, box.right() - 1, box.bottom() - 1, 0xff000000);
        g.blit(texture, box.x + 2, box.y + 2, box.right() - 2, box.bottom() - 2, 0, 1, 0, 1);
    }
};

class LauncherScreen final : public WidgetScreen {
    LauncherHooks hooks;
    std::unique_ptr<login::SignIn> signing;
    bool browsing = false;
    enum class Mode { Main, Create, Copy, Edit, Delete, Settings } mode = Mode::Main;
    SelectionList *list = nullptr, *people = nullptr, *extras = nullptr;  // extras: 고치는 화면의 애드온 목록
    Button *remove = nullptr, *forget = nullptr, *renew = nullptr;
    update::Updater::State offer = update::Updater::Idle;  // 단추에 적어 둔 새 판 확인의 상태
    int percent = 0;
    EditBox* name = nullptr;
    std::filesystem::path picked;      // 고른 인스턴스의 폴더. 이름을 바꾸면 목록의 차례가 달라진다
    std::vector<bool> running;
    std::vector<Component> heads;
    std::vector<StyledText> hint, status, notice;  // 가운데의 글, 단추 위의 글, 맨 아래의 안내
    int hintX = 0, hintY = 0, statusY = 0;
    GuiRect gear{};
    std::uint32_t statusColor = 0xffffffff;
    std::string typed, failed, done;   // 적던 이름, 안 된 까닭, 된 일
    std::string icon;                  // 이름을 적는 화면에서 고른 아이콘 (Instance::icon)
    std::string version;               // 이름을 적는 화면에서 고른 버전
    std::pair<int, int> size{};        // 고치는 화면에서 고른 창의 크기
    std::set<std::string> equipped;    // 고치는 화면에서 켠 애드온
    std::vector<std::shared_ptr<const addons::Package>> packs;  // 그 인스턴스의 addons 폴더에 든 것. 이름 순. 목록에서 함께 빌드한 것 다음에 온다
    std::set<std::string> off;         // 그 가운데 끈 것
    std::optional<Image> picture;      // 새로 고른 그림. 저장할 때 적는다
    std::set<std::string> loaded;      // 올려 둔 icon.png 의 주인들
    std::future<std::size_t> copying;  // 큰 리소스팩까지 베끼면 몇 초 걸린다
    int ticks = 0, starting = 0;       // starting: 게임을 켰다. 창이 뜰 때까지 남은 틱. 두 번 눌러 둘이 켜지지 않게

    std::vector<Instance>& all() const { return hooks.instances->list; }
    int scale(int w, int h) const override {  // 고정 배율. 마인크래프트의 자동 배율은 창이 커지면 단추도 따라 커져 휴대 전화 화면 같아진다
        const int most = std::max(1, std::min(w / 320, h / 240));
        return std::clamp(hooks.settings->scale ? hooks.settings->scale : int(std::lround(2 * hooks.display)), 1, most);
    }
    int index() const {
        const std::size_t i = hooks.instances->indexOf(picked);
        return i < all().size() ? int(i) : 0;
    }
    Instance& one() const { return all()[std::size_t(index())]; }
    std::string textureOf(const Instance& i) {
        if (i.icon.empty()) return kPlain;
        if (i.icon != "file") return std::find(std::begin(kIcons), std::end(kIcons), i.icon) == std::end(kIcons) ? kPlain : "equilient:icon/" + i.icon;
        const std::string id = "equilient:icon/of/" + i.home.u8string();
        if (loaded.insert(id).second) {
            const auto image = Image::load(i.home.parent_path() / "icon.png");
            hooks.texture(id, image ? *image : Image{1, 1, {80, 80, 80, 255}});
        }
        return id;
    }
    void pick(const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        auto image = decodePicture(Bytes(std::istreambuf_iterator<char>(in), {}), 128, 128);
        if (!image) failed = phrase("That file is not a picture.", "그림 파일이 아닙니다.");
        else {  // 정사각형으로. 모자라는 곳은 비워 둔다
            const int side = std::max(image->width, image->height), left = (side - image->width) / 2, top = (side - image->height) / 2;
            Image square{side, side, std::vector<std::uint8_t>(std::size_t(side) * std::size_t(side) * 4)};
            for (int y = 0; y < image->height; y++) std::copy_n(image->rgba.begin() + std::ptrdiff_t(y) * image->width * 4, image->width * 4, square.rgba.begin() + (std::ptrdiff_t(y + top) * side + left) * 4);
            hooks.texture("equilient:icon/new", square);
            picture = std::move(square), icon = "file", failed.clear();
        }
        layout(width, height);
    }
    std::vector<StyledText> split(const Component& text, int w) const { return host.font->split(flatten(text, *host.language), w); }

    void show(Mode next) {
        mode = next, failed.clear(), done.clear(), hooks.failed.reset();
        version = next == Mode::Create ? kVersions[0] : one().version;
        typed = next == Mode::Edit ? one().name : hooks.instances->fresh(next == Mode::Copy ? one().name : version);
        icon = next == Mode::Edit || next == Mode::Copy ? one().icon : "", picture.reset(), equipped = one().addons, off = one().off, size = one().size;
        if (next == Mode::Edit) scan();
        layout(width, height);
    }
    void scan() {  // addon.json 만 읽는다
        packs = addons::packages(one().home / "addons", version, off);
        std::stable_sort(packs.begin(), packs.end(), [](const auto& a, const auto& b) { return _stricmp(a->addon.name.now(), b->addon.name.now()) < 0; });
        if (extras) extras->setCount(int(addons::all().size() + packs.size()));  // 그사이 폴더에서 지웠을 수 있다
    }
    const addons::Package* pack(int row) const { return std::size_t(row) < addons::all().size() ? nullptr : packs[std::size_t(row) - addons::all().size()].get(); }
    void toggle(int row) {
        const addons::Package* p = pack(row);
        const addons::Addon& a = p ? p->addon : *addons::all()[std::size_t(row)];
        if ((p && !p->problem.empty()) || a.without.count(version)) return;  // 쓸 수 없는 것은 켜지 못한다
        std::set<std::string>& chosen = p ? off : equipped;
        if (!chosen.erase(a.id)) chosen.insert(a.id);
        if (p) scan();
    }
    void refresh() {
        running.clear();
        for (const Instance& i : all()) running.push_back(i.running());
    }
    void signIn() {
        if (hooks.client.empty()) return;
        hooks.failed.reset(), done.clear(), failed.clear(), browsing = true;
        try {
            signing = std::make_unique<login::SignIn>(hooks.client, host.browse);
        } catch (const login::Error& e) {
            hooks.failed = e.why;
        }
        layout(width, height);
    }
    void play() {
        const login::Player* who = hooks.accounts->active();
        if (signing || starting) return;
        if (!who || who->refresh.empty()) return signIn();  // 계정이 없거나, 다른 PC 에서 베껴 와 다시 로그인해야 한다
        hooks.failed.reset(), failed.clear();
        try {
            hooks.play(one()), done = phrase("Starting " + one().name + " as " + who->name + "...", who->name + " 계정으로 " + one().name + " 실행 중..."), starting = 40;
        } catch (const std::exception& e) {
            failed = e.what();
        }
        layout(width, height);
    }
    Component renewal() const {
        using U = update::Updater;
        switch (offer) {
            case U::Checking: return say("Checking...", "확인하는 중...");
            case U::Available: return say("New update", "새 업데이트");
            case U::Downloading: return Component::literal(phrase("Downloading ", "받는 중 ") + std::to_string(percent) + "%");
            case U::Done: return say("Restarting...", "다시 시작하는 중...");
            case U::Failed: return say("Try again", "다시 시도");
            default: return say("Check for updates", "업데이트 확인");
        }
    }
    void renewButton() {  // 글자만 바꾼다. 화면을 다시 짜면 목록을 끌던 손이 끊긴다
        using U = update::Updater;
        renew->message = renewal();
        renew->active = !signing && offer != U::Checking && offer != U::Downloading && offer != U::Done;
    }
    void finish() {  // 이름을 정했거나 지우겠다고 했다
        const Mode was = std::exchange(mode, Mode::Main);
        const std::string wanted = name ? name->value() : std::string();
        try {
            const auto dress = [icon = icon, picture = picture](Instances& to, std::size_t at) { to.dress(at, icon, picture ? &*picture : nullptr); };
            if (was == Mode::Create) {
                picked = all()[hooks.instances->create(wanted, version)].home;
                dress(*hooks.instances, std::size_t(index()));
            } else if (was == Mode::Edit) {
                hooks.instances->rename(std::size_t(index()), wanted);
                std::set<std::string> rest;  // 지금 있는 패키지의 것만 남긴다. 지웠다가 다시 넣은 것은 새것이라 켜진다
                for (const auto& p : packs) if (off.count(p->addon.id)) rest.insert(p->addon.id);
                hooks.instances->equip(std::size_t(index()), equipped, version, std::move(rest), size);
                dress(*hooks.instances, std::size_t(index())), loaded.erase("equilient:icon/of/" + one().home.u8string());
            }
            else if (was == Mode::Delete) hooks.instances->remove(std::size_t(index()));
            else if (was == Mode::Copy) {
                auto work = std::make_shared<Instances>(*hooks.instances);  // 베끼는 동안 화면은 옛 목록을 그린다
                copying = std::async(std::launch::async, [work, dress, at = std::size_t(index()), wanted] {
                    const std::size_t made = work->copy(at, wanted);
                    return dress(*work, made), made;
                });
            }
        } catch (const std::exception& e) {
            failed = e.what();
        }
        layout(width, height);
    }

    void settings(int low) {
        const int x = width / 2;
        hint = split(say("Launcher settings", "런처 설정"), width - 20), hintX = x, hintY = height / 2 - 58;
        add<CycleButton>({x - 100, height / 2 - 40, 200, 20}, say("Language", "언어"), std::vector<Component>{say("English"), say("한국어")}, hooks.settings->korean, [this](int i) {
            korean = hooks.settings->korean = i != 0, hooks.saveSettings();
            layout(width, height), setFocus(children.front().get());
        });
        std::vector<Component> sizes{say("Automatic", "자동")};
        for (int i = 1; i <= 6; i++) sizes.push_back(Component::literal(std::to_string(i) + "x"));
        add<CycleButton>({x - 100, height / 2 - 16, 200, 20}, say("Size", "크기"), std::move(sizes), std::clamp(hooks.settings->scale, 0, 6), [this](int i) { hooks.settings->scale = i, hooks.saveSettings(); });
        add<CycleButton>({x - 100, height / 2 + 8, 200, 20}, say("Check for updates at start", "시작할 때 업데이트 확인"), std::vector<Component>{say("OFF", "꺼짐"), say("ON", "켜짐")}, hooks.settings->checkUpdates, [this](int i) { hooks.settings->checkUpdates = i != 0, hooks.saveSettings(); });
        setFocus(&add<Button>({x - 100, low, 200, 20}, say("Done", "완료"), [this] { show(Mode::Main); }));
    }

    void dialog(int low) {  // 이름을 적거나 지울지 묻는다
        const int x = width / 2;
        const bool asking = mode == Mode::Delete, edit = mode == Mode::Edit;
        const int middle = edit ? 94 : height / 2;  // 고치는 화면은 위로 붙이고 아래를 애드온 목록에 준다
        hintX = x, hintY = middle - (asking ? 24 : 46);
        if (asking) hint = split(Component::literal(phrase("Delete \"" + one().name + "\"? Its settings, server list, resource packs and screenshots will go to the Recycle Bin.", "\"" + one().name + "\" 인스턴스를 삭제하시겠습니까? 설정, 서버 목록, 리소스 팩, 스크린샷이 휴지통으로 옮겨집니다.")), std::min(width - 40, 300));
        else {
            hint = split(say(mode == Mode::Create ? phrase("Name of the new instance", "새 인스턴스의 이름") : mode == Mode::Copy ? phrase("Name of the copy", "복사본의 이름") : phrase("Name", "이름")), width - 20);
            name = &add<EditBox>({x - 100, middle - 32, 200, 20}, say("Name", "이름"));
            name->setMaxLength(60), name->setValue(typed), name->moveCursorTo(0), name->moveCursorTo(name->length(), true);
            std::vector<std::pair<std::string, std::string>> choices{{"", kPlain}};  // Instance::icon 과 그림
            for (const char* i : kIcons) choices.emplace_back(i, std::string("equilient:icon/") + i);
            if (picture) choices.emplace_back("file", "equilient:icon/new");
            else if ((mode == Mode::Edit || mode == Mode::Copy) && one().icon == "file") choices.emplace_back("file", textureOf(one()));
            int at = x - int(choices.size()) * 13 + 1;
            for (const auto& [value, texture] : choices) {
                auto& b = add<IconButton>({at, middle - 6, 24, 24}, say("Icon", "아이콘"), [this, value = value] {
                    icon = value;
                    for (const auto& w : children) if (auto* tile = dynamic_cast<IconButton*>(w.get())) tile->chosen = tile->value == icon;  // 화면을 다시 짜면 초점을 잃는다
                });
                b.texture = texture, b.value = value, b.chosen = icon == value, at += 26;
            }
            const bool versions = mode != Mode::Copy;  // 복사본은 버전도 같다
            const int parts = 1 + versions + 2 * edit, wide = parts == 1 ? 200 : std::min(98, (width - 8) / parts - 4);
            GuiRect part{x - (parts * (wide + 4) - 4) / 2, middle + 24, wide, 20};
            const auto next = [&] { return GuiRect{std::exchange(part.x, part.x + wide + 4), part.y, wide, 20}; };
            if (versions) {
                std::vector<Component> names;
                for (const char* v : kVersions) names.push_back(Component::literal(v));
                add<CycleButton>(next(), say("Version", "버전"), std::move(names), int(std::find(std::begin(kVersions), std::end(kVersions), version) - std::begin(kVersions)) % int(std::size(kVersions)), [this](int i) {
                    const bool untouched = mode == Mode::Create && name->value() == hooks.instances->fresh(version);  // 이름을 고치지 않았으면 따라 바꾼다
                    version = kVersions[i];
                    if (mode == Mode::Edit) {
                        scan();
                        extras->selected = extras->hoveredRow = -1;
                    }
                    if (untouched) name->setValue(hooks.instances->fresh(version));
                });
            }
            if (edit) {  // 공식 런처가 고르게 해 주는 크기들. 모니터보다 큰 것은 빼고 모니터만 한 것을 더한다
                std::vector<std::pair<int, int>> sizes{{0, 0}};
                for (const auto s : {std::pair{800, 600}, {1024, 768}, {1280, 1024}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}}) if (s.first <= hooks.desktop.first && s.second <= hooks.desktop.second) sizes.push_back(s);
                for (const auto s : {hooks.desktop, size}) if (std::find(sizes.begin(), sizes.end(), s) == sizes.end()) sizes.push_back(s);
                std::vector<Component> names;
                for (const auto& [w, h] : sizes) names.push_back(w ? Component::literal(std::to_string(w) + "x" + std::to_string(h)) : say("Last size", "마지막 크기"));
                add<CycleButton>(next(), say("Window", "해상도"), std::move(names), int(std::find(sizes.begin(), sizes.end(), size) - sizes.begin()), [this, sizes](int i) { size = sizes[std::size_t(i)]; });
            }
            add<Button>(next(), say("Choose file...", "파일 선택..."), [this] { if (const auto file = hooks.chooseFile(false)) pick(*file); });
            if (edit) add<Button>(next(), say("Open folder", "폴더 열기"), [this] { hooks.folder(one().home); });
            if (edit) {  // 애드온: 한 줄에 하나씩, 체크 상자와 이름과 설명 (제작자). 함께 빌드한 것 다음에 addons 폴더에 넣은 것 (.eqa 나 폴더를 창에 끌어다 놓아도 된다)
                const auto& all = addons::all();
                const int rows = int(all.size() + packs.size());
                if (!failed.empty()) status = split(Component::literal(failed), width - 20), statusColor = 0xffff5555, statusY = low - 3 - 9 * int(status.size());
                const int total = std::min(width - 16, 480), top = middle + 66, tall = std::max(26, (status.empty() ? low : statusY) - 8 - top), each = 22;
                int names = 0;
                for (const addons::Addon* a : all) names = std::max(names, widgets::width(host, say(a->name.now())));
                for (const auto& p : packs) names = std::max(names, std::min(120, widgets::width(host, say(p->addon.name.now()))));
                extras = &add<SelectionList>({x - total / 2, top, total, tall}, rows, each, total - (rows * each + 4 > tall ? 28 : 8));
                extras->inWorld = extras->showSelection = false;
                extras->drawRow = [this, names](GuiGraphics& g, int i, GuiRect r, int, int, float) {
                    const addons::Package* p = pack(i);
                    const addons::Addon& a = p ? p->addon : *addons::all()[std::size_t(i)];
                    const bool broken = p && !p->problem.empty(), locked = a.without.count(version) != 0;
                    const bool on = !broken && !locked && (p ? !off.count(a.id) : equipped.count(a.id) != 0);
                    const bool hot = !broken && !locked && (extras->hoveredRow == i || (extras == focused() && extras->selected == i));
                    const int y = r.y + (r.h - 8) / 2, left = r.x + 27 + names + 14;
                    if (!broken) g.sprite(on ? hot ? "widget/checkbox_selected_highlighted" : "widget/checkbox_selected" : hot ? "widget/checkbox_highlighted" : "widget/checkbox", r.x + 3, r.y + (r.h - 17) / 2, 17, 17);
                    if (!p) {
                        g.text(say(a.name.now()), r.x + 27, y, locked ? 0xff808080 : 0xffffffff);
                        return g.text(locked ? Component::literal(phrase("Not available for ", "쓸 수 없는 버전: ") + version) : say(a.about.now()), left, y, locked ? 0xff808080 : 0xffa0a0a0);
                    }
                    const Component about = say(broken ? p->problem.c_str() : a.about.now()), by = say((p->version + (p->version.empty() || p->author.empty() ? "" : "  ") + p->author).c_str());
                    const int room = r.right() - 4 - widgets::width(host, by);  // 판과 만든 사람은 자리가 남을 때만
                    g.enableScissor(r.x, r.y, left - 6, r.bottom()), g.text(say(a.name.now()), r.x + 27, y, broken ? 0xffa0a0a0 : 0xffffffff), g.disableScissor();
                    g.enableScissor(left, r.y, r.right(), r.bottom()), g.text(about, left, y, broken ? 0xffff5555 : 0xffa0a0a0), g.disableScissor();
                    if (!broken && left + widgets::width(host, about) + 10 <= room) g.text(by, room, y, 0xff707070);
                };
                extras->onClick = [this](int i, const MousePress&) { return toggle(i), true; };
                add<Button>({x + total / 2 - 100, top - 21, 100, 20}, say("Add add-on...", "애드온 추가..."), [this] { if (const auto file = hooks.chooseFile(true)) filesDropped({file->u8string()}); });  // 끌어다 놓는 것을 모르는 사람에게 (제작자)
            }
        }
        add<Button>({x - 154, low, 150, 20}, say(asking ? phrase("Delete", "삭제") : mode == Mode::Create ? phrase("Create", "만들기") : mode == Mode::Copy ? phrase("Copy", "복사") : phrase("Save", "저장")), [this] { finish(); });
        Button& cancel = add<Button>({x + 4, low, 150, 20}, say("Cancel", "취소"), [this] { show(Mode::Main); });
        setFocus(asking ? static_cast<Widget*>(&cancel) : name);
    }

public:
    LauncherScreen(ScreenHost& h, LauncherHooks init) : WidgetScreen(h), hooks(std::move(init)) {  // 마지막에 켰던 것을 골라 둔다
        for (const char* i : kIcons) {
            const std::string packed = std::string("data/icon_") + i + ".png";
            if (const auto image = Image::load(std::filesystem::exists(packed) ? packed : std::string("src/icons/") + i + ".png")) hooks.texture(std::string("equilient:icon/") + i, *image);
        }
        hooks.instances->load();
        picked = std::max_element(all().begin(), all().end(), [](const Instance& a, const Instance& b) { return a.played < b.played; })->home;
    }

    void filesDropped(const std::vector<std::string>& files) override {  // 고치는 화면에서는 .eqa 와 애드온 폴더를 이 인스턴스의 addons 폴더로 베낀다. 그림은 아이콘이 된다
        bool added = false;
        for (const std::string& file : files) try {
            if (mode == Mode::Edit && addons::adopt(std::filesystem::u8path(file), one().home / "addons")) added = true, failed.clear();
            else if (name && &file == &files.front()) return pick(std::filesystem::u8path(file));
        } catch (const std::exception& e) {
            failed = e.what(), added = true;
        }
        if (added) scan(), layout(width, height);
    }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        const double scrolled = list ? list->scroll : 0, scrolledPeople = people ? people->scroll : 0;
        if (name) typed = name->value();
        clearWidgets(), list = people = extras = nullptr, remove = forget = renew = nullptr, name = nullptr, hint.clear(), status.clear(), escapeCloses = false;
        // 모장의 사용 지침이 바라는 문구라 옮기지 않는다 (minecraft.net/usage-guidelines)
        notice = split(say("NOT AN OFFICIAL MINECRAFT PRODUCT. NOT APPROVED BY OR ASSOCIATED WITH MOJANG OR MICROSOFT."), w - 20);
        const int low = h - 32 - 9 * int(notice.size()), high = low - 24;
        if (copying.valid()) return hint = split(say("Copying the instance...", "인스턴스를 복사하는 중..."), w - 20), hintX = w / 2, hintY = h / 2, void();
        if (mode == Mode::Settings) return settings(low);
        if (mode != Mode::Main) return dialog(low);

        const auto& known = hooks.accounts->list;
        const login::Player* who = hooks.accounts->active();
        const bool wide = w >= 560;  // 넓으면 단추를 한 줄로, 목록도 한 줄에 하나씩
        const int total = std::min(w - 16, 720), x = (w - total) / 2, side = std::clamp(total / 3, 108, 170), main = total - side - 8, right = x + main + 8, top = 54, first = wide ? low : high, each = wide ? 20 : 26;
        const auto tell = [&](std::vector<StyledText> text, std::uint32_t color) { status = std::move(text), statusColor = color, statusY = first - 3 - 9 * int(status.size()); };
        if (signing) tell(split(browsing ? say("Sign in with your Microsoft account in the browser that just opened.", "방금 열린 브라우저에서 Microsoft 계정으로 로그인하세요.") : say("Checking your account...", "계정을 확인하는 중..."), total), 0xffffffff);
        else if (hooks.failed) tell(split(reason(*hooks.failed), total), 0xffff5555);
        else if (!failed.empty()) tell(split(Component::literal(failed), total), 0xffff5555);
        else if (!done.empty()) tell(split(Component::literal(done), total), 0xff55ff55);
        const int tall = (status.empty() ? first - 6 : statusY - 6) - top;
        const auto rowWidth = [&](int box, int rows, int row) { return box - (rows * row + 4 > tall ? 28 : 8); };  // 넘치면 막대가 설 자리를 비운다

        refresh();
        list = &add<SelectionList>({x, top, main, tall}, int(all().size()), each, rowWidth(main, int(all().size()), each));
        list->inWorld = false;
        list->drawRow = [this, wide](GuiGraphics& g, int i, GuiRect r, int, int, float) {
            const Instance& it = all()[std::size_t(i)];
            const int up = wide ? 1 : 4;
            g.blit(textureOf(it), r.x + 5, r.y + up, r.x + 21, r.y + up + 16, 0, 1, 0, 1);
            g.text(Component::literal(it.name), r.x + 27, r.y + (wide ? 5 : 3), 0xffffffff);
            std::string when = phrase("never played", "플레이한 적 없음");
            if (const std::time_t t = std::time_t(it.played); t) {
                std::tm local{};
                char at[24];
                localtime_s(&local, &t);
                std::strftime(at, sizeof at, "%Y-%m-%d %H:%M", &local), when = phrase("last played ", "마지막 플레이 ") + std::string(at);
            }
            const bool on = std::size_t(i) < running.size() && running[std::size_t(i)];
            const Component note = Component::literal(it.version + ", " + (on ? phrase("running", "실행 중") : when.c_str()));
            g.text(note, wide ? r.right() - 6 - widgets::width(host, note) : r.x + 27, r.y + (wide ? 5 : 13), on ? 0xff55ff55 : 0xff808080);
        };
        list->onClick = [this](int i, const MousePress& e) {
            picked = all()[std::size_t(i)].home;
            if (e.twice) play();
            return true;
        };
        people = &add<SelectionList>({right, top, side, tall}, int(known.size()), 24, rowWidth(side, int(known.size()), 24));
        people->inWorld = false;
        heads.clear();
        for (const login::Player& p : known) heads.push_back(Component::head(p.id));
        people->drawRow = [this](GuiGraphics& g, int i, GuiRect r, int, int, float) {
            const login::Player& p = hooks.accounts->list[std::size_t(i)];
            const bool stale = p.refresh.empty();
            g.push(), g.translate(float(r.x + 4), float(r.y + 6)), g.scale(2, 2);  // 머리는 글자처럼 줄보다 한 칸 위에 그려진다
            g.text(heads[std::size_t(i)], 0, 0, 0xffffffff, false);
            g.pop();
            g.text(Component::literal(p.name), r.x + 25, r.y + (stale ? 3 : 8), 0xffffffff);
            if (stale) g.text(say("Sign in again", "다시 로그인 필요"), r.x + 25, r.y + 13, 0xffffff55);
        };
        people->active = !signing;
        if (known.empty()) hint = split(hooks.client.empty() ? say("This build has no sign-in app ID yet.", "이 빌드에는 로그인용 앱 ID가 없습니다.") : say("Add a Microsoft account that owns Minecraft: Java Edition.", "Minecraft: Java Edition을 구매한 Microsoft 계정을 추가하세요."), side - 12), hintX = right + side / 2, hintY = top + (tall - 9 * int(hint.size())) / 2;

        // 왼쪽: 고른 인스턴스로 할 일
        const int small = wide ? 58 : (main - 12) / 4, from = wide ? x + main - 4 * small - 12 : x;
        Button& start = add<Button>({x, first, wide ? from - x - 4 : main, 20}, say("Play", "플레이"), [this] { play(); });
        start.active = !signing && !starting && !known.empty();
        const auto button = [&](int column, const char* text, Mode to) -> Button& { return add<Button>({from + column * (small + 4), low, small, 20}, say(text), [this, to] { show(to); }); };
        button(0, phrase("New", "새로 만들기"), Mode::Create), button(1, phrase("Edit", "편집"), Mode::Edit), button(2, phrase("Copy", "복사"), Mode::Copy);
        remove = &button(3, phrase("Delete", "삭제"), Mode::Delete);
        // 오른쪽: 계정. 한 번 넣으면 모든 인스턴스가 함께 쓴다
        const int half = wide ? 58 : (side - 4) / 2;
        const GuiRect place{right, first, wide ? side - half - 4 : side, 20};
        Button& enter = signing ? add<Button>(place, say("Cancel", "취소"), [this] { signing.reset(), layout(width, height); }) : add<Button>(place, say("Add account", "계정 추가"), [this] { signIn(); });
        enter.active = !hooks.client.empty();
        forget = &add<Button>({wide ? right + side - half : right, low, half, 20}, say("Remove", "제거"), [this] {
            done.clear(), hooks.failed.reset();
            hooks.accounts->remove(std::size_t(people->selected));
            layout(width, height);
        });
        add<Button>(wide ? GuiRect{w - 62, 4, 58, 20} : GuiRect{right + half + 4, low, side - half - 4, 20}, say("Quit", "종료"), hooks.quit);

        renew = &add<Button>({4, 4, 108, 20}, renewal(), [this] {
            const bool take = offer == update::Updater::Available || offer == update::Updater::Failed;
            take ? hooks.updater->install() : hooks.updater->check();
        });
        renewButton();
        gear = {wide ? w - 86 : w - 24, 4, 20, 20};
        add<Button>(gear, Component{}, [this] { show(Mode::Settings); }).tooltip = say("Settings", "설정");

        list->onSelect = [this](int i) {
            if (i < 0) return;
            picked = all()[std::size_t(i)].home;
            remove->active = all().size() > 1 && !running[std::size_t(i)];
        };
        list->setScroll(scrolled), list->select(index()), list->onSelect(list->selected);
        people->setScroll(scrolledPeople), people->select(who ? int(who - known.data()) : -1);
        forget->active = who && !signing;
        people->onSelect = [this](int i) {
            const std::size_t before = hooks.accounts->list.size();
            if (i >= 0) hooks.accounts->choose(std::size_t(i));
            forget->active = i >= 0;
            if (hooks.accounts->list.size() != before) layout(width, height);  // 다른 창에서 넣거나 뺀 것이 있었다
        };
        if (starting) setFocus(list);
        else setFocus(start.active ? &start : &enter);  // Enter 로 바로 시작한다
        escapeCloses = signing != nullptr;
    }

    void draw(GuiGraphics& g, int mx, int my, float partial) override {
        g.nextStratum();
        hooks.background(g);
        if (host.options.menuBackgroundBlurriness >= 1) g.blurBeforeThisStratum();
        g.blit("minecraft:textures/gui/menu_background.png", 0, 0, width, height, 0, float(width) / 32, 0, float(height) / 32);
        g.nextStratum();
        g.push(), g.translate(float(width) / 2, 8), g.scale(2, 2);  // 우리 화면이므로 모장의 로고를 쓰지 않는다
        g.centeredText(Component::literal(APP_NAME), 0, 0, 0xffffffff);
        g.pop();
        if (list) g.text(say("Instances", "인스턴스"), list->box.x + 2, list->box.y - 12, 0xffffffff), g.text(say("Accounts", "계정"), people->box.x + 2, people->box.y - 12, 0xffffffff);
        drawWidgets(g, mx, my, partial);
        const auto lines = [&](const std::vector<StyledText>& texts, int x, int y, std::uint32_t color) { for (std::size_t i = 0; i < texts.size(); i++) g.centeredText(texts[i], x, y + 9 * int(i), color); };
        if (list) {
            static const char* cog[]{"....###....", ".##.###.##.", ".#########.", "..#######..", "####...####", "####...####", "####...####", "..#######..", ".#########.", ".##.###.##.", "....###...."};  // 바닐라에는 톱니바퀴 그림이 없다
            for (int y = 0; y < 11; y++) for (int x = 0; x < 11; x++) if (cog[y][x] == '#') g.fill(gear.x + 5 + x, gear.y + 5 + y, gear.x + 6 + x, gear.y + 6 + y, 0xffe0e0e0);
            using U = update::Updater;
            if (offer == U::Available) {  // 단추의 모서리에 빨간 딱지. 눈에 띄게 살짝 커졌다 작아진다
                const float beat = 1 + .1f * std::sin(float(host.millis() % 1000) / 1000 * 6.2831853f);
                g.push(), g.translate(float(renew->box.right() - 2), float(renew->box.y + 3)), g.scale(beat, beat);
                g.fill(-6, -6, 6, 6, 0xff000000), g.fill(-5, -5, 5, 5, 0xffe02020);
                g.text(say("!"), -1, -4, 0xffffffff, false);
                g.pop();
            } else if (offer == U::Current) g.text(say("Up to date", "최신 버전입니다"), 6, 27, 0xff808080);
            else if (offer == U::Offline) g.text(say("Could not check", "확인하지 못했습니다"), 6, 27, 0xff808080);
            else if (offer == U::Failed) g.text(say("The update failed", "업데이트하지 못했습니다"), 6, 27, 0xffff5555);
        }
        lines(hint, hintX, hintY, 0xffe0e0e0);
        if (extras) g.text(say(one().running() ? phrase("Add-ons (changes apply the next time you play)", "애드온 (다음에 플레이할 때 적용됩니다)") : phrase("Add-ons", "애드온")), extras->box.x + 2, extras->box.y - 12, 0xffffffff);
        lines(status, width / 2, statusY, statusColor);
        lines(notice, width / 2, height - 4 - 9 * int(notice.size()), 0xff808080);
    }

    void tick() override {
        if (const auto now = hooks.updater->state(); now != offer || percent != hooks.updater->percent()) {
            offer = now, percent = hooks.updater->percent();
            if (renew) renewButton();
            if (offer == update::Updater::Done) return hooks.restart();
        }
        if (signing) {
            if (signing->done()) {
                const auto end = std::move(signing);
                if (end->player()) hooks.accounts->remember(*end->player()), done = end->player()->name + phrase(" was added.", " 계정을 추가했습니다."), hooks.raise();
                else if (end->why() != login::Why::Cancelled) hooks.failed = end->why();
                layout(width, height);
            } else if (browsing != signing->browsing()) {
                browsing = signing->browsing();
                layout(width, height);
            }
            return;
        }
        if (copying.valid()) {
            if (copying.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            try {
                const std::size_t made = copying.get();
                hooks.instances->load(), picked = all()[made].home;
            } catch (const std::exception& e) {
                hooks.instances->load(), failed = e.what();
            }
            return layout(width, height);
        }
        if (starting && !--starting) return done.clear(), layout(width, height);
        if (!list || ++ticks % 20) return;  // 다른 창에서 켜거나 껐나
        if (ticks % (20 * 60 * 180) == 0 && hooks.settings->checkUpdates) hooks.updater->check();  // 런처를 며칠씩 켜 두기도 한다. 세 시간마다 다시 묻는다
        const auto before = running;
        refresh();
        if (running != before) list->onSelect(list->selected);
    }
    void close() override {
        if (signing) signing.reset(), layout(width, height);
    }
    bool key(const KeyPress& e) override {
        const bool enter = e.key == 40 || e.key == 88;
        if (extras && extras == focused() && extras->selected >= 0 && (enter || e.key == 44)) return toggle(extras->selected), true;
        if (enter && list && (list == focused() || people == focused())) return play(), true;
        if (enter && name && (name == focused() || dynamic_cast<IconButton*>(focused()))) return finish(), true;  // 아이콘은 스페이스로 고르고 엔터로 저장한다
        if (mode != Mode::Main && e.key == 41) return show(Mode::Main), true;
        return WidgetScreen::key(e);
    }
};

}  // namespace

void LauncherSettings::load(const std::filesystem::path& file) {
    try {
        std::ifstream in(file, std::ios::binary);
        const Json j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
        scale = std::clamp(j.integer("scale", 0), 0, 6), checkUpdates = j.boolean("checkUpdates", true), korean = j.string("language", "") == "ko_kr";
    } catch (const std::exception&) {}  // 아직 없거나 망가졌으면 기본값
}
void LauncherSettings::save(const std::filesystem::path& file) const {
    std::ofstream(file, std::ios::binary) << "{\"scale\": " << scale << ", \"checkUpdates\": " << (checkUpdates ? "true" : "false") << ", \"language\": \"" << (korean ? "ko_kr" : "en_us") << "\"}\n";
}

std::unique_ptr<Screen> launcherScreen(ScreenHost& h, LauncherHooks hooks) { return std::make_unique<LauncherScreen>(h, std::move(hooks)); }

}  // namespace mc
