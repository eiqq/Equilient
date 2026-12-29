#include "debug_screen.h"
#include "gen/packet_ids.h"
#include "item_codec.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace mc {
namespace {
using Result = DebugKeyResult;
using ComponentList = std::vector<Component>;

struct DebugBindings {
    explicit DebugBindings(const KeyBinds& keys) : lookup(keys) {}
    const KeyBinds& lookup;
    int find(const char* name) const { return lookup.find(std::string("key.debug.") + name); }
    int overlay = find("overlay"), modifier = find("modifier"), crash = find("crash"), chunks = find("reloadChunk"),
        hitboxes = find("showHitboxes"), clear = find("clearChat"), borders = find("showChunkBorders"),
        advanced = find("showAdvancedTooltips"), inspect = find("copyRecreateCommand"), spectate = find("spectate"),
        mode = find("switchGameMode"), options = find("debugOptions"), focus = find("focusPause"), dump = find("dumpDynamicTextures"),
        packs = find("reloadResourcePacks"), profiling = find("profiling"), location = find("copyLocation"), version = find("dumpVersion"),
        pie = find("profilingChart"), fps = find("fpsCharts"), network = find("networkCharts"), lightmap = find("lightmapTexture"),
        transparency = find("improvedTransparency");
};

const DebugBindings& bindings() {
    // 번호는 고정이지만 사용자가 배정한 키는 매번 확인한다.
    static const KeyBinds defaults;
    static const DebugBindings ids(defaults);
    return ids;
}

struct DebugKeyData {
    struct Mode { int id; std::string item, title; };
    std::array<Mode,4> modes{};
    ComponentList version;
    DebugKeyData() {
        std::ifstream file("data/debug_keys.tsv");
        for (auto& m : modes)
            if (!(file >> m.id >> m.item >> m.title)) throw std::runtime_error("data/debug_keys.tsv");
        for (std::string line; std::getline(file, line);) {
            if (line.empty()) continue;
            std::istringstream row(line);
            std::string key, part;
            std::getline(row, key, '\t');
            Component c = Component::translatable(key);
            while (std::getline(row, part, '\t')) c.with.push_back(Component::literal(part));
            version.push_back(std::move(c));
        }
    }
};

const DebugKeyData& keyData() { static const DebugKeyData table; return table; }

void feedback(Result& r, const char* key, ComponentList args = {}, bool warning = false) {
    Component prefix = Component::translatable("debug.prefix");
    prefix.style.color = warning ? 0xff5555 : 0xffff55;
    prefix.style.bold = true;
    Component message;
    message.extra.push_back(std::move(prefix));
    message.extra.push_back(Component::literal(" "));
    message.extra.push_back(Component::translatable(key, std::move(args)));
    r.messages.push_back(std::move(message));
}

Component debugPath(const std::filesystem::path& label, const std::filesystem::path& target) {
    Component c = Component::literal(label.u8string());
    c.style.underlined = true;
    auto event = std::make_shared<Nbt>();
    event->type = Nbt::Compound;
    Nbt part;
    part.type = Nbt::String;
    part.text = "open_file";
    event->fields.emplace_back("action", part);
    part.text = target.u8string();
    event->fields.emplace_back("path", std::move(part));
    c.style.clickEvent = std::move(event);
    return c;
}

Component keyName(const ScreenHost& host, int index) {
    const auto& keys = host.options.keys;
    if (host.language) return keys.display(index, *host.language);
    return Component::translatable(KeyBinds::name(keys[index].key));
}

// 자바 %.2f 는 최단 십진 표기에서 절댓값을 반올림한다.
std::string twoPlaces(double v) {
    std::string s = javaText(std::abs(v));
    if (!std::isfinite(v)) return v < 0 ? "-" + s : s;
    const auto dot = s.find('.'), e = s.find('E');
    int point = int(dot);
    if (e != std::string::npos) {
        point += std::stoi(s.substr(e + 1));
        s.resize(e);
    }
    s.erase(dot, 1);
    if (point <= 0) s.insert(0, std::size_t(1 - point), '0'), point = 1;
    const auto len = std::size_t(point + 2);
    const bool carry = s.size() > len && s[len] >= '5';
    s.resize(len, '0');
    if (carry) {
        const auto p = s.find_last_not_of('9');
        if (p == std::string::npos) s.assign("1").append(len, '0');
        else {
            ++s[p];
            s.replace(p + 1, len - p - 1, len - p - 1, '0');
        }
    }
    s.insert(s.size() - 2, 1, '.');
    return std::signbit(v) ? "-" + s : s;
}

std::string position(Double3 p) {
    return twoPlaces(p[0]) + " " + twoPlaces(p[1]) + " " + twoPlaces(p[2]);
}

// 블록과 달리 엔티티는 TextComponentTagVisitor의 공백과 HashMap 순서까지 복사된다.
void entityText(std::string& out, const Nbt& tag, int depth = 0) {
    if (tag.type == Nbt::Compound) {
        if (depth >= 64 && !tag.fields.empty()) { out += "{<...>}"; return; }
        out += '{';
        std::size_t capacity = 16;
        while (capacity * 3 / 4 < tag.fields.size()) capacity *= 2;
        std::vector<std::pair<std::size_t,std::size_t>> order;
        order.reserve(tag.fields.size());
        for (std::size_t i = 0; i < tag.fields.size(); ++i) {
            const auto& key = tag.fields[i].first;
            if (!depth && (key == "UUID" || key == "Pos")) continue;
            std::uint32_t h = 0;
            for (auto c : utf16(key)) h = h * 31 + c;
            order.emplace_back((h ^ (h >> 16)) & (capacity - 1), i);
        }
        std::sort(order.begin(), order.end());
        for (std::size_t i = 0; i < order.size(); ++i) {
            if (i) out += ", ";
            const auto& field = tag.fields[order[i].second];
            const auto& key = field.first;
            if (key.empty() || key.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._+-") != std::string::npos) {
                Nbt quoted;
                quoted.type = Nbt::String;
                quoted.text = key;
                out += snbt(quoted);
            } else out += key;
            out += ": ";
            entityText(out, field.second, depth + 1);
        }
        out += '}';
    } else if (tag.type == Nbt::List) {
        if (depth >= 64 && !tag.list.empty()) { out += "[<...>]"; return; }
        out += '[';
        for (std::size_t i = 0; i < tag.list.size(); ++i) {
            if (i) out += ", ";
            entityText(out, tag.list[i], depth + 1);
        }
        out += ']';
    } else if (tag.type == Nbt::ByteArray || tag.type == Nbt::IntArray || tag.type == Nbt::LongArray) {
        out += tag.type == Nbt::ByteArray ? "[B;" : tag.type == Nbt::IntArray ? "[I;" : "[L;";
        for (std::size_t i = 0; i < tag.numbers.size() && i < 128; ++i) {
            out += " " + std::to_string(tag.numbers[i]);
            if (tag.type != Nbt::IntArray) out += tag.type == Nbt::LongArray ? 'L' : 'b';
            if (i + 1 != tag.numbers.size()) out += ',';
        }
        if (tag.numbers.size() > 128) out += "<...>";
        out += ']';
    } else out += snbt(tag);
}

std::string setBlock(const Game& game, BlockPos p) {
    const int state = game.world.block(p.x,p.y,p.z);
    const auto& type = game.blocks.type(state);
    std::string s = "/setblock " + std::to_string(p.x) + " " + std::to_string(p.y) + " " + std::to_string(p.z) + " " + type.name;
    if (type.states > 1) {
        // 속성 있는 블록을 처음 복사할 때만 상태표를 읽는다.
        static const auto properties = [] {
            std::ifstream file("data/block_states.tsv");
            std::vector<std::string> rows;
            for (std::string line; std::getline(file, line);)
                rows.push_back(line.substr(line.rfind('\t') + 1));
            return rows;
        }();
        s += "[" + properties.at(state) + "]";
    }
    return s;
}

void copyTarget(ScreenHost& host, Result& result, std::string command, const Nbt* tag, bool server, const Double3* pos) {
    if (pos) {
        command += " " + position(*pos);
        if (tag && *tag) {
            command += ' ';
            entityText(command, *tag);
        }
        feedback(result, server ? "debug.inspect.server.entity" : "debug.inspect.client.entity");
    } else {
        if (tag && *tag) command += snbt(*tag);
        feedback(result, server ? "debug.inspect.server.block" : "debug.inspect.client.block");
    }
    if (host.copy) host.copy(command);
}

void changeMode(ScreenHost& host, int mode) {
    if (host.send) host.send(packets::play_out::CHANGE_GAME_MODE, Writer().varint(mode));
}
}  // namespace

