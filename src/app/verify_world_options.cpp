// dev/tools/oracle.sh WorldOptions dev/packs.txt build/worldopts/oracle.tsv
// OUT=build/worldopts ./build.sh verify_world_options && ./build/worldopts/verify_world_options.exe
#include "../world_options.h"
#include "../menu_screens.h"
#include "../widgets.h"
#include "../gen/packet_ids.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {
using namespace mc;
using ScreenPtr = std::unique_ptr<Screen>;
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

// GameRuleMap은 객체 주소 기반 해시 순서다. 각 항목은 길이 바이트까지 견준다.
std::vector<Bytes> ruleBytes(const std::string& event) {
    auto data = decode(event.substr(1));
    Reader r(data);
    if (r.varint() != packets::play_out::SET_GAME_RULE) return {};
    int count = r.varint();
    if (count < 2) return {};
    std::vector<Bytes> parts;
    parts.emplace_back(data.begin(), data.end() - r.remaining());
    for (int i = 0; i < count; ++i) {
        auto start = data.end() - r.remaining();
        if constexpr (MC >= 260401) r.varint(); else r.utf();  // 26.4.1 은 규칙을 등록부의 번호로 적는다
        r.utf();
        parts.emplace_back(start, data.end() - r.remaining());
    }
    if (r.remaining()) throw ProtocolError("trailing set_game_rule");
    std::sort(parts.begin() + 1, parts.end());
    return parts;
}

