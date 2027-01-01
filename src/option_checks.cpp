#include "options.h"
#include "component.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {

// 정답 도구(Lobby --options)가 뽑은 줄 수. 26.4 에 설정 셋(improvedFog ...), 키 하나(repeatRecipeOrTrade)가 늘었다
constexpr bool kNew = MC >= 260400;
constexpr int kFields = kNew ? 197 : 194, kVanillaKeys = kNew ? 63 : 62, kPresets = kNew ? 57 : 54, kValidations = kNew ? 194 : 190;

void expectSetting(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error("options: " + message);
}

std::string settingsFile(const std::string& file) {
    std::ifstream f(std::filesystem::u8path(file), std::ios::binary);
    expectSetting(bool(f), file);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

int checkSave(const mc::Options& options, const std::string& name, const std::string& path) {
    std::ifstream in("data/lobby_" + name + ".tsv");
    int count = 0;
    std::string body;
    for (std::string line; std::getline(in, line); ++count) {
        auto tab = line.find('\t');
        auto field = line.substr(0, tab);
        auto got = options.get(field);
        expectSetting(got == line.substr(tab + 1), name + " " + line + " != " + got);
        line[tab] = ':';
        body += line + "\r\n";
    }
    expectSetting(count == kFields && options.save(path) && settingsFile(path) == body, name + " save");
    mc::Options copy;
    expectSetting(copy.load(path) && copy.save(path) && settingsFile(path) == body, name + " round trip");
    return count;
}

int checkKeys(mc::KeyBinds& keys) {
    std::ifstream in("data/lobby_input.tsv");
    int count = 0;
    for (std::string line; std::getline(in, line); ++count) {
        auto tab = line.find('\t');
        auto command = line.substr(0, tab);
        if (command == "release") keys.releaseAll();
        else if (command == "restore") keys.restoreToggleStatesOnScreenClosed();
        else if (command == "reset") keys.resetToggleKeys();
        else if (command == "consume") {
            for (int i = 0; i < keys.size(); ++i) {
                bool clicked = keys[i].clicks > 0;
                expectSetting(keys.consumeClick(i) == clicked, keys[i].name);
            }
        } else {
            int i = keys.find(command.substr(command.find(' ') + 1));
            expectSetting(i >= 0, command);
            bool down = command.compare(0, 5, "down ") == 0;
            keys.set(keys[i].key, down);
            if (down) keys.click(keys[i].key);
        }
        std::string states;
        for (int i = 0; i < kVanillaKeys; ++i) {  // 그 뒤는 우리 것
            if (i) states += ',';
            states += keys.isDown(i) ? '+' : '-';
            states += std::to_string(keys[i].clicks);
        }
        expectSetting(states == line.substr(tab + 1), "input " + std::to_string(count) + " " + command);
    }
    expectSetting(count == 24, "input count");
    return count;
}

int checkLabels(mc::KeyBinds& keys, mc::Language& language) {
    std::ifstream in("data/lobby_display.tsv");
    int count = 0, key, known, translated;
    std::string expected;
    int i = keys.find("key.jump");
    while (in >> key >> known >> translated >> expected) {
        if (known) language.entries[mc::KeyBinds::name(key)] = "present";
        keys.bind(i, key);
        auto label = language.keybind("key.jump");
        std::string hex;
        constexpr char digits[] = "0123456789abcdef";
        for (unsigned char b : label.text) {
            hex += digits[b >> 4];
            hex += digits[b & 15];
        }
        expectSetting(hex == expected && label.type == (translated ? mc::Component::Translate : mc::Component::Text),
                      "label " + std::to_string(key) + " " + label.text + " != " + expected);
        ++count;
    }
    expectSetting(count == 255, "display count");
    return count;
}

int checkOptionCodecs() {
    mc::Options o;
    std::ifstream in("data/lobby_validation.tsv");
    int count = 0;
    std::string name, raw, expected;
    while (in >> name >> raw >> expected) {
        o.set(name, raw);
        auto got = o.get(name);
        expectSetting(got == expected, name + " " + raw + " -> " + got + " != " + expected);
        ++count;
    }
    expectSetting(count == kValidations, "validation count");
    return count;
}

}  // namespace