GameModeSwitcherScreen::GameModeSwitcherScreen(ScreenHost& owner, int previous, bool allowed)
    : Screen(owner), gameMaster(allowed), initial(0), selected(0) {
    if (previous < 0) previous = host.game.gameMode == 1 ? 0 : 1;
    for (int i = 0; i < 4; ++i) {
        const auto& m = keyData().modes[i];
        if (previous == m.id) initial = i;
        icons[i] = newItemStack(m.item);
    }
    selected = initial;
}

void GameModeSwitcherScreen::layout(int w, int h) {
    Screen::layout(w,h);
    marked.fill(false);
    selected = initial;
    if (!host.language) return;
    for (int i = 0; i < 4; ++i)
        names[i] = visualOrder(flatten(Component::translatable(keyData().modes[i].title), *host.language));
    auto label = keyName(host, bindings().mode);
    label.style.color = 0x55ffff;
    selectTip = visualOrder(flatten(Component::translatable("debug.gamemodes.select_next", {label}), *host.language));
}

void GameModeSwitcherScreen::draw(GuiGraphics& g, int mx, int my, float) {
    const int cx = width / 2, cy = height / 2;
    g.nextStratum();
    g.blit("textures/gui/container/gamemode_switcher.png", cx - 62, cy - 58, cx + 63, cy + 17, 0, 125.f/128, 0, 75.f/128);
    g.nextStratum();
    g.centeredText(names[selected], cx, cy - 51, 0xffffffff);
    g.centeredText(selectTip, cx, cy + 5, 0xffffffff);
    if (!started) firstX = mx, firstY = my, started = true;
    const bool moved = (mx != firstX || my != firstY) && g.containsPointInScissor(mx,my);
    static const std::string slot = "gamemode_switcher/slot", highlight = "gamemode_switcher/selection";
    for (int i = 0; i < 4; ++i) {
        const int x = cx - 59 + 31*i, y = cy - 31;
        g.sprite(slot, x,y,26,26);
        if (marked[i]) g.sprite(highlight, x,y,26,26);
        g.item(icons[i], x+5,y+5);
        // 바닐라는 그린 뒤 선택 표시를 바꾸고, 그 뒤에 마우스를 본다.
        if (marked[i] != (selected == i)) g.live = true;
        marked[i] = selected == i;
        if (moved && mx >= x && mx < x+26 && my >= y && my < y+26 && selected != i) {
            selected = i;
            g.live = true;
        }
    }
}

