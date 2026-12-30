#include "option_screens.h"
#include "http.h"
#include "widgets.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {

// 디스크와 사용자의 resourcepacks에 손대지 않도록 저장 방식 zip을 메모리에서 만든다.
std::shared_ptr<mc::Pack> menuPack(const std::vector<std::pair<std::string, std::string>>& files) {
    mc::Bytes zip;
    auto le = [&](std::uint32_t value, int count = 2) {
        for (int i = 0; i < count; ++i) zip.push_back(std::uint8_t(value >> (8 * i)));
    };
    std::vector<std::uint32_t> offsets;
    auto header = [&](const std::string& name, const std::string& bytes) {
        std::uint32_t crc = 0xffffffff;
        for (unsigned char ch : bytes) {
            crc ^= ch;
            for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
        }
        le(20); le(0); le(0); le(0); le(0);
        le(~crc, 4); le(std::uint32_t(bytes.size()), 4); le(std::uint32_t(bytes.size()), 4);
        le(std::uint32_t(name.size())); le(0);
    };
    for (const auto& p : files) {
        offsets.push_back(std::uint32_t(zip.size()));
        le(0x04034b50, 4);
        header(p.first, p.second);
        zip.insert(zip.end(), p.first.begin(), p.first.end());
        zip.insert(zip.end(), p.second.begin(), p.second.end());
    }
    auto start = std::uint32_t(zip.size());
    size_t n = 0;
    for (const auto& p : files) {
        le(0x02014b50, 4); le(20);
        header(p.first, p.second);
        le(0); le(0); le(0); le(0, 4); le(offsets[n++], 4);
        zip.insert(zip.end(), p.first.begin(), p.first.end());
    }
    auto length = std::uint32_t(zip.size()) - start;
    le(0x06054b50, 4); le(0); le(0); le(std::uint32_t(n)); le(std::uint32_t(n)); le(length, 4); le(start, 4); le(0);
    return mc::Pack::fromZip(std::move(zip));
}

}  // namespace

void verifyLobbyPackHooks(mc::OptionHooks& hooks) {
    static const auto vanilla = [] {
        std::ifstream input(MC >= 260400 ? "../../dev/ref/mc/pack.png" : "dev/ref/mc/pack.png", std::ios::binary);  // 어느 그림이든 된다. 버전 폴더에는 없다
        if (!input) throw std::runtime_error("dev/ref/mc/pack.png");
        return menuPack({{"pack.png", std::string(std::istreambuf_iterator<char>(input), {})}});
    }();
    hooks.basePack = vanilla;
    hooks.packIcon = [](const std::string& id, const mc::Image& image) {
        if (id != "vanilla" || image.width <= 0 || image.height <= 0) throw std::runtime_error("vanilla pack.png");
        mc::Bytes units;
        for (char16_t c : mc::utf16(id)) {
            units.push_back(std::uint8_t(c));
            units.push_back(std::uint8_t(c >> 8));
        }
        return "minecraft:pack/" + id + "/" + mc::sha1Hex(units) + "/icon";
    };
}

