#include "commands.h"
#include "chat_link.h"

#include "gen/packet_ids.h"
#include "sound.h"
#include "widgets.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>

namespace mc {
namespace command_data { std::string_view words(std::string_view); }
namespace {
using widgets::utf8;
using command_data::words;
using Chars = std::u16string_view;
using Str = std::string_view;
using C = Component;
constexpr auto lit = &C::literal;

int countOf(Reader& r) {
    const int n = r.varint();
    if (n < 0 || std::size_t(n) > r.remaining()) throw ProtocolError("명령어 목록 길이 오류");
    return n;
}

std::string lower(Str text) {
    std::string s(text);
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
    return s;
}
bool starts(Str text, Str prefix) { return text.substr(0, prefix.size()) == prefix; }
bool matches(Str text, Str pattern) {
    while (!starts(text, pattern)) {
        const auto i = text.find_first_of("._/");
        if (i == Str::npos) return false;
        text.remove_prefix(i + 1);
    }
    return true;
}
template<class F> void eachWord(Str list, F run) {
    while (!list.empty()) {
        const auto i = list.find(' ');
        run(list.substr(0, i));
        if (i == Str::npos) break;
        list.remove_prefix(i + 1);
    }
}
bool hasWord(Str list, Str token) {
    bool found = false;
    eachWord(list, [&](Str s) { found |= token == s; });
    return found;
}

struct BlockProperty {
    std::string name;
    std::vector<std::string> values;
};
// 이미 뽑아 둔 상태표에서 블록마다 서로 다른 값만 남긴다. 입력에 [ 가 처음 나올 때 한 번.
const std::vector<BlockProperty>& properties(const Blocks& blocks, int block) {
    static const auto table = [&] {
        std::vector<std::vector<BlockProperty>> rows(blocks.types.size());
        std::ifstream in("data/block_states.tsv");
        std::string line;
        while (std::getline(in,line)) {
            const auto tab = line.find('\t'), next = line.find('\t',tab+1);
            if (next == Str::npos || next+1 == line.size()) continue;
            int state = 0;
            if (std::from_chars(line.data(),line.data()+tab,state).ec != std::errc{} || state < 0 || state >= blocks.size()) continue;
            auto& row = rows[blocks[state].block];
            Str tail = Str(line).substr(next+1);
            while (!tail.empty()) {
                const auto end = tail.find(',');
                const auto field = tail.substr(0,end);
                const auto sep = field.find('=');
                if (sep == Str::npos) break;
                const auto name = field.substr(0,sep), value = field.substr(sep+1);
                auto it = std::find_if(row.begin(),row.end(),[&](const BlockProperty& p){return p.name == name;});
                if (it == row.end()) row.push_back({std::string(name),{std::string(value)}});
                else if (std::find(it->values.begin(),it->values.end(),value) == it->values.end()) it->values.emplace_back(value);
                if (end == Str::npos) break;
                tail.remove_prefix(end+1);
            }
        }
        return rows;
    }();
    static const std::vector<BlockProperty> empty;
    return block >= 0 && block < int(table.size()) ? table[block] : empty;
}

std::string statRegistry(Str type) {
    if (type == "minecraft:mined") return "minecraft:block";
    if (starts(type,"minecraft:kill")) return "minecraft:entity_type";
    if (type == "minecraft:custom") return "minecraft:custom_stat";
    return "minecraft:item";
}
std::string statId(std::string value, char before, char after) {
    const auto sep = value.find(before);
    if (sep != Str::npos) value[sep] = after;
    return value;
}

C context(Chars input, int cursor, C error) {
    const int start = std::max(0, cursor - 10);
    return C::translatable("command.context.parse_error", {std::move(error), lit(std::to_string(cursor)),
        lit((start ? "..." : "") + utf8(input.substr(start, cursor - start)) + "<--[HERE]")});
}
bool white(char16_t c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
bool digit(char16_t c) { return c >= '0' && c <= '9'; }
bool plain(char16_t c) {
    return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '.' || c == '+';
}
bool idChar(char16_t c) {
    return digit(c) || (c >= 'a' && c <= 'z') || c == '-' || c == '_' || c == '.' || c == '/' || c == ':';
}
int lastWord(Chars input) {
    int start = int(input.size());
    while (start > 0 && !white(input[start - 1])) --start;
    return start;
}

// 실패 시 커서는 오류 문구에 쓰고, 다음 후보는 호출자가 시작 위치부터 읽는다.
struct CommandReader {
    Chars text;
    int pos;
    C error;
    char16_t peek(int n = 0) const { return pos + n < int(text.size()) ? text[pos+n] : 0; }
    bool take(char16_t c) { if (peek() != c) return false; ++pos; return true; }
    void spaces() { while (white(peek())) ++pos; }
    std::string from(int mark) const { return utf8(text.substr(mark, pos - mark)); }
    bool fail(std::string key, int at = -1, std::vector<C> args = {}) {
        if (at >= 0) pos = at;
        error = C::translatable(std::move(key), std::move(args));
        return false;
    }
    template<class F> std::string read(F f) {
        const int start = pos;
        while (peek() && f(peek())) ++pos;
        return from(start);
    }
    std::string token() { return read([](char16_t c) { return c != ' '; }); }
    bool quote(bool snbt = false) {
        const auto q = text[pos++];
        while (peek()) {
            if (take(q)) return true;
            if (take('\\')) {
                if (!peek()) break;
                if (!snbt && peek() != q && peek() != '\\') return fail("parsing.quote.escape", pos, {lit(utf8(text.substr(pos,1)))});
            }
            ++pos;
        }
        return fail("parsing.quote.expected.end");
    }
    bool string(bool wordOnly = false) {
        if (!wordOnly && (peek() == '"' || peek() == '\'')) return quote();
        while (plain(peek())) ++pos;
        return true;
    }
    bool number(Str kind, double& v, std::int64_t& i, bool range = false) {
        const int start = pos;
        while (digit(peek()) || peek() == '-' || (peek() == '.' && !(range && peek(1) == '.'))) ++pos;
        const auto s = from(start);
        if (s.empty()) return fail("parsing." + std::string(kind) + ".expected");
        const char* end = s.data() + s.size();
        if (kind == "int" || kind == "long") {
            const auto r = std::from_chars(s.data(), end, i);
            if (r.ptr == end && r.ec == std::errc{} && (kind == "long" || i == std::int32_t(i))) {
                v = double(i);
                return true;
            }
        } else {
            char* tail = nullptr;
            v = std::strtod(s.c_str(), &tail);
            if (kind == "float") v = double(float(v));
            if (tail == end) return true;
        }
        return fail("parsing." + std::string(kind) + ".invalid", start, {lit(s)});
    }
    bool range(bool integral, bool rotation = false) {
        int start = pos;
        double a = 0, b = 0;
        std::int64_t ignored = 0;
        const Str kind = integral ? "int" : "double";
        const bool left = digit(peek()) || peek() == '-' || (peek() == '.' && peek(1) != '.');
        if (left && !number(kind,a,ignored,true)) return false;
        if (peek() == '.' && peek(1) == '.') {
            pos += 2;
            if (digit(peek()) || peek() == '-' || peek() == '.') {
                if (!number(kind,b,ignored,true)) return false;
                return !left || rotation || a <= b || fail("argument.range.swapped", start);
            }
        }
        return left || fail("argument.range.empty",start);
    }
    bool coordinates(Str kind) {
        const int start = pos;
        const bool integral = kind == "block_pos" || kind == "column_pos";
        const int count = kind == "vec3" || kind == "block_pos" ? 3 : 2;
#if MC >= 260400
        const bool local = kind != "rotation" && peek() == '^';  // LocalCoordinates.parseXZ: 둘짜리에도 ^ 를 쓴다
#else
        const bool local = count == 3 && peek() == '^';
#endif
        for (int n = 0; n < count; ++n) {
            if (n && !take(' ')) return fail(count == 3 ? "argument.pos3d.incomplete" :
                kind == "rotation" ? "argument.rotation.incomplete" : "argument.pos2d.incomplete", start);
            if (!peek()) return fail(integral && !local ? "argument.pos.missing.int" : "argument.pos.missing.double");
            if ((peek() == '^') != local) return fail("argument.pos.mixed", local ? start : pos);
            const bool relative = take(local ? '^' : '~');
            if (peek() && peek() != ' ') {
                double v = 0;
                std::int64_t i = 0;
                if (!number(integral && !relative ? "int" : "double",v,i)) return false;
            }
        }
        return true;
    }
    // 중첩한 SNBT와 따옴표 안 공백은 인수 구분자가 아니다.
    bool group() {
        std::array<char16_t,512> stack{};
        int depth = 0;
        do {
            const auto c = peek();
            if (c == '\'' || c == '"') {
                if (!quote(true)) return false;
            } else if (c == '[' || c == '{' || c == '(') {
                if (depth >= int(stack.size())) return fail("argument.nbt.expected.value");
                stack[depth++] = c == '[' ? ']' : c == '{' ? '}' : ')';
                ++pos;
            } else if (!c || c == ']' || c == '}' || c == ')') {
                if (!depth || stack[depth-1] != c) return fail("parsing.expected",pos,{lit(depth ? std::string(1,char(stack[depth-1])) : "")});
                --depth;
                ++pos;
            } else ++pos;
        } while (depth);
        return true;
    }
    bool expect(char c) { return take(c) || fail("parsing.expected",pos,{lit(std::string(1,c))}); }
    bool tag(int depth = 0) {
        if (depth > 256) return fail("arguments.nbtpath.too_deep");
        if (peek() == '\'' || peek() == '"') return quote(true);
        const bool map = take('{');
        char close = map ? '}' : ']';
        if (!map && !take('[')) {
            const int at = pos;
            while (plain(peek())) ++pos;
            if (at == pos) return fail("snbt.parser.expected_unquoted_string");
            if (!take('(')) return true;
            close = ')';
        }
        spaces();
        if (close == ']' && (peek() == 'I' || peek() == 'B' || peek() == 'L') && peek(1) == ';') {
            pos += 2;
            spaces();
        }
        while (!take(close)) {
            if (map) {
                const int at = pos;
                if (peek() == '\'' || peek() == '"') {
                    if (!quote(true)) return false;
                    if (pos == at+2) return fail("snbt.parser.empty_key");
                } else {
                    while (plain(peek())) ++pos;
                    if (at == pos) return fail("snbt.parser.expected_unquoted_string");
                }
                spaces();
                if (!expect(':')) return false;
                spaces();
            }
            if (!tag(depth+1)) return false;
            spaces();
            if (!take(',')) return expect(close);
            spaces();
        }
        return true;
    }
    bool nbtPath() {
        const int start = pos;
        while (peek() && peek() != ' ') {
            if (take('[')) {
                if (peek() == '{') {
                    if (!tag()) return false;
                } else if (peek() != ']') {
                    double v = 0;
                    std::int64_t i = 0;
                    if (!number("int",v,i)) return false;
                }
                if (!expect(']')) return false;
            } else if (peek() == '{') {
                if (pos != start) return fail("arguments.nbtpath.node.invalid");
                if (!tag()) return false;
            } else {
                const int at = pos;
                if (peek() == '\'' || peek() == '"') {
                    if (!quote()) return false;
                    if (pos == at+2) return fail("arguments.nbtpath.node.invalid");
                } else {
                    while (peek() && Chars(u" \"'[].{}").find(peek()) == Chars::npos) ++pos;
                    if (at == pos) return fail("arguments.nbtpath.node.invalid");
                }
                if (peek() == '{' && !tag()) return false;
            }
            if (peek() && peek() != ' ' && peek() != '[' && peek() != '{' && !expect('.')) return false;
        }
        return true;
    }
};
}  // namespace

void Commands::readTags(Reader r) {
    for (int i = countOf(r); i > 0; --i) {
        auto& names = tags[fullId(r.utf())];
        names.clear();
        for (int j = countOf(r); j > 0; --j) {
            names.push_back(fullId(r.utf()));
            for (int k = countOf(r); k > 0; --k) r.varint();
        }
    }
}

bool Commands::handle(int packet, Reader r, const Game& game) {
    using namespace packets::play_in;
    if (packet == UPDATE_TAGS) readTags(r);
    else if (packet == ENTITY_EVENT) {
        const auto event = mc::packet::EntityEvent::read(r, game.registries);
        if (event.id != game.playerId || event.event < 24 || event.event > 28) return false;
        permissions = event.event >= 26;
    } else if (packet == LOGIN) {
        dimensions = mc::packet::Login::read(r,game.registries).dimensions;
        permissions = false;
        custom.clear();  // 접속마다 새 ClientSuggestionProvider 다
    } else if (packet == CUSTOM_CHAT_COMPLETIONS) {
        const int action = r.varint();
        if (action == 2) custom.clear();
        for (int i = countOf(r); i > 0; --i) {
            if (action == 1) custom.erase(r.utf());
            else custom.insert(r.utf());
        }
    } else if (packet == COMMAND_SUGGESTIONS) {
        const int id = r.varint();
        if (id < 0 || id != pendingId) return true;
        pendingId = -1;
        if (!result.pending) return true;
        const int start = r.varint(), size = int(input.size());
        int len = r.varint();
        const int count = start < 0 || start > size || len < 0 ? 0 : countOf(r);  // 없는 자리의 제안은 바닐라에서도 뜨지 않을 뿐이다
        if (count) len = std::min(len, size - start);  // Suggestion.apply: 범위가 글보다 길면 끝까지다
        const int first = result.suggestions.empty() || !count ? start : std::min(start, result.start);
        const int end = result.suggestions.empty() || !count ? start + len : std::max(start + len, result.end);
        auto expand = [&](std::string text, int a, int b) {
            if (a != first) text.insert(0, utf8(Chars(input).substr(first, a-first)));
            if (b != end) text += utf8(Chars(input).substr(b, end-b));
            return text;
        };
        if (count > 0) {
            for (auto& s : result.suggestions) s.text = expand(std::move(s.text), result.start, result.end);
            result.start = first, result.end = end;
        }
        for (int i = 0; i < count; ++i) {
            Suggestion s{expand(r.utf(), start, start + len), {}};
            if (r.boolean()) s.tooltip = C::fromNbt(Nbt::read(r));
            result.suggestions.push_back(std::move(s));
        }
        result.pending = false;
        finish();
        ++revision;
    } else if (packet == COMMANDS) readTree(r, game.registries);
    else return false;
    return true;
}

void Commands::readTree(Reader r, const Registries& reg) {
    const int total = countOf(r);
    if (!total || std::size_t(total) > r.remaining()/2) throw ProtocolError("명령어 노드 수 오류");
    std::vector<Node> tree(total);
    std::vector<int> edges;
    auto index = [&] {
        const int n = r.varint();
        if (n < 0 || n >= total) throw ProtocolError("명령어 노드 번호 오류");
        return n;
    };
    for (auto& n : tree) {
        n.flags = r.u8();
        n.first = int(edges.size());
        n.count = countOf(r);
        for (int i = 0; i < n.count; ++i) edges.push_back(index());
        if (n.flags & 8) n.redirect = index();
        if (n.kind() == 1 || n.kind() == 2) n.name = r.utf();
        if (n.kind() != 2) continue;
        n.parser = reg.name("minecraft:command_argument_type",r.varint());
#if MC < 260400
        if (n.parser.empty()) { n.flags &= ~3; continue; }  // 26.3 까지는 이 노드만 빠진다 (ClientboundCommandsPacket.read 가 null). 26.4 부터는 바닐라도 끊는다
#else
        if (n.parser.empty()) throw ProtocolError("모르는 명령어 인수 형식");
#endif
        if (starts(n.parser,"minecraft:")) n.parser.erase(0,10);
        const auto& p = n.parser;
#if MC >= 260400  // SerializableArgumentTypes. 브리가디어의 것들도 마인크래프트의 이름으로 온다. 앞 버전의 이름으로 바꿔 두고 나머지를 함께 쓴다
        if (p == "word" || p == "quoted_string" || p == "greedy_string") {
            n.options = p == "word" ? 0 : p == "quoted_string" ? 1 : 2;
            n.parser = "brigadier:string";
        } else if (hasWord("bool integer long float double",p)) n.parser.insert(0,"brigadier:");
        else if (p == "vec2" || p == "vec3") r.boolean();  // 칸의 가운데로 맞출지. 서버만 본다
        else if (p == "slot_source" || starts(p,"loot_") || starts(p,"context_")) r.varint();  // LootContextParamSets 의 번호. 서버만 본다
        else if (p == "pattern") {
            const auto text = utf16(r.utf());
            if (r.boolean()) n.patternError = C::fromNbt(Nbt::read(r));
            // ponytail: 자바의 정규식 가운데 ECMAScript 에 없는 것((?i), (?<=, \p{..}, *+ 따위)은 못 읽어 낱말 하나로 친다. 바닐라의 명령은 이 형식을 쓰지 않는다 → 쓰는 서버가 나오면 자바 문법을 옮긴다
            try { n.pattern = std::make_shared<const std::wregex>(text.begin(),text.end()); } catch (const std::regex_error&) {}
        }
#endif
        if (p == "brigadier:string") {
#if MC < 260400
            n.options = r.varint();
#endif
        } else if (p == "entity" || p == "score_holder") n.options = r.u8();
#if MC < 260400
        else if (p == "time") n.minValue = r.i32();
        else if (starts(p,"brigadier:") && p != "brigadier:bool") {
            n.options = r.u8();
            if (p == "brigadier:integer" || p == "brigadier:long") {
#else
        else if (p == "time" || (starts(p,"brigadier:") && p != "brigadier:bool")) {
            n.options = r.u8();
            if (p == "time") {
                n.minValue = n.options & 1 ? r.i32() : std::numeric_limits<int>::min();
                n.maxValue = n.options & 2 ? r.i32() : std::numeric_limits<int>::max();
            } else if (p == "brigadier:integer" || p == "brigadier:long") {
#endif
                auto value = [&] { return p == "brigadier:integer" ? std::int64_t(r.i32()) : r.i64(); };
                if (n.options & 1) n.minValue = value();
                if (n.options & 2) n.maxValue = value();
            } else {
                auto value = [&] { return p == "brigadier:float" ? double(r.f32()) : r.f64(); };
                if (n.options & 1) n.low = value();
                if (n.options & 2) n.high = value();
            }
        } else if (starts(p,"resource") && p != "resource_location") n.registry = fullId(r.utf());
#if MC >= 260400  // SerializableSuggestionTypes
        if (n.flags & 16) {
            n.provider = reg.name("minecraft:command_suggestion_type",r.varint());
            if (n.provider.empty()) throw ProtocolError("모르는 명령어 제안 형식");
            if (n.provider == "minecraft:literal") for (int i = countOf(r); i > 0; --i) n.literals.push_back(r.utf());
        }
#else
        if (n.flags & 16) n.provider = fullId(r.utf());
#endif
    }
    const int top = index();
    if (tree[top].kind() != 0 || r.remaining()) throw ProtocolError("명령어 뿌리 노드 오류");
    // 자식만 따라가거나 리다이렉트만 따라가서 순환하면 트리를 만들 수 없다.
    std::vector<int> degree(total), queue;
    for (int pass = 0; pass < 2; ++pass) {
        auto visit = [&](const Node& n, auto fn) {
            if (!pass) { for (int i = 0; i < n.count; ++i) fn(edges[n.first+i]); }
            else if (n.redirect >= 0) fn(n.redirect);
        };
        for (auto& n : tree) visit(n, [&](int v) { ++degree[v]; });
        queue.clear();
        for (int i = 0; i < total; ++i) if (!degree[i]) queue.push_back(i);
        for (std::size_t i = 0; i < queue.size(); ++i)
            visit(tree[queue[i]], [&](int v) { if (!--degree[v]) queue.push_back(v); });
        if (int(queue.size()) != total) throw ProtocolError("명령어 트리 순환");
    }
    for (auto& n : tree) {  // NodeResolver: 이름 없는 노드(뿌리, 못 읽은 것)는 자식으로 달지 않는다
        const auto from = edges.begin() + n.first;
        n.count = int(std::remove_if(from, from + n.count, [&](int v) { return tree[v].kind() % 3 == 0; }) - from);
    }
    nodes.swap(tree);
    children.swap(edges);
    root = top;
    parsed = {};
    result = {};
    input.clear();
}

struct Commands::Engine {
    const Commands& commands;
    const Game& game;
    bool restricted = false;
    const Interaction* play = nullptr;
    mutable std::optional<HitResult> target;
    const HitResult& aim() const {
        if (!target) target = play ? play->target() : HitResult{};
        return *target;
    }
    int child(const Node& n, int i) const { return commands.children[n.first+i]; }

    static bool wildcard(Str pattern, Str value) {
        std::size_t i = 0, j = 0, retry = Str::npos, mark = 0;
        while (j < value.size()) {
            if (i < pattern.size() && (pattern[i] == '?' || pattern[i] == value[j])) ++i, ++j;
            else if (i < pattern.size() && pattern[i] == '*') retry = ++i, mark = j;
            else if (retry != Str::npos) i = retry, j = ++mark;
            else return false;
        }
        while (i < pattern.size() && pattern[i] == '*') ++i;
        return i == pattern.size();
    }
    static bool uuid(Str s) {
        return s.size() == 36 && wildcard("????????-????-????-????-????????????",s)
            && s.find_first_not_of("0123456789abcdefABCDEF-") == Str::npos;
    }
    static bool resourceValue(Str p) {
        return starts(p, "loot_") || starts(p, "context_") || p == "feature" || p == "dialog";
    }
    bool selectors() const { return commands.permissions && !restricted; }
    bool signable(const Parse& p) const {
        // 메시지 제한은 전체를 보지만 서명은 execute run 같은 루트 리다이렉트 앞에서 멈춘다.
        for (const auto& m : p.path) {
            const auto& n = commands.nodes[m.node];
            if (n.parser == "message") return true;
            if (n.redirect == commands.root) break;
        }
        return false;
    }
    bool selector(CommandReader& r, int flags, bool score = false, bool profile = false) const {
        const int start = r.pos;
        if (!r.take('@')) {
            if (score) { r.token(); return true; }
            if (!r.string()) return false;
            const bool quoted = start < int(r.text.size()) && (r.text[start] == '"' || r.text[start] == '\'');
            const int length = r.pos-start-(quoted ? 2 : 0);
            if (uuid(r.from(start))) return !(flags & 2) || r.fail("argument.player.entities",0);
            return (length > 0 && length <= 16) || r.fail("argument.entity.invalid",start);
        }
        if (!selectors()) return r.fail("argument.entity.selector.not_allowed",start);
        if (!r.peek()) return r.fail("argument.entity.selector.missing");
        const auto kind = r.peek();
        ++r.pos;
        if (!hasWord(words("@"),r.from(start))) return r.fail("argument.entity.selector.unknown",start+1,{lit(r.from(start))});
        bool many = kind == 'a' || kind == 'e';
        bool entities = kind == 'e' || kind == 'n' || (profile && kind == 's');
        if (r.take('[')) {
            r.spaces();
            std::vector<std::string> used, negative;
            while (r.peek() && r.peek() != ']') {
                const int keyStart = r.pos;
                const auto key = r.read(plain);
                if (!hasWord(words("@e["),key+"=")) return r.fail("argument.entity.options.unknown",keyStart,{lit(key)});
                if ((kind == 's' && (key == "sort" || key == "limit")) || std::find(used.begin(),used.end(),key) != used.end())
                    return r.fail("argument.entity.options.inapplicable",keyStart,{lit(key)});
                r.spaces();
                if (!r.take('=')) return r.fail("argument.entity.options.valueless",keyStart,{lit(key)});
                r.spaces();
                const int valueStart = r.pos;
                const bool invertible = key == "type" || key == "team" || key == "name" || key == "gamemode";
                const bool repeatable = key == "tag" || key == "nbt" || key == "predicate";
                const bool negated = (invertible || repeatable) && r.take('!');
                if (negated) r.spaces();
                if (!repeatable) {
                    if (negated || (key == "type" && r.peek() == '#')) negative.push_back(key);
                    else if (std::find(negative.begin(),negative.end(),key) != negative.end())
                        return r.fail("argument.entity.options.inapplicable",valueStart,{lit(key)});
                    else used.push_back(key);
                }
                if (key == "limit" || key == "x" || key == "y" || key == "z" || key == "dx" || key == "dy" || key == "dz") {
                    double v = 0;
                    std::int64_t i = 0;
                    if (!r.number(key == "limit" ? "int" : "double",v,i)) return false;
                    if (key == "limit") {
                        if (i < 1) return r.fail("argument.entity.options.limit.toosmall",valueStart);
                        many = i > 1;
                    }
                } else if (key == "distance" || key == "level" || key == "x_rotation" || key == "y_rotation") {
                    if (!r.range(key=="level", key == "x_rotation" || key == "y_rotation")) return false;
                    if ((key == "distance" || key == "level") && r.from(valueStart).find('-') != Str::npos)
                        return r.fail("argument.entity.options."+key+".negative",valueStart);
                    if (key == "level") entities = false;
                } else if (key == "nbt") {
                    if (r.peek() != '{') return r.fail("argument.nbt.expected.compound");
                    if (!r.tag()) return false;
                } else if (key == "scores" || key == "advancements") {
                    if (r.peek() != '{') return r.fail("parsing.expected",r.pos,{lit("{")});
                    if (!r.group()) return false;
                } else if (key == "name" || key == "team" || key == "tag") {
                    if (!r.string()) return false;
                } else {
                    const bool tag = r.take('#');
                    const auto value = r.read(idChar);
                    if (key == "sort" && !hasWord(words("@e[sort="),value))
                        return r.fail("argument.entity.options.sort.irreversible",valueStart,{lit(value)});
                    if (key == "gamemode") {
                        if (!hasWord(words("gamemode"),value)) return r.fail("argument.entity.options.mode.invalid",valueStart,{lit(value)});
                        entities = false;
                    }
                    if (key == "type" && !tag) {
                        if (game.registries.id("minecraft:entity_type",value) < 0)
                            return r.fail("argument.entity.options.type.invalid",valueStart,{lit(fullId(value))});
                        if (!negated && fullId(value) == "minecraft:player") entities = false;
                    }
                }
                r.spaces();
                if (!r.take(',')) break;
                r.spaces();
            }
            if (!r.take(']')) return r.fail("argument.entity.options.unterminated");
        }
        if ((flags & 1) && many) return r.fail((flags & 2) ? "argument.player.toomany" : "argument.entity.toomany",score ? r.pos : 0);
        return !(flags & 2) || !entities || r.fail("argument.player.entities",profile ? r.pos : 0);
    }
    bool parseArg(const Node& n, CommandReader& r) const {
        const auto& p = n.parser;
        const int start = r.pos;
        if (p == "brigadier:string") {
            if (n.options == 2) { r.pos = int(r.text.size()); return true; }
            return r.string(!n.options);
        }
        if (p == "brigadier:bool") {
            if (!r.string()) return false;
            const auto s = r.from(start);
            if (s.empty()) return r.fail("parsing.bool.expected",start);
            return s == "true" || s == "false" || r.fail("parsing.bool.invalid",start,{lit(s)});
        }
        if (starts(p,"brigadier:")) {
            double v = 0;
            std::int64_t i = 0;
            auto type = p.substr(10);
            if (!r.number(type == "integer" ? "int" : type,v,i)) return false;
            const bool integral = type == "integer" || type == "long";
            const bool low = (n.options & 1) && (integral ? i < n.minValue : v < n.low);
            const bool high = (n.options & 2) && (integral ? i > n.maxValue : v > n.high);
            if (!low && !high) return true;
            auto limit = integral ? std::to_string(low ? n.minValue : n.maxValue) : std::to_string(low ? n.low : n.high);
            return r.fail("argument."+type+(low ? ".low" : ".big"), start, {lit(limit),lit(r.from(start))});
        }
        if (p == "message") {
            if (r.text.size()-start > 256) return r.fail("argument.message.too_long",start,{lit(std::to_string(r.text.size()-start)),lit("256")});
            while (selectors() && r.peek()) {
                if (r.peek() == '@' && hasWord(words("@"),utf8(r.text.substr(r.pos,2)))) {
                    if (!selector(r,0)) return false;
                } else ++r.pos;
            }
            r.pos = int(r.text.size());
            return true;
        }
        if (p == "game_profile") {
            if (r.peek() != '@') return !r.token().empty() || r.fail("argument.player.unknown");
            return selector(r,2,false,true);
        }
        if (p == "entity" || p == "score_holder")
            return selector(r, p == "entity" ? n.options : !(n.options & 1), p == "score_holder");
        if (p == "vec2" || p == "vec3" || p == "block_pos" || p == "column_pos" || p == "rotation") return r.coordinates(p);
        if (p == "int_range" || p == "float_range") return r.range(p=="int_range");
        if (p == "time" || p == "angle") {
            if (p == "angle" && r.take('~') && (!r.peek() || r.peek() == ' ')) return true;
            double v = 0;
            std::int64_t i = 0;
#if MC >= 260400
            if (!r.number(p == "time" ? "double" : "float",v,i)) return false;
#else
            if (!r.number("float",v,i)) return false;
#endif
            if (p == "angle") return std::isfinite(v) || r.fail("argument.angle.invalid");
            const auto unit = r.read(plain);
            const float mul = unit == "d" ? 24000.f : unit == "s" ? 20.f : unit == "t" || unit.empty() ? 1.f : 0.f;
            if (!mul) return r.fail("argument.time.invalid_unit");
#if MC >= 260400
            const double exact = std::floor(v*mul+.5);
            const auto told = [&](std::int64_t limit) { return std::vector<C>{lit(std::to_string(limit)),lit(std::to_string(std::int64_t(std::clamp(exact,-9223372036854774784.,9223372036854774784.))))}; };
            if (exact < double(n.minValue)) return r.fail("argument.time.tick_count_too_low",r.pos,told(n.minValue));
            return exact <= double(n.maxValue) || r.fail("argument.time.tick_count_too_high",r.pos,told(n.maxValue));
#else
            const double ticks = std::floor(double(float(v)*mul)+.5);
            return ticks >= double(n.minValue) || r.fail("argument.time.tick_count_too_low",r.pos,{lit(std::to_string(n.minValue)),lit(std::to_string(std::int64_t(std::max(-2147483648.,ticks))))});
#endif
        }
#if MC >= 260400
        if (p == "pattern") {  // Matcher.lookingAt: 여기서부터 맞는 만큼 먹는다
            if (!n.pattern) { r.token(); return true; }
            const std::wstring rest(r.text.begin()+start,r.text.end());
            std::wsmatch m;
            if (std::regex_search(rest,m,*n.pattern,std::regex_constants::match_continuous)) { r.pos += int(m.length()); return true; }
            r.fail("argument.pattern.not_matched",start);
            if (n.patternError) r.error = *n.patternError;
            return false;
        }
#endif
        if (p == "swizzle") {
            unsigned axes = 0;
            while (r.peek() && r.peek() != ' ') {
                const auto c = r.peek();
                ++r.pos;
                if (c < 'x' || c > 'z' || (axes & (1U << (c-'x')))) return r.fail("arguments.swizzle.invalid");
                axes |= 1U << (c-'x');
            }
            return true;
        }
        if (p == "objective" || p == "team") return r.string(true);
        if (p == "uuid") return uuid(r.token()) || r.fail("argument.uuid.invalid",start);
        if (p == "hex_color") {
            const auto s = r.read(plain);
            return ((s.size() == 6 || s.size() == 3) && s.find_first_not_of("0123456789abcdefABCDEF") == Str::npos)
                || r.fail("argument.hexcolor.invalid",r.pos,{lit(s)});
        }
        if (p == "nbt_path") return r.nbtPath();
        if (p == "component" || p == "style" || starts(p,"nbt_")) {
            if (p == "nbt_compound_tag" && r.peek() != '{') return r.fail("argument.nbt.expected.compound");
            return r.tag();
        }
        if (resourceValue(p) || p == "slot_source") {
            if (p == "slot_source") {
                const auto slot = r.token();
                if (hasWord(words("item_slots"),slot)) return true;
                r.pos = start;
            }
            if (!idChar(r.peek())) return r.tag();
            const auto name = r.read(idChar);
            const auto registryName = fullId(p == "loot_modifier" ? "item_modifier" : p == "loot_predicate" ? "predicate" : p);
            if (game.registries.size(registryName) && game.registries.id(registryName,name) < 0)
                return r.fail("argument.resource_or_id.no_such_element",r.pos,{lit(fullId(name)),lit(registryName)});
            return true;
        }
        if (p == "block_state" || p == "block_predicate" || p == "item_stack" || p == "item_predicate" || p == "particle") {
            const bool block = starts(p,"block_"), item = starts(p,"item_");
            const bool predicate = p == "block_predicate" || p == "item_predicate";
            const auto key = block ? "minecraft:block" : item ? "minecraft:item" : "minecraft:particle_type";
            const bool tag = r.take('#');
            if (tag && !predicate) return r.fail(block ? "argument.block.tag.disallowed" : "argument.item.tag.disallowed",start);
            if (!(p == "item_predicate" && r.take('*'))) {
                const auto id = fullId(r.read(idChar));
                const int index = game.registries.id(key,id);
                if (!tag && index < 0)
                    return r.fail(block ? "argument.block.id.invalid" : item ? "argument.item.id.invalid" : "particle.notFound",start,{lit(id)});
                if (tag && !game.registries.tag(key,id))
                    return r.fail(block ? "arguments.block.tag.unknown" : "arguments.item.tag.unknown",start,{lit(id)});
                if (!tag && block && r.peek() == '[' && !blockProperties(r,index,nullptr)) return false;
                if (p == "item_stack" && r.peek() == '[') return itemComponents(r,nullptr);
            }
            if (r.peek() == '[' && (tag || item) && !r.group()) return false;
            return (item || r.peek() != '{') || r.tag();
        }
        if (p == "resource_selector") {
            const auto pattern = fullId(r.read([](char16_t c) { return idChar(c) || c == '*' || c == '?'; }));
#if MC >= 260400
            return true;  // 맞는 것이 있는지는 서버가 실행할 때 본다
#else
            for (int i = 0; i < game.registries.size(n.registry); ++i)
                if (wildcard(pattern,game.registries.name(n.registry,i))) return true;
            return r.fail("argument.resource_selector.not_found",r.pos,{lit(pattern),lit(n.registry)});
#endif
        }
        if (p == "dimension" || p == "resource_location" || p == "function" || !n.registry.empty()) {
            const bool tag = (p == "function" || starts(p,"resource_or_tag")) && r.take('#');
            const auto id = fullId(r.read(idChar));
            if (id.find(':') != id.rfind(':')) return r.fail("argument.id.invalid",start);
#if MC >= 260400
            if ((p == "resource" || p == "resource_or_tag") && game.registries.size(n.registry)) {  // 서버만 아는 것은 무엇이든 받는다 (PlaceholderRegistries.ACCEPT_ALL)
#else
            if (p == "resource" || p == "resource_or_tag") {
#endif
                if (tag ? !game.registries.tag(n.registry,id) : game.registries.id(n.registry,id)<0)
                    return r.fail(tag ? "argument.resource_tag.not_found" : "argument.resource.not_found",r.pos,{lit(id),lit(n.registry)});
            }
            return true;
        }
        const auto token = r.token();
        if (hasWord(words(p),token)) return true;
        if (p == "objective_criteria" && token.find(':') != Str::npos) {
            const auto sep = token.find(':');
            const auto stat = statId(token.substr(0,sep),'.',':');
            const auto name = statId(token.substr(sep+1),'.',':');
            if (game.registries.id("minecraft:stat_type",stat) >= 0 && game.registries.id(statRegistry(stat),name) >= 0) return true;
        }
        if (p == "operation") return r.fail("arguments.operation.invalid",start);
        if (p == "entity_anchor") return r.fail("argument.anchor.invalid",start,{lit(token)});
        if (p == "objective_criteria") return r.fail("argument.criteria.invalid",start,{lit(token)});
        if (p == "item_slot" || p == "item_slots") return r.fail("slot.unknown",start,{lit(token)});
        return r.fail("argument." + std::string(p == "team_color" ? "color" : p == "scoreboard_slot" ? "scoreboardDisplaySlot" :
                      p == "gamemode" || p == "swing_animation" ? p.c_str() : "enum") + ".invalid",r.pos,{lit(token)});
    }
    Parse parse(Chars input, int start) const {
        Parse best;
        best.parsed = start;
        if (commands.root < 0 || start >= int(input.size())) return best;
        struct Branch { int node, pos; Parse data; };
        std::vector<Branch> stack;
        stack.push_back({commands.root,start,{}});
        bool found = false;
        // Brigadier는 끝까지 읽은 후보, 오류가 없는 후보, 등록 순으로 고른다.
        for (unsigned visits = 0; !stack.empty() && visits < 32768; ++visits) {
            auto current = std::move(stack.back());
            stack.pop_back();
            auto& data = current.data;
            if (current.node >= 0) {
                const auto& parent = commands.nodes[current.node];
                const int pos = current.pos;
                const auto word = utf8(input.substr(pos,input.find(' ',pos)-pos));
                int literal = -1;
                for (int k = 0; k < parent.count; ++k) {
                    const auto& n = commands.nodes[child(parent,k)];
                    if (n.kind() == 1 && n.name == word) { literal = k; break; }
                }
                const auto mark = stack.size();
                for (int k = literal < 0 ? 0 : literal; k < (literal < 0 ? parent.count : literal+1); ++k) {
                    const int id = child(parent,k);
                    const auto& n = commands.nodes[id];
                    if ((!n.kind()) || (literal < 0 && n.kind() != 2) || (restricted && (n.flags & 32))) continue;
                    CommandReader r{input,pos,{}};
                    if (n.kind() == 1) r.pos += int(utf16(word).size());
                    else if (!parseArg(n,r)) {
                        data.errors.push_back(context(input,r.pos,std::move(r.error)));
                        continue;
                    }
                    if (r.peek() && r.peek() != ' ') {
                        data.errors.push_back(context(input,r.pos,C::translatable("command.expected.separator")));
                        continue;
                    }
                    const bool redirected = n.redirect >= 0;
                    const bool more = r.pos + (redirected ? 1 : 2) <= int(input.size());
                    Parse next;
                    next.path = data.path;
                    next.path.push_back({id,pos,r.pos});
                    next.parsed = r.pos + int(more);
                    next.message = data.message || n.parser == "message";
                    next.executable = (n.flags & 4) && !(more && redirected);
                    stack.push_back({more ? (redirected ? n.redirect : id) : -1, next.parsed, std::move(next)});
                    if (redirected || stack.size() > 2048) break;
                }
                if (stack.size() != mark) {
                    std::reverse(stack.begin()+mark,stack.end());
                    continue;
                }
                data.parsed = pos;
            }
            if (!found || (data.parsed == int(input.size()) && best.parsed != int(input.size()))
                || (data.errors.empty() && !best.errors.empty() && best.parsed != int(input.size()))) {
                best = std::move(data);
                found = true;
                if (best.parsed == int(input.size()) && best.errors.empty()) break;
            }
        }
        return best;
    }

    std::string usage(int index, bool optional, bool deep = false) const {
        const auto& n = commands.nodes[index];
        auto label = [](const Node& x) { return x.kind() == 1 ? x.name : "<" + x.name + ">"; };
        auto base = label(n);
        if (optional) base = "["+base+"]";
        if (deep) return base;
        if (n.redirect >= 0) return base + (n.redirect == commands.root ? " ..." : " -> " + label(commands.nodes[n.redirect]));
        const bool end = (n.flags & 4) != 0;
        if (n.count == 1) return base + " " + usage(child(n,0),end,end);
        if (n.count > 1) {
            base += end ? " [" : " (";
            for (int k = 0; k < n.count; ++k) {
                if (k) base += "|";
                base += label(commands.nodes[child(n,k)]);
            }
            base += end ? "]" : ")";
        }
        return base;
    }

    struct Builder {
        Result& result;
        Chars input;
        int start;
        std::string rest, pattern;
        void offset(int value) {
            start = value;
            rest = utf8(input.substr(start));
            pattern = lower(rest);
        }
        void add(Str text, Str tip = {}) {
            if (text == rest) return;
            if (result.suggestions.empty()) result.start = start;
            if (start < result.start) {
                const auto prefix = utf8(input.substr(start,result.start-start));
                for (auto& s : result.suggestions) s.text.insert(0,prefix);
                result.start = start;
            }
            Suggestion s;
            if (start > result.start) s.text = utf8(input.substr(result.start,start-result.start));
            s.text += text;
            if (!tip.empty()) s.tooltip = C::translatable(std::string(tip));
            result.suggestions.push_back(std::move(s));
        }
        void suggest(Str text) { if (matches(lower(text),pattern)) add(text); }
        void resource(Str id, Str prefix = {}, Str tip = {}, Str suffix = {}) {
            Str query = pattern;
            if (!prefix.empty() && !query.empty()) {
                std::size_t i = 0;
                while (i < query.size() && i < prefix.size() && prefix[i] == query[i]) ++i;
                if (!i) return;
                query.remove_prefix(i);
            }
            const auto colon = id.find(':');
            if (query.find(':') != Str::npos ? matches(id,query) : matches(id.substr(0,colon),query) || matches(id.substr(colon+1),query)) {
                if (prefix.empty() && suffix.empty()) add(id,tip);
                else add(std::string(prefix)+std::string(id)+std::string(suffix),tip);
            }
        }
    };
    bool blockProperties(CommandReader& r, int block, Builder* b) const {
        if (block < 0 || block >= int(game.blocks.types.size())) return false;
        auto& type = game.blocks.types[block];
        const auto& props = properties(game.blocks,block);
        std::vector<std::string> used;
        r.take('[');
        r.spaces();
        while (!r.take(']')) {
            const int keyAt = r.pos;
            if (!r.string()) return false;
            const auto key = r.from(keyAt);
            const auto it = std::find_if(props.begin(),props.end(),[&](const BlockProperty& prop) { return prop.name == key; });
            if (it == props.end() || std::find(used.begin(),used.end(),key) != used.end()) {
                if (b) {
                    b->offset(keyAt);
                    if (used.empty() && b->rest.empty()) b->add("]");
                    for (const auto& p : props) {
                        if (starts(p.name,b->pattern) && std::find(used.begin(),used.end(),p.name) == used.end()) b->add(p.name+"=");
                    }
                }
                if (key.empty()) return r.fail("argument.block.property.unclosed");
                if (it == props.end()) return r.fail("argument.block.property.unknown",keyAt,{lit(type.name),lit(key)});
                return r.fail("argument.block.property.duplicate",keyAt,{lit(key),lit(type.name)});
            }
            r.spaces();
            if (!r.take('=')) {
                if (b && !r.peek()) { b->offset(r.pos); b->add("="); }
                return r.fail("argument.block.property.novalue",r.pos,{lit(key),lit(type.name)});
            }
            r.spaces();
            const int valueAt = r.pos;
            if (!r.string()) return false;
            const auto value = r.from(valueAt);
            if (std::find(it->values.begin(),it->values.end(),value) == it->values.end()) {
                if (b) {
                    b->offset(valueAt);
                    for (const auto& choice : it->values) b->add(choice);
                }
                return r.fail("argument.block.property.invalid",valueAt,{lit(type.name),lit(value),lit(key)});
            }
            used.push_back(key);
            r.spaces();
            if (!r.take(',')) {
                if (r.take(']')) break;
                if (b && !r.peek()) {
                    b->offset(r.pos);
                    b->add("]");
                    if (used.size() < props.size()) b->add(",");
                }
                return r.fail("argument.block.property.unclosed");
            }
            r.spaces();
        }
        if (b && !r.peek() && type.hasBlockEntity) { b->offset(r.pos); b->add("{"); }
        return true;
    }
    bool itemComponents(CommandReader& r, Builder* b) const {
        static const std::string key = "minecraft:data_component_type";
        std::vector<int> used;
        r.take('[');
        r.spaces();
        while (!r.take(']')) {
            const bool remove = r.take('!');
            const int at = r.pos;
            const auto id = fullId(r.read(idChar));
            const int index = game.registries.id(key,id);
            if (index < 0) {
                if (b) {
                    b->offset(at);
                    if (!remove) b->add("!");
                    for (int i = 0; i < game.registries.size(key); ++i)
                        b->resource(game.registries.name(key,i),{},{},remove ? "" : "=");
                }
                if (r.pos == at) return r.fail("arguments.item.component.expected");
                return r.fail("arguments.item.component.unknown",at,{lit(id)});
            }
            if (std::find(used.begin(),used.end(),index) != used.end()) return r.fail("arguments.item.component.repeated",at,{lit(id)});
            used.push_back(index);
            r.spaces();
            if (!remove) {
                if (!r.take('=')) {
                    if (b && !r.peek()) { b->offset(r.pos); b->add("="); }
                    return r.fail("parsing.expected",r.pos,{lit("=")});
                }
                r.spaces();
                if (!r.tag()) return false;
                r.spaces();
            }
            if (!r.take(',')) {
                if (r.take(']')) break;
                if (b && !r.peek()) { b->offset(r.pos); b->add(","); b->add("]"); }
                return r.fail("parsing.expected",r.pos,{lit("]")});
            }
            r.spaces();
        }
        return true;
    }
    void names(Builder& b) const {
        for (const auto& player : game.players) b.suggest(player.second.profile.string("name"));
    }
    void registry(Builder& b, const std::string& key, Str prefix = {}, bool tag = false) const {
        if (tag) {
            const auto list = commands.tags.find(key);
            if (list != commands.tags.end()) for (const auto& id : list->second) b.resource(id,prefix);
        } else {
            const auto& reg = game.registries;
            const int count = reg.size(key);
            for (int i = 0; i < count; ++i) b.resource(reg.name(key,i),prefix);
        }
    }
    void suggestSelector(Builder& b, const Node& node) const {
        const auto source = b.input.substr(b.start);
        if (source.empty() || source[0] != '@' || !selectors()) {
            names(b);
            if (node.parser == "entity" && !(node.options & 2)) {
                if (!commands.selectedEntity.empty()) b.suggest(commands.selectedEntity);
                else if (aim().type == HitResult::Entity) {
                    if (const auto* entity = game.entities.find(aim().entity)) {
                        std::string name;
                        constexpr char hex[] = "0123456789abcdef";
                        for (std::size_t i = 0; i < entity->uuid.size(); ++i) {
                            if (i == 4 || i == 6 || i == 8 || i == 10) name += '-';
                            name += hex[entity->uuid[i] >> 4];
                            name += hex[entity->uuid[i] & 15];
                        }
                        b.suggest(name);
                    }
                }
            }
            if (!source.empty() || !selectors()) return;
        }
        auto descriptions = [&](Str group, const std::vector<std::string>& used) {
            eachWord(words(group),[&](Str entry) {
                const auto colon = entry.find(':');
                const auto key = entry.substr(0,colon);
                if ((group == "@#" || starts(key,b.pattern)) && std::find(used.begin(),used.end(),key) == used.end())
                    b.add(key,entry.substr(colon+1));
            });
        };
        if (source.size() < 2 || !hasWord(words("@"),utf8(source.substr(0,2)))) {
            descriptions("@#",{});
            return;
        }
        const int origin = b.start;
        if (source.size() == 2 || source[2] != '[') {
            b.offset(origin+2);
            b.add("[");
            return;
        }
        CommandReader r{source,3,{}};
        std::vector<std::string> used;
        for (;;) {
            r.spaces();
            const int keyStart = r.pos;
            const auto key = r.read(plain);
            r.spaces();
            if (r.peek() == ']') return;
            if (!r.take('=')) {
                b.offset(origin+keyStart);
                descriptions(source[1] == 's' ? "@s[#" : "@e[#",used);
                return;
            }
            r.spaces();
            const int valueStart = r.pos;
            const bool negated = r.take('!');
            if (!negated && key != "tag" && key != "predicate" && key != "nbt") used.push_back(key+"=");
            const bool tag = r.take('#');
            const auto token = r.read(idChar);
            if (r.peek() == '{') { if (!r.group()) return; }
            else if (r.peek() == '"' || r.peek() == '\'') { if (!r.quote()) return; }
            r.spaces();
            if (r.take(',')) continue;
            if (r.peek() == ']') return;
            b.offset(origin+valueStart);
            if (key == "type" && !tag && game.registries.id("minecraft:entity_type",token) < 0) {
                registry(b,"minecraft:entity_type");
                registry(b,"minecraft:entity_type","!");
                registry(b,"minecraft:entity_type","#",true);
                registry(b,"minecraft:entity_type","!#",true);
                return;
            }
            if (key == "gamemode" && !hasWord(words("gamemode"),token)) {
                eachWord(words("gamemode"),[&](Str mode) { b.suggest(mode); b.suggest("!"+std::string(mode)); });
                return;
            }
            if (key == "sort" && !hasWord(words("@e[sort="),token)) {
                eachWord(words("@e[sort="),[&](Str sort) { b.suggest(sort); });
                return;
            }
            if (r.pos != valueStart || key == "name" || key == "team" || key == "tag") {
                b.offset(origin+r.pos);
                b.add(",");
                b.add("]");
            }
            return;
        }
    }
    void suggestPosition(Builder& b, Str parser) const {
        const bool local = starts(b.rest,"^");
        const bool integer = parser == "column_pos" || parser == "block_pos";
        const int count = parser == "column_pos" || parser == "vec2" ? 2 : 3;
        auto block = commands.blockHit;
        auto location = commands.hitLocation;
        if (!local && (integer ? !block : !location) && aim().type == HitResult::Block) {
            const auto& pos = aim().pos;
            block = std::array<int,3>{pos.x,pos.y,pos.z};
            location = aim().location;
        }
        std::string xyz[3];
        for (int i = 0; i < count; ++i) {
            const int axis = i == 1 && count == 2 ? 2 : i;
            if (local) xyz[i] = "^";
            else if (integer && block) xyz[i] = std::to_string((*block)[axis]);
            else if (!integer && location) {
                char buffer[64];
                std::snprintf(buffer,sizeof buffer,"%.2f",(*location)[axis]);
                xyz[i] = buffer;
            } else xyz[i] = "~";
        }
        std::size_t offset = 0;
        int typed = 0;
        Str rest = b.rest;
        while (!rest.empty() && rest.back() == ' ') rest.remove_suffix(1);
        while (offset < rest.size()) {
            const auto end = rest.find(' ',offset);
            if (typed + 1 >= count) return;
            xyz[typed++] = std::string(rest.substr(offset,end-offset));
            if (end == Str::npos) break;
            offset = end + 1;
        }
        auto full = utf16(xyz[0]+" "+xyz[1]+(count == 3 ? " "+xyz[2] : ""));
        CommandReader r{full,0,{}};
        if (!r.coordinates(parser)) return;
        std::string candidate;
        for (int i = 0; i < count; ++i) {
            if (i) candidate += " ";
            candidate += xyz[i];
            if (i >= typed) b.suggest(candidate);
        }
    }
    void suggest(Builder& b, const Node& n) const {
        const auto& p = n.parser;
        if (n.kind() == 1) {
            if (starts(lower(n.name),b.pattern)) b.add(n.name);
        } else if (!n.provider.empty()) {
            if (n.provider == "minecraft:available_sounds") {
                for (const auto& sound : commands.sounds) b.resource(sound);
            } else if (n.provider == "minecraft:post_effects") {
                for (const auto& effect : commands.postEffects) b.resource(effect);
#if MC >= 260400
            } else if (n.provider == "minecraft:literal") {
                for (const auto& value : n.literals) b.suggest(value);
#endif
            } else if (n.provider == "minecraft:summonable_entities") {
                eachWord(words("summonable_entities"),[&](Str id) { b.resource(id,{},"entity.minecraft."+std::string(id.substr(10))); });
            } else b.result.pending = true;
        } else if (p == "entity" || p == "game_profile") suggestSelector(b,n);
        else if (p == "vec2" || p == "vec3" || p == "column_pos" || p == "block_pos") suggestPosition(b,p);
        else if (p == "brigadier:bool") {
            if (starts("true",b.pattern)) b.add("true");
            if (starts("false",b.pattern)) b.add("false");
        } else if (p == "objective_criteria") {
            eachWord(words(p),[&](Str name) { b.suggest(name); });
            const auto& reg = game.registries;
            for (int i = 0; i < reg.size("minecraft:stat_type"); ++i) {
                const auto& type = reg.name("minecraft:stat_type",i);
                const auto prefix = statId(type,':','.')+":";
                const auto key = statRegistry(type);
                const int size = reg.size(key);
                for (int j = 0; j < size; ++j) b.suggest(prefix+statId(reg.name(key,j),':','.'));
            }
        } else if (p == "objective") {
            // 목표는 보이는 점수판에 없는 것도 있으므로 클라이언트가 서버에 질의한다.
            b.result.pending = true;
        } else if (p == "team") {
            for (const auto& team : game.scoreboard.teams) b.suggest(team.first);
        } else if (p == "dimension") {
            for (const auto& dimension : commands.dimensions) b.resource(dimension);
        } else if (p == "time") {
            CommandReader r{b.input,b.start,{}};
            double value = 0;
            std::int64_t i = 0;
            if (r.number("float",value,i)) {
                b.offset(r.pos);
                for (auto text : {"d","s","t"}) b.suggest(text);
            }
        } else if (starts(p,"block_") || p == "item_stack" || p == "item_predicate" || p == "particle") {
            const bool block = starts(p,"block_"), item = starts(p,"item_");
            const std::string key = block ? "minecraft:block" : item ? "minecraft:item" : "minecraft:particle_type";
            const bool predicate = p == "item_predicate" || p == "block_predicate";
            const auto open = b.rest.find('[');
            if (open != Str::npos && (block || p == "item_stack")) {
                const int id = game.registries.id(key,b.rest.substr(0,open));
                if (id < 0) return;
                CommandReader r{b.input,b.start+int(open),{}};
                if (item) itemComponents(r,&b);
                else blockProperties(r,id,&b);
                return;
            }
            if ((block || item) && game.registries.id(key,b.rest) >= 0) {
                if (item) {
                    b.offset(int(b.input.size()));
                    b.add("[");
                } else {
                    const int index = game.registries.id(key,b.rest);
                    if (index >= 0 && index < int(game.blocks.types.size())) {
                        const auto& t = game.blocks.types[index];
                        b.offset(int(b.input.size()));
                        if (t.states > 1) b.add("[");
                        if (t.hasBlockEntity) b.add("{");
                    }
                }
                return;
            }
            if (predicate) registry(b,key,"#",true);
            if (p == "item_predicate" && b.rest.empty()) b.add("*");
            registry(b,key);
        } else if (!n.registry.empty() || resourceValue(p) || p == "slot_source") {
            const auto key = n.registry.empty() ? fullId(p == "loot_modifier" ? "item_modifier" : p == "loot_predicate" ? "predicate" : p) : n.registry;
            if (!game.registries.size(key)) b.result.pending = true;
            else {
                if (p == "slot_source") eachWord(words("item_slots"),[&](Str item) { b.suggest(item); });
                if (starts(p,"resource_or_tag")) registry(b,key,"#",true);
                registry(b,key);
            }
        } else {
            eachWord(words(p),[&](Str item) { b.suggest(item); });
        }
    }
};

Commands::Check Commands::check(const Game& game, std::string_view command) const {
    const auto text = utf16(command);
    auto valid = [&](const Parse& p) { return p.executable && p.parsed == int(text.size()) && p.errors.empty(); };
    const auto p = Engine{*this,game}.parse(text,0);
    return {valid(p),valid(p) && !valid(Engine{*this,game,true}.parse(text,0)),Engine{*this,game}.signable(p)};
}

bool Commands::containsMessage(const Game& game, std::string_view command) const {
    return Engine{*this, game}.parse(utf16(command), 0).message;
}

bool Commands::needsSigning(const Game& game, std::string_view command) const {
    const Engine engine{*this,game};
    return engine.signable(engine.parse(utf16(command),0));
}

std::vector<std::pair<std::string, std::string>> Commands::signedArguments(const Game& game, std::string_view command) const {
    const auto text = utf16(command);
    std::vector<std::pair<std::string, std::string>> out;
    for (const Match& m : Engine{*this, game}.parse(text, 0).path) {
        const Node& n = nodes[std::size_t(m.node)];
        if (n.parser == "message") out.emplace_back(n.name, utf8(Chars(text).substr(std::size_t(m.start), std::size_t(m.end - m.start))));
        if (n.redirect == root) break;
    }
    return out;
}

void Commands::update(ScreenHost& host, const std::string& text, int cursor, bool commandsOnly, bool request) {
    input = utf16(text);
    cursorPos = cursor < 0 ? int(input.size()) : std::min(cursor,int(input.size()));
    const Chars partial = Chars(input).substr(0,cursorPos);
    const int skip = !input.empty() && input.front() == '/';
    const Engine engine{*this,host.game,false,&host.play,{}};
    parsed = {};
    result = {};
    result.end = cursorPos;
    result.command = commandsOnly || skip;
    Engine::Builder b{result,partial,0,{},{}};
    if (!result.command) {
        if (std::all_of(input.begin(),input.end(),white)) return;
        result.message = true;
        b.offset(lastWord(partial));
        engine.names(b);
        for (const auto& word : custom) b.suggest(word);
        finish();
        return;
    }
    if (skip && !commandsOnly && !host.extraCommands.empty()) {
        const auto name = std::string_view(text).substr(1);
        const auto token = name.substr(0, name.find_first_of(" \t"));
        const auto it = host.extraCommands.find(token);
        if (it != host.extraCommands.end() && !ChatSession::signIn(name)) {
            const int after = 1 + int(token.size());
            result.parsed = parsed.parsed = int(input.size());
            if (!request || !cursorPos) return;
            const auto command = it->second;
            result.usageStart = after;
            if (command.usage) {
                auto line = *command.usage;
                line.style.color = 0xaaaaaa;
                result.usage.push_back(std::move(line));
            }
            if (cursorPos > after && command.complete) {
                if (completed != text || completedAt != cursorPos) {
                    completed = text, completedAt = cursorPos;
                    answers = command.complete(utf8(partial.substr(after + 1)));
                    completionRevision = host.commandRevision;
                } else if (completionRevision != host.commandRevision) answers.clear();
                result.start = lastWord(partial);
                const auto prefix = lower(utf8(partial.substr(result.start)));
                for (const auto& value : answers) if (starts(lower(value),prefix)) result.suggestions.push_back({value,{}});
            }
            finish();
            return;
        }
        completedAt = -1;
    }
    if (skip && !commandsOnly && !host.clientCommands.empty()) {
        const auto name = std::string_view(text).substr(1);
        if (host.clientCommands.count(name.substr(0,name.find_first_of(" \t")))) {
            result.parsed = parsed.parsed = int(input.size());
            return;
        }
    }
    parsed = engine.parse(input,skip);
    result.parsed = parsed.parsed;
    result.message = parsed.message;
    if (!cursorPos || cursorPos < skip || !request) return;
    int parent = root, start = skip;
    for (const Match& match : parsed.path) {
        if (match.end >= cursorPos) { start = match.start; break; }
        const auto& n = nodes[match.node];
        parent = n.redirect == -1 ? match.node : n.redirect;
        start = match.end + 1;
    }
    result.usageStart = std::min(start,cursorPos);
    if (parent >= 0) {
        const auto& n = nodes[parent];
        for (int k = 0; k < n.count; ++k) {
            const int id = engine.child(n,k);
            const auto& child = nodes[id];
            if (host.resources && child.provider == "minecraft:available_sounds" && soundPack != host.resources) {
                if (soundPack || sounds.empty()) sounds = SoundBank(*host.resources).events();
                soundPack = host.resources;
            }
            if (host.resources && child.provider == "minecraft:post_effects" && effectPack != host.resources) {
                if (effectPack || postEffects.empty()) {
                    postEffects.clear();
                    for (const auto& file : host.resources->list("post_effect",".json")) {
                        const auto [ns,path] = splitId(file);
                        postEffects.push_back(ns+":"+path.substr(12,path.size()-17));
                    }
                }
                effectPack = host.resources;
            }
            b.offset(result.usageStart);
            engine.suggest(b,child);
            if (child.kind() == 2) {
                auto line = lit(engine.usage(id,(n.flags & 4) != 0));
                line.style.color = 0xaaaaaa;
                result.usage.push_back(std::move(line));
            }
        }
    }
    if (skip && !commandsOnly && start == skip && !host.clientCommands.empty()) {
        b.offset(skip);
        for (const auto& command : host.clientCommands) if (starts(command.first,b.pattern)) {
            b.add(command.first);
            if (!b.pattern.empty()) result.pending = false;
        }
    }
    if (skip && !commandsOnly && !host.extraCommands.empty() && lastWord(partial) <= skip) {
        const auto prefix = lower(utf8(partial.substr(skip)));
        auto& list = result.suggestions;
        list.erase(std::remove_if(list.begin(), list.end(), [&](const auto& entry) { return host.extraCommands.count(entry.text); }), list.end());
        for (auto it = host.extraCommands.lower_bound(prefix); it != host.extraCommands.end() && starts(it->first, prefix); ++it) {
            Suggestion entry{it->first, {}};
            if (it->second.help) entry.tooltip = *it->second.help;
            list.push_back(std::move(entry));
            result.start = skip;
            if (!prefix.empty()) result.pending = false;
        }
    }
    if (result.pending && host.send) {
        if (pendingId == std::numeric_limits<int>::max()) pendingId = -1;
        host.send(packets::play_out::COMMAND_SUGGESTION,Writer().varint(++pendingId).utf(utf8(partial)));
    } else {
        result.pending = false;
        finish();
    }
}

void Commands::finish() {
    auto& list = result.suggestions;
    if (list.empty()) result.start = result.end = 0;
    auto less = [](const Suggestion& a, const Suggestion& b) {
        return std::lexicographical_compare(a.text.begin(),a.text.end(),b.text.begin(),b.text.end(),[](unsigned char x, unsigned char y) {
            return (x >= 'A' && x <= 'Z' ? x+32 : x) < (y >= 'A' && y <= 'Z' ? y+32 : y);
        });
    };
    std::stable_sort(list.begin(),list.end(),less);
    list.erase(std::unique(list.begin(),list.end(),[](const Suggestion& a, const Suggestion& b) {
        return a.text == b.text && bool(a.tooltip) == bool(b.tooltip) && (!a.tooltip || a.tooltip->text == b.tooltip->text);
    }),list.end());
    const auto partial = Chars(input).substr(0,cursorPos);
    const auto last = lower(utf8(partial.substr(lastWord(partial))));
    const auto qualified = "minecraft:" + last;
    std::stable_partition(list.begin(),list.end(),[&](const Suggestion& s) {
        return starts(s.text,last) || starts(s.text,qualified);
    });
    if (!result.command || cursorPos != int(input.size())) return;
    if (list.empty() && !parsed.errors.empty()) result.usage = parsed.errors;
    else if (result.usage.empty() && parsed.parsed < int(input.size())) {
        if (parsed.errors.size() == 1) result.usage = parsed.errors;
        else result.usage.push_back(context(input,parsed.parsed,C::translatable(
            parsed.path.empty() ? "command.unknown.command" : "command.unknown.argument")));
    }
}

StyledText Commands::format(std::string_view text, int offset) const {
    if (!result.command) return {{Style{},utf32(text)}};
    static constexpr unsigned colors[] = {0x55ffff,0xffff55,0x55ff55,0xff55ff,0xffaa00};
    const auto visible = utf16(text);
    StyledText resultText;
    int previous = offset;
    const int end = offset+int(visible.size());
    auto append = [&](int to, unsigned color) {
        to = std::min(to,end);
        if (to <= previous) return;
        Style style;
        style.color = color;
        resultText.push_back({style,utf32(utf8(Chars(visible).substr(previous-offset,to-previous)))});
        previous = to;
    };
    std::size_t begin = 0;
    for (std::size_t i = 0; i < parsed.path.size(); ++i) {
        const auto& m = parsed.path[i];
        if (nodes[m.node].redirect >= 0 && m.end < int(input.size())) begin = i+1;
    }
    int color = 0;
    for (std::size_t i = begin; i < parsed.path.size(); ++i) {
        const auto& m = parsed.path[i];
        if (nodes[m.node].kind() != 2) continue;
        if (m.start >= end) break;
        append(m.start,0xaaaaaa);
        append(m.end,colors[color++%5]);
    }
    append(parsed.parsed,0xaaaaaa);
    append(end,parsed.parsed < int(input.size()) ? 0xff5555 : 0xaaaaaa);
    return resultText;
}
}  // namespace mc
