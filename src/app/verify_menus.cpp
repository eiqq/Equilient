// dev/tools/oracle.sh Menus dev/packs.txt build/menus/oracle.tsv
// OUT=build/menus ./build.sh verify_menus && ./build/menus/verify_menus.exe
#include "../menu_screens.h"
#include "../dialog_screen.h"
#include "../edit_screens.h"
#include "../widgets.h"
#include "../item_codec.h"
#include "../chat_link.h"
#include "../hud.h"
#include "../gen/packet_ids.h"
#include "../sound.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {
using namespace mc;
using namespace mc::menus;
using Row = std::vector<std::string>;

Row split(const std::string& s, char sep = '\t') {
    Row result;
    std::istringstream input(s);
    for (std::string word; std::getline(input, word, sep);) result.emplace_back(std::move(word));
    return result;
}
std::string hex(const Bytes& bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2);
    for (auto b : bytes) result += digits[b >> 4], result += digits[b & 15];
    return result;
}
Bytes decode(const std::string& str) {
    if (str == "-") return {};
    Bytes result;
    for (std::size_t i = 0; i < str.size(); i += 2) result.push_back(std::uint8_t(std::stoi(str.substr(i, 2), nullptr, 16)));
    if (hex(result) != str) throw std::runtime_error("invalid packet");
    return result;
}
std::string bits(float f) {
    int n;
    std::memcpy(&n, &f, sizeof n);
    return std::to_string(n);
}
struct Fixture {
    Game game;
    Interaction play;
    Options options;
    ScreenHost host{game, play, options};
    Commands commands;
    ChatSession chat{host};
    Hud hud;
    DialogOptions dialogs;
    Row events;
    ScreenPtr screen, next;
    MenuSession session;
    Uuid peer{};
    const std::string url = "https://example.invalid/path";
    explicit Fixture(std::shared_ptr<Pack> base) : game("data", std::move(base)), play(game) {
        host.millis = [] { return 3750; };
        host.sound = [this](auto& id, float v, float p) { events.push_back("S" + id + "," + bits(v) + "," + bits(p)); };
        host.send = [this](int id, const Writer& b) {
            events.push_back("P" + hex(Writer().varint(id).raw(b.data.data(), b.data.size()).data));
        };
        host.copy = [this](auto& s) { events.push_back("copy=" + s); };
        host.clipboard = [] { return std::string{}; };
        host.disconnect = [this] { events.push_back("disconnect"); };
        host.open = [this](ScreenPtr child) {
            // Gui.setScreen은 removed 전에 현재 위젯의 포커스를 푼다.
            if (auto* widgets = dynamic_cast<WidgetScreen*>(screen.get())) widgets->setFocus(nullptr);
            events.push_back(!child ? "close" : waitingForDialog(*child) ? "wait" : "open");
            next = std::move(child);
        };
        commands.permissions = false;
        Writer tree;
        tree.varint(3).u8(0).varint(1).varint(1).u8(1).varint(1).varint(2).utf("probe").u8(6).varint(0).utf("args")
#if MC >= 260400  // 글의 갈래가 값이 아니라 이름이 됐다 (SerializableArgumentTypes)
            .varint(game.registries.id("minecraft:command_argument_type", "greedy_string")).varint(0);
#else
            .varint(game.registries.id("minecraft:command_argument_type", "brigadier:string")).varint(2).varint(0);
#endif
        commands.handle(packets::play_in::COMMANDS, Reader(tree.data), game);
        dialogs.commands = &commands;
        game.playerId = 421;
    }
    void setup(const Row& row) {
        dialogPacket(host, {}, State::Configuration, {packets::configuration_in::SERVER_LINKS, decode(row.at(1))}, dialogs);
        dialogPacket(host, {}, State::Play, {packets::play_in::UPDATE_TAGS, decode(row.at(2))}, dialogs);
        if (dialogs.links.size() != 3 || dialogs.tags.at("minecraft:pause_screen_additions") != std::vector<int>{0})
            throw std::runtime_error("server links or dialog tags");
        for (auto& link : dialogs.links) if (link.url != url) throw std::runtime_error("server link");
    }
    ScreenPtr make(const std::string& name, const Bytes& input) {
        auto title = Component::literal("Test"), body = Component::literal("A message\nTwo lines");
        auto answer = [this](bool ok) { events.push_back(ok ? "yes" : "no"); };
        session = makeSession();
        if (name == "confirm" || name == "tab") return confirm(host, title, body, answer);
        if (name == "link" || name == "trusted") return confirmLink(host, url, name == "trusted", answer);
        if (name == "pack" || name == "required" || name == "accept" || name == "decline" || name == "reject")
            return resourcePacks(host, {readPack(Reader(input))});
        if (name == "death") return death(host, body, 12345);
        if (name == "respawn") return death(host, title, 12345);
        if (name == "hardcore") return death(host, {}, 12345, true);
        if (name == "sleep") return sleeping(host, chat, hud);
        if (name == "pause" || name == "paused" || name == "custom") {
            PauseOptions opts;
            opts.showMenu = name != "paused";
            if (name == "custom") {
                Writer registry;
                registry.utf("minecraft:dialog").varint(1).utf("minecraft:server_links").boolean(true).raw(input.data(), input.size());
                game.registries.readRegistryData(Reader(registry.data));
                opts.dialogs = std::make_shared<DialogOptions>(dialogs);
            }
            return pause(host, opts);
        }
        if (name == "message") return message(host, title);
        if (name == "disconnected") return disconnected(host, title, body, {}, {}, {}, Component::translatable("gui.toTitle"));
        if (name == "terrain") return loading(host, {});
        if (name == "waiting") return waiting(host, title, body);
        if (name == "completed") return waiting(host, title, body, title, [answer] { answer(true); }, true);
        if (name == "tree") handle(session, game, {packets::play_in::UPDATE_ADVANCEMENTS, input});
        if (name == "advancements" || name == "tree") return advancements(host, session);
        if (name == "stats" || name == "loaded" || name == "values") return statistics(host, session);
        if (name == "social" || name == "hide") {
            peer.back() = 1;
            game.players.clear();
            game.players[peer].profile = parseSnbt("{name:\"Peer\"}");
            SocialOptions optionsForScreen;
            optionsForScreen.chat = [this](const Component& line) {
                std::string text;
                for (auto& run : flatten(line, *host.language)) text += widgets::utf8(run.text);
                events.push_back("chat=" + text);
            };
            return social(host, session, {}, std::move(optionsForScreen));
        }
        if (name == "book" || name == "page" || name == "lectern") {
            auto book = newItemStack("minecraft:writable_book");
            Nbt content, pages;
            content.type = Nbt::Compound, pages.type = Nbt::List;
            for (auto& line : {body.text, title.text}) {
                Nbt page;
                page.type = Nbt::String, page.text = line;
                pages.list.emplace_back(std::move(page));
            }
            content.fields.emplace_back("pages", std::move(pages));
            book.components["minecraft:writable_book_content"] = std::move(content);
            if (name == "lectern") {
                host.play.inventory.open(43,"minecraft:lectern");
                host.play.inventory.slot(0) = book;
                return edit::lectern(host);
            }
            return edit::bookView(host, book);
        }
        if (name == "write" || name == "title") {
            play.inventory.hand() = newItemStack("minecraft:writable_book");
            InteractionEvent used{InteractionEvent::ItemUsed};
            if (!edit::handle(host, used)) throw std::runtime_error("book use");
            events.clear();
            return std::move(next);
        }
        BlockPos pos{12,64,-48};
        if (name == "sign" || name == "hanging") {
            edit::Sign sign;
            sign.pos = pos, sign.hanging = name == "hanging", sign.front = !sign.hanging;
            return edit::sign(host, sign);
        }
        if (name == "test") return edit::testBlock(host, pos, {});
        if (name == "instance") return edit::testInstanceBlock(host, pos, {});
        if (name == "structure") return edit::structureBlock(host, pos, parseSnbt("{mode:\"LOAD\"}"));
        if (name == "jigsaw") return edit::jigsawBlock(host, pos, parseSnbt("{joint:\"rollable\"}"));
        if (name == "block") return edit::commandBlock(host, pos, {});
        if (name == "minecart") return edit::commandMinecart(host, 391, {});
        if (input.empty()) throw std::runtime_error("unknown screen " + name);
        if (name == "item") {
            // Hud.Player와 같은 3/8 잔여 시간. 두 틱 중 한 틱과 부분 틱 0.25를 지났다.
            play.inventory.cooldown(newItemStack("minecraft:diamond"), 2);
            play.inventory.tick();
        }
        if (name == "config") {
            dialogs.sendConfiguration = host.send;
            return dialogPacket(host, {}, State::Configuration, {packets::configuration_in::SHOW_DIALOG, input}, dialogs);
        }
        ScreenPtr parent;
        if (name == "clear") parent = confirm(host, title, body, answer);
        return dialogPacket(host, std::move(parent), State::Play, {packets::play_in::SHOW_DIALOG, input}, dialogs);
    }
    void run(GuiGraphics& g, const Row& frame, const Atlas& gui, FontManager& fonts, bool keys) {
        next.reset();
        events.clear();
        host.input = keys ? InputType::Tab : InputType::Mouse;
        auto start = [&] {  // ScreenStack::open
            screen->layout(g.width(), g.height());
            if (host.input != InputType::Mouse) screen->initialFocus();
        };
        screen = make(frame[1], decode(frame.at(6)));
        if (!screen) throw std::runtime_error("no screen " + frame[1]);
        start();
        if (frame[1] == "title") {
            game.players[game.myUuid].profile = parseSnbt("{name:\"Tester\"}");
            game.entities.add(game.playerId, game.registries.id("minecraft:entity_type", "player")).uuid = game.myUuid;
            screen->pressed({double(g.width()/2 - 80), 201, 1});
            screen->closed();
            screen = std::move(next);
            if (!screen) throw std::runtime_error("book title");
            events.clear();
            start();
        }
        if (frame[1] == "loaded" || frame[1] == "values") {
            handle(session, game, {packets::play_in::AWARD_STATS, frame[1] == "loaded" ? Bytes{0} : decode(frame.at(6))});
            screen->tick();
        }
        for (auto& step : split(frame[5], ',')) {
            if (step == "-") continue;
            int n = std::stoi(step.substr(1));
            switch (step[0]) {
                case 't': for (int i = 0; i < n; ++i) screen->tick(); break;
                case 'p': {
                    GuiGraphics pre(std::stoi(frame[2]), std::stoi(frame[3]), g.guiScale(), gui, fonts, g.font, g.language);
                    screen->draw(pre, 0, 0, .25f);
                    break;
                }
                case 'r':
                    host.open(dialogPacket(host, std::move(screen), State::Play, {packets::play_in::CLEAR_DIALOG, {}}, dialogs));
                    break;
                case 'n':
                    if (!next) throw std::runtime_error("expected screen transition");
                    if (screen) screen->closed();
                    screen = std::move(next);
                    start();
                    break;
                case 'm': {
                    host.input = InputType::Mouse;
                    MousePress e{double(n), double(std::stoi(step.substr(step.find(':') + 1))), 1};
                    screen->pressed(e);
                    screen->released(e);
                    break;
                }
                case 'k': {
                    const KeyPress e{n == 9 ? 43 : n == 13 ? 40 : 41, n};
#if MC >= 260400
                    if (const auto type = inputType(e, screen->inputCaptured())) host.input = *type;
#else
                    host.input = n == 9 ? InputType::Tab : InputType::Arrow;
#endif
                    screen->key(e);
                    break;
                }
                case 'c': screen->typed(n); break;
                case 'w': if constexpr (MC >= 260400) host.input = InputType::Mouse; screen->scrolled(g.width()/2, g.height()/2, 0, n); break;
                default: throw std::runtime_error("invalid step " + step);
            }
        }
        if (frame[1] == "hide" && !hidden(session, peer)) throw std::runtime_error("hide failed");
        if (frame[1] == "item" || frame[1] == "tree") {
            // 두 원본 패킷에서 모델이 제거된 아이템만 빈 GUI 슬롯을 쓴다.
            g.resolveItem = [count = frame[1] == "item" ? 3 : 1](const ItemStack& stack, const ItemContext&, ItemRender& model) {
                if (stack.item != "minecraft:diamond" || stack.count != count || stack.component("minecraft:item_model"))
                    throw std::runtime_error("unexpected item");
                model.context = ItemDisplayContext::Gui;
            };
        }
        screen->draw(g, 0, 0, .25f);
        g.extractDeferredElements();
        screen->closed();
        screen.reset();
    }
};