void GameModeSwitcherScreen::choose() {
    const int mode = keyData().modes[selected].id;
    if (gameMaster && mode != host.game.gameMode && host.game.entities.find(host.game.playerId)) changeMode(host,mode);
    if (host.open) host.open(nullptr);
}
bool GameModeSwitcherScreen::key(const KeyPress& e) {
    if (e.key && e.key == host.options.keys[bindings().mode].key) {
        started = false;
        selected = (selected + 1) % 4;
        return true;
    }
    if (e.key != 41) return false;
    if (host.open) host.open(nullptr);
    return true;
}
bool GameModeSwitcherScreen::keyUp(const KeyPress& e) {
    if (!e.key || e.key != host.options.keys[bindings().modifier].key) return false;
    choose();
    return true;
}
bool GameModeSwitcherScreen::released(const MousePress& e) {
    if (!e.button || -e.button != host.options.keys[bindings().modifier].key) return false;
    choose();
    return true;
}

void DebugKeys::reset() { *this = DebugKeys{}; }

DebugKeyResult DebugKeys::handle(ScreenHost& host, const Packet& packet) {
    Result result;
    if (pending.empty() || packet.id != packets::play_in::TAG_QUERY) return result;
    Reader r(packet.body);
    if (r.varint() != transaction) return result;
    auto tag = Nbt::read(r);
    if (entity >= 0) {
        if (const auto* target = host.game.entities.find(entity)) previousPos = target->pos;
    }
    copyTarget(host, result, std::move(pending), &tag, true, entity >= 0 ? &previousPos : nullptr);
    pending.clear();
    result.handled = true;
    return result;
}