void verifyLobbyOptions() {
    using namespace mc;
    std::filesystem::create_directories("build/lobby");
    const std::string path = "build/lobby/verify_options.txt";
    Options o;
    int fields = checkSave(o, "options", path);
    int vanilla = 0;
    for (int i = 0; i < o.keys.size(); ++i) vanilla += o.keys[i].category != "key.category.equilient";
    expectSetting(vanilla == kVanillaKeys && o.keys.size() == kVanillaKeys + 1, "bindings");  // 줌은 우리 것. 애드온의 키는 켰을 때만 있다
    for (int i = 0; i < o.keys.size(); ++i) expectSetting(o.keys.conflicts(i).empty(), o.keys[i].name);
    std::ifstream codes("data/lobby_codes.tsv");
    int n, names = 0;
    std::string name;
    while (codes >> n >> name) {
        expectSetting(KeyBinds::parse(name) == n && KeyBinds::name(n) == name, name);
        ++names;
    }
    expectSetting(names == 255, "SDL names");
    {  // 세션 하나만의 설정: 쓰는 동안에도 파일에는 원래 값
        Options p;
        p.save(path);
        const std::string before = settingsFile(path);
        p.lend({{"renderDistance", "4"}, {"resourcePacks", Options::packList({"file/A \"b\".zip"})}, {"soundCategory_master", "0.25"}});
        expectSetting(p.renderDistance == 4 && p.resourcePacks == std::vector<std::string>{"file/A \"b\".zip"} && p.soundVolumes[0] == .25 && p.get("graphicsPreset") == Options().get("graphicsPreset"), "lent");
        expectSetting(p.save(path) && settingsFile(path) == before, "lent save");
        p.set("renderDistance", "6");
        expectSetting(p.save(path) && settingsFile(path) == before, "lent change stays out of the file");
        p.set("gamma", "1.0");
        auto own = p.giveBack();
        expectSetting(own.size() == 3 && own[0].second == "6" && p.renderDistance == Options().renderDistance && p.resourcePacks.empty() && p.get("gamma") == "1.0" && p.giveBack().empty(), "given back");
        for (const char* name : {"mouseWheelSensitivity", "fovEffectScale", "darknessEffectScale", "chatOpacity", "entityDistanceScaling", "fov", "glintSpeed"})  // 몇 번을 오가도 원래 값 그대로
            for (const char* value : {"0.537", "0.081", "0.3", "0.9"}) {
                p.set(name, value);
                const std::string was = p.get(name);
                own = {{name, "1.0"}};
                for (int i = 0; i < 20; i++) p.lend(own), own = p.giveBack();
                expectSetting(p.get(name) == was && own.front().second == "1.0", std::string("lent and returned ") + name + " " + was + " " + p.get(name));
            }
    }
    int presets = 0;
    for (int column = 0; column < 3; ++column) {
        o.applyPreset(std::array<const char*, 3>{"fast", "fancy", "fabulous"}[column]);
        std::ifstream in("data/lobby_presets.tsv");
        for (std::string line; std::getline(in, line); ++presets) {
            std::istringstream row(line);
            std::string field, expected;
            row >> field;
            for (int i = 0; i <= column; ++i) row >> expected;
            expectSetting(o.get(field) == expected, "preset " + field);
        }
    }
    expectSetting(presets == kPresets, "preset count");
    o.set("ao", "false");
    std::vector<std::string> changes;
    o.applyPreset("fabulous", false, [&](const std::string& key) { changes.push_back(key); });
    expectSetting(changes == std::vector<std::string>{"ao"}, "preset child notifications");
    o.fov = 95;
    o.set("gamma", "0.812345678901234");
    int jump = o.keys.find("key.jump");
    o.keys.bind(jump, -5);
    o.resourcePacks = {"vanilla", "file/테스트 팩.zip", "file/a&b"};
    o.incompatibleResourcePacks = {"file/a&b"};
    o.lang = "ko_kr";
    o.lastServer = "localhost:25566";
    o.set("toggleCrouch", "true");
    o.set("toggleUse", "true");
    o.set("soundCategory_music", "0.37");
    o.set("modelPart_hat", "false");
    o.set("modelPart_right_pants_leg", "false");
    fields += checkSave(o, "changed", path);
    int steps = checkKeys(o.keys);
    Language language;
    o.keys.install(language);
    expectSetting(language.keybind("key.jump").text == "key.mouse" && language.keybind("key.jump").with.at(0).text == "5", "mouse name");
    int labels = checkLabels(o.keys, language);
    int codecs = checkOptionCodecs();
    int forward = o.keys.find("key.forward");
    o.keys.bind(jump, o.keys[forward].key);
    expectSetting(o.keys.conflicts(jump) == std::vector<int>{forward}, "conflict");
    o.keys.reset();
    expectSetting(o.keys.conflicts(forward).empty(), "reset");
    const std::string extra = "fullscreenResolution:1920x1080@60:24\r\nnewOption:a:b\r\nunknown\r\n";
    std::ofstream(path, std::ios::binary | std::ios::app) << extra;
    expectSetting(o.load(path) && o.get("newOption") == "a:b" && o.save(path), "extra");
    auto roundTrip = settingsFile(path);
    expectSetting(roundTrip.substr(roundTrip.size() - extra.size()) == extra, "unknown lines");
    o.set("renderDistance", "7");
    expectSetting(o.get("graphicsPreset") == "\"custom\"" && o.renderDistance == 7, "custom");
    std::cout << "options " << fields << " fields, 2 saves + 2 reloads, " << presets << " preset values, "
              << codecs << " codec cases, " << names << " key codes, " << labels << " labels, "
              << steps << " events x " << o.keys.size() << " keys\n";
}