struct Fixture {
    Game game;
    Interaction play;
    Options options;
    ScreenHost host{game, play, options};
    ScreenPtr screen, next;
    bool switched = false;
    Row events;
    int time = 0;
    explicit Fixture(std::shared_ptr<Pack> base) : game("data", std::move(base)), play(game) {
        host.millis = [this] { return time; };
        host.sound = [this](auto& id, float v, float p) { events.push_back("S" + id + "," + bits(v) + "," + bits(p)); };
        host.send = [this](int id, const Writer& b) {
            events.push_back("P" + hex(Writer().varint(id).raw(b.data.data(), b.data.size()).data));
        };
        host.clipboard = [] { return std::string{}; };
        host.open = [this](ScreenPtr child) {
            next = std::move(child);
            if (next) next->layout(screen->width, screen->height);
            switched = true;
        };
        game.playerId = 421;
    }
    int run(GuiGraphics& g, const Row& frame, const Atlas& gui, FontManager& fonts) {
        namespace in = packets::play_in;
        events.clear();
        time = 3750;
        game.permission = std::stoi(frame[6]);
        worldOptionsPacket(host, nullptr, {in::LOGIN, Writer().i32(game.playerId).boolean(std::stoi(frame[7]) != 0).data});
        if (!worldOptionsPacket(host, nullptr, {in::CHANGE_DIFFICULTY,
                Writer().varint(std::stoi(frame[8])).boolean(std::stoi(frame[9]) != 0).data}))
            throw std::runtime_error("missing difficulty");
        host.input = InputType::Mouse;
        screen = worldOptions(host, [this] { events.emplace_back("back"); host.open(nullptr); });
        screen->layout(g.width(), g.height());
        for (auto& step : split(frame[5], ',')) {
            if (step == "-") continue;
            if (!screen) throw std::runtime_error("unexpected close");
            auto args = split(step.substr(1), ':');
            auto n = [&](int i) { return std::stoi(args.at(i)); };
            switch (step[0]) {
                case 'p': {
                    GuiGraphics pre(std::stoi(frame[2]), std::stoi(frame[3]), g.guiScale(), gui, fonts, g.font, g.language);
                    screen->draw(pre, n(0), n(1), .25f);
                    pre.extractDeferredElements();
                    ++time;
                    break;
                }
                case 'm': {
                    MousePress e{double(n(0)), double(n(1)), 1, {args.size() > 2 ? n(2) : 0}};
                    host.input = InputType::Mouse;
                    screen->pressed(e);
                    if (!switched) screen->released(e);
                    break;
                }
                case 'w': host.input = InputType::Mouse; screen->scrolled(n(1), n(2), 0, n(0)); break;
                case 'k': {
                    const KeyPress e{n(0), n(1), {n(2)}};
#if MC >= 260400
                    if (const auto type = inputType(e, screen->inputCaptured())) host.input = *type;
#endif
                    screen->key(e);
                    break;
                }
                case 'c': screen->typed(n(0)); break;
                case 'd':
                case 'g':
                    worldOptionsPacket(host, screen.get(), {step[0] == 'd' ? in::CHANGE_DIFFICULTY : in::GAME_RULE_VALUES, decode(args[0])});
                    break;
                case 'o': {
                    Packet packet{in::ENTITY_EVENT, Writer().i32(game.playerId).u8(24 + n(0)).data};
                    game.handle(State::Play, packet);
                    if (game.permission != n(0)) throw std::runtime_error("bad permission");
                    worldOptionsPacket(host, screen.get(), packet);
                    break;
                }
                default: throw std::runtime_error("unknown input " + step);
            }
            if (switched) {
                switched = false;
                screen->closed();
                screen = std::move(next);
            }
        }
        if (!screen) return -1;
        screen->draw(g, std::stoi(frame[10]), std::stoi(frame[11]), .25f);
        g.extractDeferredElements();
        int focus = world_options_detail::screenFocus(screen.get());
        screen->closed();
        screen.reset();
        return focus;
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
    Count frames, elements, draws, bytes, actions, packets, wire, sounds, focus, metadata, validation;
    std::map<std::string,Count> cases;
    std::map<std::string,int> warnings;
    std::string label, name;
    int differences = 0;
    void fail(const std::string& reason, bool event = false) {
        ++differences;
        auto& count = warnings[name + (event ? "-action" : "")];
        if (++count <= 3) std::cerr << label << " " << reason << "\n";
    }
    void rule(const Row& r) {
        namespace detail = world_options_detail;
        if (metadata.total >= detail::ruleCount || r.size() < 24) throw std::runtime_error("invalid rule row");
        const auto& rule = detail::rules[metadata.total];
        auto value = [&](int n) -> std::string { return rule.integer ? std::to_string(n) : n ? "true" : "false"; };
        bool same = r[1] == rule.id && r[2] == rule.category && r[3] == value(rule.initial);
        metadata.add(same);
        if (!same) fail("rule " + r[1]);
        for (std::size_t i = 4; i < r.size(); ++i) {
            auto pos = r[i].find('=');
            if (pos == std::string::npos) throw std::runtime_error("missing rule result");
            auto input = r[i].substr(0, pos);
            auto parsed = detail::parseRule(rule, input);
            same = (parsed ? value(*parsed) : "!") == r[i].substr(pos + 1);
            validation.add(same);
            if (!same) fail(r[1] + " validation " + r[i]);
        }
    }
    void compare(const GuiGraphics& g, const GuiRenderer::Frame& actual, const Row& got, const Row& events,
                 const std::vector<Row>& ee, const std::vector<Row>& dd, int expectedFocus, int actualFocus) {
        int before = differences;
        focus.add(actualFocus == expectedFocus);
        if (actualFocus != expectedFocus) fail("focus " + std::to_string(expectedFocus) + " vs " + std::to_string(actualFocus));
        for (std::size_t i = 0; i < std::max(got.size(), events.size()); ++i) {
            auto a = i < got.size() ? got[i] : "-";
            auto b = i < events.size() ? events[i] : "-";
            bool same = a == b;
            bool packet = b[0] == 'P' || a[0] == 'P';
            if (packet) wire.add(same);
            if (!same && a[0] == 'P' && b[0] == 'P') {
                auto parts = ruleBytes(b);
                same = !parts.empty() && parts == ruleBytes(a);
            }
            if (!same) fail("action " + b + " vs " + a, true);
            actions.add(same);
            if (packet) packets.add(same);
            if (b[0] == 'S' || a[0] == 'S') sounds.add(same);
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
int verify(const char* packList, const char* path) {
    std::ifstream packs(std::filesystem::u8path(packList)), file(std::filesystem::u8path(path));
    if (!packs || !file) throw std::runtime_error("missing packs or oracle");
    Row paths;
    for (std::string line; std::getline(packs,line);) if (!line.empty()) paths.push_back(split(line).at(1));
    auto base = Pack::open(std::filesystem::u8path(paths.at(0)));
    auto index = Pack::open("build/fonts/assets");
    index->launcher = true;  // 게임에 든 것 (Pack::fromAssetIndex)
    if (!index->has("assets/minecraft/lang/ko_kr.json")) throw std::runtime_error("ko_kr index missing");
    auto f = std::make_unique<Fixture>(base);
    std::unique_ptr<Assets> a;
    Compare v;
    std::vector<Row> elements, draws;
    Row frame, events;
    std::set<int> ids;
    std::map<std::string,std::set<std::string>> coverage;
    int pack = -1, end = -1;
    std::string lang;

    for (std::string line; std::getline(file,line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto r = split(line);
        if (r.empty() || end >= 0) throw std::runtime_error("invalid oracle");
        if (r[0] == "R" && !a) v.rule(r);
        else if (r[0] == "P" && frame.empty()) {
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
        } else if (r[0] == "W" && frame.empty() && !lang.empty()) {
            // JVM마다 달라지는 규칙 순회 순서와 무관하게 같은 글꼴 페이지에서 출발한다.
            auto text = decode(r.at(1));
            a->font.width({{{}, utf32(std::string(text.begin(), text.end()))}});
        } else if (r[0] == "T") a->keys[r.at(1)] = std::stoi(r.at(2));
        else if (r[0] == "F" && frame.empty() && r.size() == 13 && !lang.empty()) frame = r;
        else if (r[0] == "A" && !frame.empty()) events.push_back(r.at(1));
        else if (r[0] == "E" && r.size() == 8) elements.emplace_back(std::move(r));
        else if (r[0] == "D" && r.size() == 10) draws.emplace_back(std::move(r));
        else if (r[0] == "Z" && !frame.empty() && ((frame[12] == "-1" && elements.empty() && draws.empty()) ||
                   (frame[12] != "-1" && !elements.empty() && !draws.empty()))) {
            int scale = std::stoi(frame[4]);
            std::string key = std::to_string(pack) + " " + lang + " x" + frame[4];
            if (scale < 1 || scale > 4 || !coverage[frame[1]].insert(key).second) throw std::runtime_error("invalid frame");
            v.name = frame[1], v.label = key + " " + v.name;
            GuiGraphics g(std::stoi(frame[2]), std::stoi(frame[3]), scale, a->atlas, a->fonts, a->font, a->language);
            try {
                int focus = f->run(g, frame, a->atlas, a->fonts);
                v.compare(g, a->renderer.prepare(g), f->events, events, elements, draws, std::stoi(frame[12]), focus);
            } catch (const std::exception& e) { throw std::runtime_error(v.label + ": " + e.what()); }
            events.clear(), frame.clear(), elements.clear(), draws.clear(), a->keys.clear();
        } else if (r[0] == "END" && frame.empty()) end = std::stoi(r.at(1));
        else throw std::runtime_error("invalid row " + r[0]);
    }
    for (auto& [name,count] : v.cases) if (count.total != count.passed) count.print(name.c_str());
    v.frames.print("frames"), v.elements.print("elements"), v.draws.print("draws"), v.bytes.print("vertex bytes");
    v.actions.print("events"), v.packets.print("packets (entries)"), v.wire.print("packets (wire order)");
    v.sounds.print("sounds"), v.focus.print("focus"), v.metadata.print("rules"), v.validation.print("rule values");
    if (v.metadata.total != world_options_detail::ruleCount) throw std::runtime_error("incomplete rules");
    if ((ids.size() != 1 && ids.size() != paths.size()) || !ids.count(0) || end != v.frames.total || !frame.empty()) throw std::runtime_error("incomplete oracle");
    for (auto& name : split("normal operator locked hardcore denied moderator category cycle shift arrows wheel apply cancel lock unlock popup "
            "lockyes lockno lockesc changed serverlock grant revoke pending full page1 page2 page3 page4 page5 page6 page7 page8 page9 end "
            "hover search empty local tab down navigate toggle invalid valid zero overflow bool integer multi discard keep discardyes discardno "
            "rulesrevoke unchanged duplicate malformed pendingsearch restrict rulesgrant keylock keyyes keyno keyescape keyrules keyconfirm "
            "keydiscard keykeep keysearch poploss poplossback afterchange draft peaceful negative underflow lockoff lockhard hardcoreopen "
            "tabcancel tablist tabrow reversetab tofooter tosearch toend tonext returnfocus categorysearch descriptsearch blockedquery pendingdone lockonly", ' '))
        if (coverage[name].size() != 8 * ids.size()) throw std::runtime_error("missing case " + name);
    return v.differences ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) try {
    return verify(argc > 1 ? argv[1] : "dev/packs.txt", argc > 2 ? argv[2] : "build/worldopts/oracle.tsv");
} catch (const std::exception& e) {
    std::cerr << "verify_world_options: " << e.what() << "\n";
    return 1;
}