DebugKeyResult DebugKeys::tick(ScreenHost& host) {
    Result result;
    if (start < 0 || !host.millis) return result;
    const auto now = host.millis(), remaining = 10000 - (now - start);
    if (remaining < 0) {
        result.actions.push_back(Result::Crash);
        start = -1;
    } else if (now - last >= 1000) {
        if (reported) feedback(result, "debug.crash.warning", {Component::literal(std::to_string((remaining + 999) / 1000))}, true);
        else feedback(result, "debug.crash.message", {keyName(host, bindings().modifier), keyName(host, bindings().crash)});
        reported = true;
        last = now;
    }
    return result;
}

DebugKeyResult DebugKeys::texturesSaved(const std::filesystem::path& dir) {
    Result result;
    feedback(result, "debug.dump_dynamic_textures", {debugPath(std::filesystem::path("screenshots") / "debug", dir)});
    return result;
}

DebugKeyResult DebugKeys::profilingStopped(double seconds, int ticks, const std::filesystem::path& archive) {
    Result result;
    if (ticks > 0 || seconds > 0) {
        feedback(result, "commands.debug.stopped", {Component::literal(twoPlaces(seconds)), Component::literal(std::to_string(ticks)),
                                                   Component::literal(twoPlaces(ticks / seconds))});
    }
    if (!archive.empty()) feedback(result, "debug.profiling.stop", {debugPath(archive, archive.parent_path())});
    return result;
}