void verifyLobbyMenus(mc::ScreenHost& base) {
    using namespace mc;
    Options opts;
    ScreenHost owner{base.game, base.play, opts};
    owner.font = base.font;
    owner.language = base.language;
    std::int64_t time = 1000;
    owner.millis = [&] { return time; };
    int checks = 0, reloads = 0, opened = 0, icons = 0, returned = 0, saved = 0;
    auto check = [&](bool valid, const char* what) {
        if (!valid) throw std::runtime_error(std::string("설정 화면 ") + what);
        ++checks;
    };
    auto icon = base.resources->read("minecraft:textures/gui/sprites/icon/language.png");
    check(icon.has_value(), "아이콘 원본");
    auto pack = menuPack({
        {"assets/pack.mcmeta", R"({"language":{"en_us":{"name":"English","region":"US"},"ko_kr":{"name":"한국어","region":"Korea"}}})"},
        {"assets/minecraft/resourcepacks/high_contrast/pack.mcmeta", MC >= 260400 ? R"({"pack":{"description":"Contrast","min_format":[104,0],"max_format":104}})"
                                                                                  : R"({"pack":{"description":"Contrast","min_format":[97,1],"max_format":97}})"},  // 지금 버전의 것이라야 경고가 없다
        {"assets/minecraft/resourcepacks/high_contrast/pack.png", *icon},
        {"assets/minecraft/resourcepacks/programmer_art/pack.mcmeta", R"({"pack":{"description":"Old","pack_format":4}})"}
    });
    Resources resources({pack});
    owner.resources = &resources;
    OptionHooks hooks;
    hooks.directory = "build/lobby/menu-empty";
    hooks.basePack = pack;
    hooks.openFolder = [&] { ++opened; };
    hooks.packIcon = [&](const std::string& id, const Image& png) {
        if (id == "high_contrast" && png.width > 0 && png.height > 0) ++icons;
        return std::string("minecraft:test");
    };
    hooks.reload = [&] { ++reloads; };
    hooks.back = [&] { ++returned; };
    hooks.save = [&] { ++saved; };
    std::unique_ptr<Screen> screen, next;
    owner.open = [&](std::unique_ptr<Screen> s) { next = std::move(s); };
    auto page = [&](OptionPage p) { screen = optionScreen(owner, p, hooks); screen->layout(640, 400); };
    auto click = [&](int x, int y, int button = 1, bool twice = false) {
        MousePress e{double(x), double(y), button, {}, twice};
        screen->pressed(e);
        screen->released(e);
    };
    auto escape = [&] { screen->key({41, 27}); };
    page(OptionPage::Packs);
    check(icons == 1, "pack.png");
    click(240, 384);
    check(opened == 1, "폴더 콜백");
    click(120, 70);
    check(opts.highContrast && reloads == 0, "선택 중");
    click(120, 70);
    escape();
    check(returned == 0 && reloads == 0, "호환 경고 취소");
    click(120, 70);
    click(240, 224);
    click(363, 88);
    escape();
    check(opts.resourcePacks == std::vector<std::string>{"vanilla", "programmer_art", "high_contrast"}, "저장 순서");
    check(opts.incompatibleResourcePacks == std::vector<std::string>{"programmer_art"}, "호환 경고 동의");
    check(returned == 1 && saved == 1 && reloads == 1, "적용 횟수");
    {   // 끌어다 놓은 팩을 베끼지 못하면 알린다. 읽기 전용이라 덮을 수 없는 zip
        namespace fs = std::filesystem;
        const fs::path at = "build/lobby/menu-drop";
        fs::remove_all(at);
        fs::create_directories(at / "to");
        for (const char* name : {"to/taken.zip", "taken.zip", "new.zip"}) std::ofstream(at / name) << "x";
        fs::permissions(at / "to/taken.zip", fs::perms::owner_read);
        const auto directory = std::exchange(hooks.directory, at / "to");
        int told = 0;
        hooks.copyFailed = [&](std::string) { ++told; };
        page(OptionPage::Packs);
        for (const char* name : {"new.zip", "taken.zip"}) {
            screen->filesDropped({(at / name).u8string()});
            click(240, 224);
        }
        check(told == 1 && fs::is_regular_file(at / "to/new.zip"), "끌어다 놓은 팩을 베끼지 못했다고 알리기");
        fs::permissions(at / "to/taken.zip", fs::perms::all);
        hooks.directory = directory, hooks.copyFailed = {};
    }
    page(OptionPage::Packs);
    click(345, 70);
    escape();
    check(opts.resourcePacks == std::vector<std::string>{"vanilla", "programmer_art"} && !opts.highContrast, "선택 해제");
    {   // 서버가 준 팩은 맨 위에 붙어 있고, 옮기거나 뺄 수 없고, 저장되지 않는다
        const auto kept = opts.resourcePacks;
        const auto other = base.resources->read("minecraft:textures/misc/unknown_pack.png");
        const auto packIcon = std::exchange(hooks.packIcon, [](const std::string& id, const Image& png) { return id.compare(0, 7, "server/") ? "minecraft:test" : "minecraft:server/" + std::to_string(png.width); });
        Atlas atlas(*base.resources, "minecraft:gui");
        FontManager fonts(*base.resources, "dev/natives/freetype.dll");
        Font font(fonts);
        GuiRenderer renderer;
        const auto rows = [&] {  // 보이는 서버 팩의 그림을 위에서부터. 이름은 그림의 폭이다
            GuiGraphics g(640, 400, 1, atlas, fonts, font, *base.language);
            screen->draw(g, 0, 0, 0);
            std::map<float, std::string> at;
            for (const auto& d : renderer.prepare(g).draws) if (float y = 0; d.texture.compare(0, 17, "minecraft:server/") == 0) std::memcpy(&y, d.vertices.data() + 4, 4), at[y] = d.texture.substr(17);
            std::string all;
            for (const auto& [y, name] : at) all += name + " ";
            return all;
        };
        const auto meta = MC >= 260400 ? R"({"pack":{"description":"From the server","min_format":[104,0],"max_format":104}})" : R"({"pack":{"description":"From the server","min_format":[97,1],"max_format":97}})";
        std::vector sent{menuPack({{"pack.mcmeta", meta}, {"pack.png", *other}}), menuPack({{"pack.mcmeta", meta}, {"pack.png", *icon}})};
        hooks.serverPacks = [&] { return sent; };
        const auto width = [](const std::string& png) { return std::to_string(Image::decode(png.data(), png.size())->width) + " "; };
        const std::string order = width(*icon) + width(*other);
        page(OptionPage::Packs);
        check(order != width(*other) + width(*icon) && rows() == order, "나중에 받은 서버 팩이 위");
        for (const int y : {70, 106}) click(345, y), click(363, y), click(363, y + 18);  // 서버 팩 둘: 빼기, 올리기, 내리기
        click(363, 142);                                                                  // 그 바로 아래의 내 팩은 더 올라가지 않는다
        click(120, 70);                                                                   // 새로 고른 팩은 서버 팩의 아래로
        check(rows() == order, "눌러도 그대로인 서버 팩의 차례");
        escape();
        check(opts.resourcePacks == std::vector<std::string>{"vanilla", "programmer_art", "high_contrast"} && reloads == 3, "서버 팩 아래로 고르고 저장에서 빼기");
        page(OptionPage::Packs);
        click(345, 142);
        escape();
        check(opts.resourcePacks == kept && reloads == 4, "서버 팩 바로 아래의 것을 빼기");
        sent.pop_back();  // 설정을 열어 둔 사이에 서버가 하나를 뺐다
        page(OptionPage::Packs);
        check(rows() == width(*other), "지금 있는 서버 팩만");
        hooks.serverPacks = {}, hooks.packIcon = packIcon, reloads = 2;
    }
    page(OptionPage::Language);
    screen->typed('k');
    click(320, 45, 1, true);
    check(opts.lang == "ko_kr" && reloads == 3, "언어 검색·두 번 클릭");
    page(OptionPage::Language);
    click(320, 45);
    escape();
    check(opts.lang == "ko_kr" && reloads == 3, "언어 선택 취소");
    page(OptionPage::KeyBinds);
    auto changed = [&] {
        int result = -1;
        for (int i = 0; i < opts.keys.size(); ++i) if (opts.keys[i].key != opts.keys[i].defaultKey) {
            if (result >= 0) throw std::runtime_error("설정 화면 키 변경 범위");
            result = i;
        }
        return result;
    };
    click(380, 65);
    click(20, 80, 3);
    int key = changed();
    check(key >= 0 && opts.keys[key].key == -3, "마우스 키");
    click(380, 65);
    escape();
    check(opts.keys[key].key == 0, "키 지우기");
    click(380, 65);
    screen->key({21, 'r'});
    check(opts.keys[key].key == 21, "키 지정");
    click(450, 65);
    check(changed() == -1, "키 초기화");
    click(380, 65);
    screen->key({20, 'q'});
    click(240, 384);
    check(changed() == -1, "키 전체 초기화");
    page(OptionPage::Controls);
    click(240, 45);
    check(next != nullptr, "마우스 설정으로 전환");
    screen = std::move(next);
    screen->layout(640, 400);
    click(169, 45);
    check(opts.mouseSensitivity == 0, "감도 최솟값");
    page(OptionPage::Video);
    check(opts.renderDistance == 12, "시야 거리 초깃값");
    click(331, MC >= 260400 ? 274 : 249);  // 26.4 는 위에 한 줄(Prefer DXGI Present)이 더 있다
    check(opts.renderDistance == 12, "시야 거리 갱신 지연");
    escape();
    check(opts.renderDistance == 2 && opts.get("graphicsPreset") == "\"custom\"", "닫기 전 슬라이더 적용");
    opts.fullscreen = false;
    page(OptionPage::Video);
    opts.fullscreen = true;  // F11
    if constexpr (MC >= 260400) screen->tick();
    else screen->key({43, 9});  // Tab: 그릴 때처럼 줄을 다시 맞춘다
    click(170, 138);
    check(!opts.fullscreen, "F11 뒤의 전체 화면 줄");
    int clicks = 0;
    owner.sound = [&](const std::string& id, float volume, float pitch) {
        if (id == "minecraft:ui.button.click" && volume == .25f && pitch == 1.f) ++clicks;
    };
    page(OptionPage::Sound);
    click(320, 197);
    check(clicks == 1 && opts.get("soundDevice") == "\"\"", "기본 장치 유지");
    hooks.audioDevices.emplace_back("OpenAL Soft on Headphones");
    page(OptionPage::Sound);
    click(320, 197);
    check(clicks == 3 && opts.get("soundDevice") == "\"OpenAL Soft on Headphones\"", "장치 전환 후 확인음");
    KeyBinds& keys = opts.keys;
    const int sprint = keys.find("key.sprint"), forward = keys.find("key.forward");
    keys.setToggle(sprint, true);
    keys.set(keys[sprint].key, true), keys.set(keys[sprint].key, false), keys.set(keys[forward].key, true);
    keys.releaseHeld();
    check(keys.isDown(sprint) && !keys.isDown(forward), "창을 떠나면 누르던 키만 떼고 토글로 켠 달리기는 남는다");
    keys.releaseAll();
    check(!keys.isDown(sprint), "화면이 뜨면 달리기도 멈춘다");
    keys.restoreToggleStatesOnScreenClosed();
    check(keys.isDown(sprint), "화면을 닫으면 토글로 켠 달리기가 돌아온다");
    struct Rebuilt : WidgetScreen {  // 누르면 위젯을 새로 만드는 화면. 새 위젯이 누른 것의 주소에 놓여도 초점은 만들 때 정한 것이어야 한다
        Widget* wanted = nullptr;
        explicit Rebuilt(ScreenHost& h) : WidgetScreen(h) { build(); }
        void build() {
            clearWidgets();
            for (int i = 0; i < 12; i++) add<Button>({0, 20 * i, 100, 20}, Component::literal("x"), [this] { build(); });
            setFocus(wanted = children.back().get());
        }
    } rebuilt(owner);
    bool kept = true;
    for (int i = 0; i < 220; i++) rebuilt.pressed({5, 5. + 20 * (i % 11), 1}), kept = kept && rebuilt.focused() == rebuilt.wanted;
    check(kept, "누르는 사이에 새로 만든 화면의 초점");
    std::cout << "options UI " << checks << "/" << checks << "\n";
}