struct Count {
    int passed = 0, total = 0;
    void add(bool same, int n = 1) { total += n; if (same) passed += n; }
    void print(const char* label) const { std::cout << label << " " << passed << "/" << total << "\n"; }
};
std::string rect(GuiRect b) {
    return std::to_string(b.x) + "," + std::to_string(b.y) + "," + std::to_string(b.w) + "," + std::to_string(b.h);
}
GuiRect box(const Row& r) { return {std::stoi(r[4]),std::stoi(r[5]),std::stoi(r[6]),std::stoi(r[7])}; }
struct Assets {
    Resources resources;
    Atlas atlas;
    FontManager fonts;
    Font font;
    Language language;
    GuiRenderer renderer;
    std::map<std::string,int> keys;
    explicit Assets(std::vector<std::shared_ptr<Pack>> stack)
        : resources(std::move(stack)), atlas(resources,"minecraft:gui"), fonts(resources,"dev/natives/freetype.dll"), font(fonts) {
        renderer.textureSortKey = [this](const std::string& id) {
            auto it = keys.find(id.empty() ? "-" : id);
            return it == keys.end() ? 0 : it->second;
        };
    }
};
struct Compare {
    Count frames, elements, draws, bytes, actions, packets, sounds;
    std::map<std::string,Count> cases;
    std::map<std::string,int> warnings;
    std::string label, name;
    int differences = 0;
    void fail(const std::string& reason, bool event = false) {
        ++differences;
        auto& count = warnings[name + (event ? "-action" : "")];
        if (++count <= 3) std::cerr << label << " " << reason << "\n";
    }
    void compare(const GuiGraphics& g, const GuiRenderer::Frame& actual, const Row& got, const Row& events,
                 const std::vector<Row>& ee, const std::vector<Row>& dd) {
        int before = differences;
        for (std::size_t i = 0; i < std::max(got.size(), events.size()); ++i) {
            auto a = i < got.size() ? got[i] : "-";
            auto b = i < events.size() ? events[i] : "-";
            if (a != b) fail("action " + b + " vs " + a, true);
            actions.add(a == b);
            if (b[0] == 'P' || a[0] == 'P') packets.add(a == b);
            if (b[0] == 'S' || a[0] == 'S') sounds.add(a == b);
        }
        auto list = g.elements();
        if (list.size() != ee.size()) fail("elements " + std::to_string(ee.size()) + " vs " + std::to_string(list.size()));
        for (std::size_t i = 0; i < ee.size(); ++i) {
            const auto& r = ee[i];
            bool ok = i < list.size();
            if (ok) {
                const auto& e = list[i];
                ok = r[3] == e.kind && std::stoi(r[1]) == e.stratum && std::stoi(r[2]) == e.layer && box(r) == e.bounds;
                if (!ok) fail("E" + std::to_string(i) + " " + r[1] + "/" + r[2] + " " + r[3] + " " + rect(box(r)) +
                    " vs " + std::to_string(e.stratum) + "/" + std::to_string(e.layer) + " " + e.kind + " " + rect(e.bounds));
            }
            elements.add(ok);
        }
        if (actual.draws.size() != dd.size()) fail("draws " + std::to_string(dd.size()) + " vs " + std::to_string(actual.draws.size()));
        for (std::size_t i = 0; i < dd.size(); ++i) {
            const auto& r = dd[i];
            bool ok = i < actual.draws.size(), identical = false;
            if (ok) {
                const auto& d = actual.draws[i];
                const auto& expected = r[8];
                const auto data = hex(d.vertices);
                const auto texture = d.texture.empty() ? "-" : d.texture;
                auto clip = d.scissor.value_or(GuiRect{});
                identical = data == expected;
                ok = r[2] == d.pipeline && r[3] == texture && std::stoi(r[1]) == int(int(i) >= actual.firstAfterBlur)
                    && box(r) == clip && r[9] == (d.lightmap ? "UI Lightmap" : "-");
                auto prefix = "D" + std::to_string(i) + " " + r[2] + " " + r[3];
                if (!ok) fail(prefix + " " + rect(box(r)) + " vs " + d.pipeline + " " + texture + " " + rect(clip));
                if (!identical) {
                    auto pos = std::size_t(std::mismatch(data.begin(), data.end(), expected.begin(), expected.end()).second - expected.begin()) / 2;
                    fail(prefix + " byte " + std::to_string(pos) + "/" + std::to_string(expected.size()/2) + " " +
                        expected.substr(pos*2, 36) + " vs " + data.substr(pos*2, 36));
                }
            }
            bytes.add(identical, int(r[8].size()/2));
            draws.add(ok && identical);
        }
        frames.add(before == differences);
        cases[name].add(before == differences);
    }
};
// 제안이 떠 있는 동안 서버가 명령 표를 새로 보내도 (OP 를 주거나 데이터팩을 다시 읽을 때) 뜬 목록에서 고를 수 있다
void commandWindow(Fixture& f) {
    Writer table;  // 뿌리와 낱말 둘
    table.varint(3).u8(0).varint(2).varint(1).varint(2).u8(5).varint(0).utf("say").u8(5).varint(0).utf("seed").varint(0);
    const auto resend = [&] { f.commands.readTree(Reader(table.data), f.game.registries); };
    std::vector<std::string> saved;
    const auto before = std::exchange(f.host.send, [&](int, const Writer& w) { Reader r(w.data); r.varint(), saved.push_back(r.utf()); });
    const bool automatic = f.options.autoSuggestions;
    for (bool shown : {true, false}) {  // 자동 제안을 꺼 두면 목록이 뜨지 않는다
        f.options.autoSuggestions = shown, resend();
        const auto screen = edit::commandMinecart(f.host, 391, {}, &f.commands);
        screen->layout(500, 300);
        screen->typed('s'), resend();
        if (shown) screen->key({81, 1073741905});  // 목록의 다음 것. 목록이 없으면 다른 칸으로 옮겨 간다
        if (shown) screen->key({43, 9});
        screen->key({40, 13});
    }
    f.host.send = before, f.options.autoSuggestions = automatic;
    if (saved != std::vector<std::string>{"seed", "s"}) throw std::runtime_error("command window: " + (saved.empty() ? "nothing" : saved.front()));
}
int verify(const char* packList, const char* path, bool keys = false) {  // keys: 모든 화면을 키보드로 연 것 (oracle.sh Menus dev/packs.txt build/menus/keys.tsv keys)
    std::ifstream packs(std::filesystem::u8path(packList)), file(std::filesystem::u8path(path));
    if (!packs || !file) throw std::runtime_error("missing packs or oracle");
    Row paths;
    for (std::string line; std::getline(packs,line);) if (!line.empty()) paths.push_back(split(line).at(1));
    auto base = Pack::open(std::filesystem::u8path(paths.at(0)));
    auto index = Pack::open("build/fonts/assets");
    index->launcher = true;  // 게임에 든 것 (Pack::fromAssetIndex)
    if (!index->has("assets/minecraft/lang/ko_kr.json")) throw std::runtime_error("ko_kr index missing");
    loadItems("data/item_components.tsv");
    auto f = std::make_unique<Fixture>(base);
    std::unique_ptr<Assets> a;
    Compare v;
    std::vector<Row> elements, draws;
    Row frame, events;
    std::set<int> ids;
    std::map<std::string,std::set<std::string>> coverage;
    int pack = -1, end = -1;
    std::string lang;
    std::string setup;
    if (!std::getline(file, setup) || setup.rfind("R\t", 0) != 0) throw std::runtime_error("missing menu setup");
    f->setup(split(setup));
    for (std::string line; std::getline(file,line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto r = split(line);
        if (r.empty() || end >= 0) throw std::runtime_error("invalid oracle");
        if (r[0] == "P" && frame.empty()) {
            pack = std::stoi(r.at(1));
            if (!ids.insert(pack).second) throw std::runtime_error("repeated pack");
            std::vector<std::shared_ptr<Pack>> stack{base,index};
            if (pack) stack.push_back(Pack::open(std::filesystem::u8path(paths.at(pack))));
            a.reset();
            a = std::make_unique<Assets>(std::move(stack));
            f->host.resources = &a->resources, f->host.font = &a->font, f->host.language = &a->language;
            lang.clear();
        } else if (!a) throw std::runtime_error("missing P");
        else if (r[0] == "L" && frame.empty()) {
            lang = r.at(1);
            if (lang != "en_us" && lang != "ko_kr") throw std::runtime_error("invalid language");
            a->language = Language::load(a->resources, lang);
        } else if (r[0] == "T") a->keys[r.at(1)] = std::stoi(r.at(2));
        else if (r[0] == "F" && frame.empty() && r.size() == 7 && !lang.empty()) frame = r;
        else if (r[0] == "A" && !frame.empty()) events.push_back(r.at(1));
        else if (r[0] == "E" && r.size() == 8) elements.emplace_back(std::move(r));
        else if (r[0] == "D" && r.size() == 10) draws.emplace_back(std::move(r));
        else if (r[0] == "Z" && !frame.empty() && !elements.empty() && !draws.empty()) {
            int scale = std::stoi(frame[4]);
            std::string key = std::to_string(pack) + " " + lang + " x" + frame[4];
            if (scale < 1 || scale > 4 || !coverage[frame[1]].insert(key).second) throw std::runtime_error("invalid frame");
            v.name = frame[1], v.label = key + " " + v.name;
            GuiGraphics g(std::stoi(frame[2]), std::stoi(frame[3]), scale, a->atlas, a->fonts, a->font, a->language);
            try {
                f->run(g, frame, a->atlas, a->fonts, keys);
                v.compare(g, a->renderer.prepare(g), f->events, events, elements, draws);
            } catch (const std::exception& e) { throw std::runtime_error(v.label + ": " + e.what()); }
            events.clear(), frame.clear(), elements.clear(), draws.clear(), a->keys.clear();
        } else if (r[0] == "END" && frame.empty()) end = std::stoi(r.at(1));
        else throw std::runtime_error("invalid row " + r[0]);
    }
    for (auto& [name,count] : v.cases) if (count.total != count.passed) count.print(name.c_str());
    v.frames.print("frames"), v.elements.print("elements"), v.draws.print("draws"), v.bytes.print("vertex bytes");
    v.actions.print("events"), v.packets.print("packets"), v.sounds.print("sounds");
    if ((keys ? ids.size() != 1 : ids.size() < 2) || !ids.count(0) || end != v.frames.total || !frame.empty()) throw std::runtime_error("incomplete oracle");
    for (auto& name : split("confirm tab link trusted pack required death respawn hardcore pause paused message disconnected terrain waiting completed advancements stats book page write sign hanging notice choice cancel grid links list form editform scroll focus command multi locked wait loaded title lectern test instance structure jigsaw block minecart w21 w101 custom registered sleep accept decline reject stay clear config values social hide item tree", ' '))
        if (coverage[name].size() != (keys ? 1 : 8 * ids.size())) throw std::runtime_error("missing case " + name);
    commandWindow(*f);
    return v.differences ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) try {
    const char* packs = argc > 1 ? argv[1] : "dev/packs.txt";
    const int mouse = verify(packs, argc > 2 ? argv[2] : "build/menus/oracle.tsv");
    return verify(packs, "build/menus/keys.tsv", true) || mouse;
} catch (const std::exception& e) {
    std::cerr << "verify_menus: " << e.what() << "\n";
    return 1;
}