DebugKeyResult DebugKeys::key(ScreenHost& host, DebugScreen& debug, const KeyPress& e, bool down, const DebugKeyInput& input) {
    Result result;
    auto& options = host.options;
    const auto& keys = options.keys;
    const auto& b = bindings();
    auto match = [&](int index) { return e.key && keys[index].key == e.key; };
    const bool same = keys[b.modifier].key == keys[b.overlay].key;
    const bool modifier = held || keys.isDown(b.modifier);
    if (match(b.crash)) crashing = down;
    if (!crashing || !modifier) start = -1;
    else if (start < 0 && host.millis) {
        used = same;
        start = last = host.millis();
        reported = false;
    }
    if (match(b.modifier)) {
        held = down;
        if (!down) {
            if (same && !used) debug.toggleOverlay();
            used = false;
            start = -1;
            return result;
        }
        if (!e.repeat) used = false;
    }
    if (!down) return result;
    if (!same && match(b.overlay) && !e.repeat) debug.toggleOverlay();
    if (!modifier) {
        if (debug.overlay() && debug.profiler()) {
            const int digit = e.key >= 89 && e.key <= 98 ? e.key - 88 : e.key - 29;
            if (digit >= 1 && digit <= 10) debug.profilerKey(digit % 10);
        }
        return result;  // 같은 숫자는 핫바에도 전달한다
    }
    auto action = [&](Result::Action a) { result.actions.push_back(a); result.handled = true; };
    auto toggleOption = [&](bool& value, const char* on, const char* off) {
        value = !value;
        feedback(result, value ? on : off);
        action(Result::SaveOptions);
    };
    if (e.key == 41 && !input.screenOpen) {
        action(Result::Pause);
        used = same;
        return result;
    }
    if (start >= 0 && host.millis && host.millis() - start > 100) {
        result.handled = true;
        return result;
    }
    Game& game = host.game;
    const auto* player = game.entities.find(game.playerId);
    const bool full = player && !input.reduced;
    if (match(b.chunks)) {
        action(Result::ReloadChunks);
        feedback(result, "debug.reload_chunks.message");
    }
    if (match(b.hitboxes) && full) {
        action(Result::Hitboxes);
        feedback(result, debug.toggle("entity_hitboxes") ? "debug.show_hitboxes.on" : "debug.show_hitboxes.off");
    }
    if (match(b.clear)) action(Result::ClearChat);
    if (match(b.borders) && full) {
        action(Result::ChunkBorders);
        feedback(result, debug.toggle("chunk_borders") ? "debug.chunk_boundaries.on" : "debug.chunk_boundaries.off");
    }
    if (match(b.advanced)) toggleOption(options.advancedItemTooltips, "debug.advanced_tooltips.on", "debug.advanced_tooltips.off");
    if (match(b.inspect)) {
        result.handled = true;
        if (full) {
            const auto hit = input.hit ? *input.hit : host.play.target();
            const bool query = input.gameMaster && !e.mods.shift();
            const Nbt* tag = input.gameMaster ? input.localTag : nullptr;
            if (hit.type == HitResult::Block) {
                auto command = setBlock(game, hit.pos);
                if (query && host.send) {
                    pending = std::move(command);
                    entity = -1;
                    host.send(packets::play_out::BLOCK_ENTITY_TAG_QUERY, Writer().varint(++transaction).i64(World::packed(hit.pos)));
                } else {
                    if (input.gameMaster && !tag)
                        if (const auto* be = game.world.blockEntity(hit.pos)) tag = &be->data;
                    copyTarget(host,result,std::move(command),tag,false,nullptr);
                }
            } else if (hit.type == HitResult::Entity) {
                if (const auto* target = game.entities.find(hit.entity)) {
                    auto command = "/summon " + game.registries.name("minecraft:entity_type", target->type);
                    if (query && host.send) {
                        pending = std::move(command);
                        entity = hit.entity;
                        previousPos = target->pos;
                        host.send(packets::play_out::ENTITY_TAG_QUERY, Writer().varint(++transaction).varint(entity));
                    } else copyTarget(host,result,std::move(command),tag,false,&target->pos);
                }
            }
        }
    }
    if (match(b.spectate)) {
        if (!player || !input.gameMaster) feedback(result, "debug.creative_spectator.error");
        else changeMode(host, !game.spectator() ? 3 : input.previousMode < 0 ? 1 : input.previousMode);
        result.handled = true;
    }
    if (match(b.mode) && player && !input.screenOpen) {
        if (!input.gameMaster) feedback(result, "debug.gamemodes.error");
        else if (host.open) {
            host.open(std::make_unique<GameModeSwitcherScreen>(host,input.previousMode));
            held = false;
        }
        result.handled = true;
    }
    if (match(b.options)) {
        if (input.optionsOpen || input.interruptible) {
            if (host.open) {
                if (input.optionsOpen) host.open(nullptr);
                else host.open(std::make_unique<DebugOptionsScreen>(host,debug));
            } else action(Result::ToggleOptions);
        }
        result.handled = true;
    }
    if (match(b.focus)) toggleOption(options.pauseOnLostFocus, "debug.pause_focus.on", "debug.pause_focus.off");
    if (match(b.dump)) action(Result::DumpTextures);
    if (match(b.packs)) {
        feedback(result, "debug.reload_resourcepacks.message");
        action(Result::ReloadPacks);
    }
    if (match(b.profiling)) {
        action(Result::Profiling);
        if (!input.profiling) feedback(result, "debug.profiling.start", {Component::literal("10"),keyName(host,b.modifier),keyName(host,b.profiling)});
    }
    if (match(b.location) && full) {
        feedback(result, "debug.copy_location.message");
        if (host.copy) host.copy("/execute in " + game.world.dimension().name + " run tp @s " +
                                 position(player->pos) + " " + twoPlaces(player->yRot) + " " + twoPlaces(player->xRot));
        result.handled = true;
    }
    if (match(b.version)) {
        feedback(result, "debug.version.header");
        const auto& lines = keyData().version;
        result.messages.insert(result.messages.end(), lines.begin(), lines.end());
        result.handled = true;
    }
    if (match(b.pie)) debug.toggleProfiler(), result.handled = true;
    if (match(b.fps)) debug.toggleChart(DebugScreen::Chart::Fps), result.handled = true;
    if (match(b.network)) debug.toggleChart(DebugScreen::Chart::Network), result.handled = true;
#if MC >= 260400
    if (match(b.lightmap)) debug.toggleLightmap(), result.handled = true;
#else
    if (match(b.lightmap)) debug.toggleChart(DebugScreen::Chart::Lightmap), result.handled = true;
#endif
    if (match(b.transparency)) {
        toggleOption(options.improvedTransparency, "debug.improvedTransparency.on", "debug.improvedTransparency.off");
        action(Result::Transparency);
    }
    if (same && result.handled) used = true;
    return result;
}

}  // namespace mc
